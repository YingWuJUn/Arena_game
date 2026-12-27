#include "arena_sdk.hpp"
#include <cstring>
#include <cmath>
using namespace std;
using namespace arena;

namespace {

const int N = 2500;

struct Ctx {
    const Obs* o;
    Commands* c;
    bool pass[N];
    bool ownWall[N];
    bool unitOcc[N];
    bool enemyOcc[N];
    bool goalClaim[N];
    bool stepClaim[N];
    int blockUntil[N];
    int prevBaseHp[N];
    int orderDest[600];
    int orePos[80], oreN;
    bool oreRich[80];
    int oreOwner[80], oreLeft[80], oreBid[80];
    int myBaseN, myBasePos[8];
    int enBaseN, enBasePos[16];
    bool enBaseAlive[16];
    int colDone, raxDone, casDone, casAll, acadDone, acadAll, towDone;
    int bfsPrev[N], bfsDist[N], bfsMark[N];
    int bfsStamp = 0;
    vector<pair<int,int>> turnPlaced;
    vector<int> turnPlacedOre;
} G;

int moneyLeft = 0, popLeft = 0, g_reserve = 0, g_emergencyDefense = 0;
int myKindCnt[24];
int enKindCnt[24];
int g_mainGoal = -1, g_goalType = 0, g_goalLockUntil = 0;

inline bool isMountain(char t) { return (int)t == 35; }
inline bool isOreChar(char ch) { return ch == '$' || ch == '*'; }

bool hasLOS(int a, int b) {
    int ax = axial(a), az = a / 50, ay = -ax - az;
    int bx = axial(b), bz = b / 50, by = -bx - bz;
    int d = distance(a, b);
    if (d <= 1) return true;
    bool highA = (G.o->tiles[a] == '^');
    for (int i = 1; i < d; ++i) {
        double t = double(i) / d;
        double fx = ax + (bx - ax) * t, fy = ay + (by - ay) * t, fz = az + (bz - az) * t;
        int rx = fx >= 0 ? (int)(fx + 0.5) : (int)(fx - 0.5);
        int ry, rz;
        ry = fy >= 0 ? (int)(fy + 0.5) : (int)(fy - 0.5);
        rz = fz >= 0 ? (int)(fz + 0.5) : (int)(fz - 0.5);
        double dx = fabs(fx - rx), dy = fabs(fy - ry), dz = fabs(fz - rz);
        if (dx > dy && dx > dz) rx = -ry - rz;
        else if (dy > dz) ry = -rx - rz;
        else rz = -rx - ry;
        int row = rz, col = rx + row / 2;
        int p = row * 50 + col;
        if (!valid(p)) continue;
        char tc = G.o->tiles[p];
        if (isMountain(tc)) return false;
        if (tc == 'T' && !highA && i > 1) return false;
    }
    return true;
}

void prepareObs() {
    memset(G.pass, 0, sizeof(G.pass));
    memset(G.ownWall, 0, sizeof(G.ownWall));
    memset(G.unitOcc, 0, sizeof(G.unitOcc));
    memset(G.enemyOcc, 0, sizeof(G.enemyOcc));
    memset(G.goalClaim, 0, sizeof(G.goalClaim));
    memset(G.stepClaim, 0, sizeof(G.stepClaim));

    for (auto& is : G.o->issues) {
        if (is.reason == Problem::Stopped && is.index >= 0 && is.index < 600) {
            int dp = G.orderDest[is.index];
            if (valid(dp)) G.blockUntil[dp] = G.o->round + 8;
        }
    }

    for (int p = 0; p < N; ++p) G.pass[p] = walkableTerrain(G.o->tiles[p]);

    for (size_t i = 0; i < G.o->bases.size() && i < G.o->alive.size(); ++i) {
        if (!G.o->alive[i]) continue;
        int bp = G.o->bases[i];
        G.pass[bp] = false;
        for (int nb : neighbors(bp)) G.pass[nb] = false;
    }
    for (auto& b : G.o->buildings) {
        if (b.hp <= 0) continue;
        int r = radius(b.kind);
        if (b.team == G.o->me && b.kind == Wall && b.left == 0) {
            G.ownWall[b.pos] = true;
        } else if (b.kind != Base) {
            G.pass[b.pos] = false;
            if (r) for (int nb : neighbors(b.pos)) G.pass[nb] = false;
        } else {
            // base in buildings: mark footprint too (consistent with bases loop)
            G.pass[b.pos] = false;
            if (b.hp > 0 && G.o->alive.size()) {
                for (int nb : neighbors(b.pos)) G.pass[nb] = false;
            }
        }
    }
    for (int p = 0; p < N; ++p) {
        if (!walkableTerrain(G.o->tiles[p])) G.pass[p] = false;
    }


    G.oreN = 0;
    for (int i = 0; i < N && G.oreN < 80; ++i) {
        if (isOreChar(G.o->tiles[i])) {
            G.orePos[G.oreN] = i;
            G.oreRich[G.oreN] = (G.o->tiles[i] == '*');
            G.oreOwner[G.oreN] = -2;
            G.oreLeft[G.oreN] = -1;
            G.oreBid[G.oreN] = -1;
            G.oreN++;
        }
    }
    for (auto& m : G.o->ores) {
        for (int i = 0; i < G.oreN; ++i) {
            if (G.orePos[i] == m.pos) { G.oreOwner[i] = m.owner; G.oreLeft[i] = m.left; break; }
        }
    }

    G.myBaseN = G.enBaseN = 0;
    G.colDone = G.raxDone = G.casDone = G.casAll = G.acadDone = G.acadAll = G.towDone = 0;
    for (auto& b : G.o->buildings) {
        if (b.hp <= 0) continue;
        if (b.team == G.o->me) {
            if (b.kind == Base) {
                bool dup = false;
                for (int i = 0; i < G.myBaseN; ++i) if (G.myBasePos[i] == b.pos) dup = true;
                if (!dup && G.myBaseN < 8) G.myBasePos[G.myBaseN++] = b.pos;
            }
            if (b.kind == Castle) { G.casAll++; if (b.left == 0) G.casDone++; }
            if (b.kind == Academy) { G.acadAll++; if (b.left == 0) G.acadDone++; }
            if (b.left == 0) {
                if (b.kind == Collector) G.colDone++;
                if (b.kind == Barracks) G.raxDone++;
                if (b.kind == Tower || b.kind == Cannon) G.towDone++;
            }
        } else {
            if (b.kind == Base) {
                bool dup = false;
                for (int i = 0; i < G.enBaseN; ++i) if (G.enBasePos[i] == b.pos) dup = true;
                if (!dup && G.enBaseN < 16) { G.enBaseAlive[G.enBaseN] = true; G.enBasePos[G.enBaseN++] = b.pos; }
            }
        }
        if (b.kind == Collector) {
            for (int i = 0; i < G.oreN; ++i) {
                if (distance(G.orePos[i], b.pos) == 1) {
                    if (b.team == G.o->me) G.oreBid[i] = b.id;
                    else G.oreOwner[i] = b.team;
                }
            }
        }
    }
    for (int i = 0; i < G.oreN; ++i) if (G.oreBid[i] >= 0) G.oreOwner[i] = G.o->me;

    // Also derive base positions from o.bases (covers hidden enemy bases)
    if (G.myBaseN == 0) {
        for (int bp : G.o->bases) {
            int cnt = 0;
            for (auto& u : G.o->units) if (u.team == G.o->me && distance(u.pos, bp) <= 8) cnt++;
            if (cnt >= 2 && G.myBaseN < 8) {
                bool dup = false;
                for (int i = 0; i < G.myBaseN; ++i) if (G.myBasePos[i] == bp) dup = true;
                if (!dup) G.myBasePos[G.myBaseN++] = bp;
            }
        }
    }
    for (size_t i = 0; i < G.o->bases.size() && i < G.o->alive.size(); ++i) {
        int bp = G.o->bases[i];
        bool own = false;
        for (int k = 0; k < G.myBaseN; ++k) if (G.myBasePos[k] == bp) own = true;
        if (own) continue;
        bool dup = false;
        for (int k = 0; k < G.enBaseN; ++k) if (G.enBasePos[k] == bp) dup = true;
        if (!dup && G.enBaseN < 16) {
            G.enBaseAlive[G.enBaseN] = G.o->alive[i];
            G.enBasePos[G.enBaseN++] = bp;
        }
    }
    // update alive flags for known enemy bases
    for (int k = 0; k < G.enBaseN; ++k) {
        for (size_t i = 0; i < G.o->bases.size() && i < G.o->alive.size(); ++i)
            if (G.o->bases[i] == G.enBasePos[k]) G.enBaseAlive[k] = G.o->alive[i];
    }
    if (G.o->me >= 0 && G.o->me < (int)G.o->bases.size()) {
        if (G.o->me < (int)G.o->alive.size() && G.o->alive[G.o->me]) {
            G.myBaseN = 1;
            G.myBasePos[0] = G.o->bases[G.o->me];
        }
    }
    G.enBaseN = 0;
    for (size_t i = 0; i < G.o->bases.size() && i < G.o->alive.size(); ++i) {
        if ((int)i == G.o->me || !G.o->alive[i]) continue;
        if (G.enBaseN < 16) {
            G.enBasePos[G.enBaseN] = G.o->bases[i];
            G.enBaseAlive[G.enBaseN] = true;
            G.enBaseN++;
        }
    }

    memset(myKindCnt, 0, sizeof(myKindCnt));
    memset(enKindCnt, 0, sizeof(enKindCnt));
    for (auto& u : G.o->units) {
        if (u.hp <= 0) continue;
        if (u.team == G.o->me) {
            G.unitOcc[u.pos] = true;
            if (u.kind >= 0 && u.kind < 24) myKindCnt[u.kind]++;
        } else {
            G.enemyOcc[u.pos] = true;
            if (u.kind >= 0 && u.kind < 24) enKindCnt[u.kind]++;
        }
    }
    g_emergencyDefense = 0;
    {
        int enClose = 0, hurt = 0;
        for (auto& v : G.o->units) {
            if (v.team != G.o->me && v.hp > 0) {
                for (int k = 0; k < G.myBaseN; ++k) if (distance(v.pos, G.myBasePos[k]) <= 11) enClose++;
            }
        }
        for (auto& b : G.o->buildings) {
            if (b.team == G.o->me && b.kind == Base && b.hp > 0 && G.prevBaseHp[b.pos] > 0 && b.hp < G.prevBaseHp[b.pos]) hurt = 1;
        }
        if (enClose >= 3 || (hurt && enClose >= 1)) g_emergencyDefense = 1;
    }
}

void updateBaseHpMemory() {
    for (auto& b : G.o->buildings) {
        if (b.team == G.o->me && b.kind == Base && b.hp > 0) {
            G.prevBaseHp[b.pos] = b.hp;
        }
    }
}

bool baseWasHurt(int bp) {
    for (auto& b : G.o->buildings) {
        if (b.team == G.o->me && b.kind == Base && b.pos == bp && b.hp > 0) {
            return G.prevBaseHp[bp] > 0 && b.hp < G.prevBaseHp[bp];
        }
    }
    return false;
}

int unitRange(const Unit& u, int mask) {
    int r = arena::ranges[u.kind];
    if ((u.kind == Archer || u.kind == Rider || u.kind == Gunner) && (mask & (1 << Powder))) r += 1;
    return r;
}

bool isGoalCell(int p, int tp, int dmin, int dmax, bool needLos) {
    int d = distance(p, tp);
    if (d < dmin || d > dmax) return false;
    (void)needLos;
    return true;
}

// BFS shortest path start->goal area. Returns p1 (adjacent) and optional p2 (adjacent to p1).
bool planMove(int start, int targetPos, int dmin, int dmax, bool needLos, int& p1, int& p2, bool avoidCrowd = true) {
    p1 = -1; p2 = -1;
    if (isGoalCell(start, targetPos, dmin, dmax, needLos)) return false;
    ++G.bfsStamp;
    int q[N];
    int head = 0, tail = 0;
    q[tail++] = start;
    G.bfsMark[start] = G.bfsStamp;
    G.bfsPrev[start] = -1;
    G.bfsDist[start] = 0;
    int found = -1;
    while (head < tail && head < 520) {
        int cur = q[head++];
        if (cur != start && isGoalCell(cur, targetPos, dmin, dmax, needLos)) { found = cur; break; }
        int nd = G.bfsDist[cur] + 1;
        for (int nb : neighbors(cur)) {
            if (G.bfsMark[nb] == G.bfsStamp) continue;
            if (!G.pass[nb]) continue;
            if (G.enemyOcc[nb]) continue;
            if (avoidCrowd && (G.unitOcc[nb] || G.goalClaim[nb] || G.stepClaim[nb])) continue;
            G.bfsMark[nb] = G.bfsStamp;
            G.bfsPrev[nb] = cur;
            G.bfsDist[nb] = nd;
            q[tail++] = nb;
        }
    }
    if (found < 0 && avoidCrowd) {
        return planMove(start, targetPos, dmin, dmax, needLos, p1, p2, false);
    }
    if (found < 0) return false;
    int path[40], plen = 0;
    for (int x = found; x != start && x != -1 && plen < 40; x = G.bfsPrev[x]) path[plen++] = x;
    if (plen == 0) return false;
    p1 = path[plen - 1];
    if (plen >= 2) p2 = path[plen - 2];
    return true;
}

bool emitMove(const Unit& u, int p1, int p2 = -1, bool twoStep = false) {
    if (p1 < 0 || !valid(p1)) return false;
    if (distance(u.pos, p1) != 1) return false;
    if (!G.o->walk(p1) || G.unitOcc[p1] || G.enemyOcc[p1] || G.stepClaim[p1]) return false;
    bool canSecond = twoStep && fast(u.kind);
    if (p2 >= 0) {
        if (!canSecond || distance(p1, p2) != 1 || p2 == u.pos || !G.o->walk(p2) || G.unitOcc[p2] || G.enemyOcc[p2]) {
            p2 = -1;
        } else {
            char t = G.o->tiles[p1];
            if (t == '~' || t == 'T' || G.ownWall[p1]) p2 = -1;
        }
    } else p2 = -1;
    G.stepClaim[p1] = true;
    if (p2 >= 0) G.stepClaim[p2] = true;
    G.c->step(u.id, p1, p2);
    return true;
}

bool greedyStepToward(const Unit& u, int center, int rmin, int rmax, bool allowEqual) {
    // Pick an unoccupied walkable neighbor that improves (or sidesteps) distance to target ring
    int bestN = -1, bestScore = 1 << 28;
    auto ringDist = [&](int p) {
        int d = distance(p, center);
        if (d < rmin) return rmin - d;
        if (d > rmax) return d - rmax;
        return 0;
    };
    int curD = ringDist(u.pos);
    for (int n1 : neighbors(u.pos)) {
        if (!G.o->walk(n1) || G.unitOcc[n1] || G.enemyOcc[n1]) continue;
        if (G.stepClaim[n1]) continue;
        int nd = ringDist(n1);
        int sc = nd * 100;
        if (nd > curD && !(allowEqual && u.stationary >= 4)) continue;
        if (nd == curD) sc += 25; // prefer strictly improving over sideways
        // small deterministic jitter to break symmetry
        sc += ((n1 * 13 + u.id * 7) % 9);
        if (sc < bestScore) { bestScore = sc; bestN = n1; }
    }
    if (bestN >= 0) return emitMove(u, bestN, -1, false);
    return false;
}

int pickSlot(int center, int rmin, int rmax, int fromPos, bool prefLos, int losTarget, int uid, bool claim = true, bool avoidAdjEnemy = false) {
    int best = -1, bestScore = -1 << 28;
    int r0 = center / 50, c0 = center % 50;
    for (int r = max(0, r0 - rmax); r <= min(49, r0 + rmax); ++r) {
        for (int col = max(0, c0 - rmax - 2); col <= min(49, c0 + rmax + 2); ++col) {
            int q = r * 50 + col;
            if (!valid(q)) continue;
            int d = distance(center, q);
            if (d < rmin || d > rmax) continue;
            if (!G.pass[q] || G.unitOcc[q] || G.enemyOcc[q] || G.goalClaim[q]) continue;
            int adjEn = 0;
            if (avoidAdjEnemy || d <= 3) {
                for (int nb : neighbors(q)) if (G.enemyOcc[nb]) adjEn++;
            }
            if (avoidAdjEnemy && adjEn > 0) continue;
            int sc = -distance(fromPos, q) * 20 - adjEn * 25 - ((q * 31 + uid * 17) & 15);
            if (prefLos && hasLOS(q, losTarget)) sc += 45;
            if (sc > bestScore) { bestScore = sc; best = q; }
        }
    }
    if (best >= 0 && claim) G.goalClaim[best] = true;
    return best;
}

bool approachRing(const Unit& u, int center, int rmin, int rmax, bool needLos, bool twoStep) {
    if (center < 0 || !valid(center)) return false;
    {
        int dc = distance(u.pos, center);
        if (dc >= rmin && dc <= rmax) return true;
    }
    bool avoidAdj = (u.kind == Archer || u.kind == Gunner);
    int slot = pickSlot(center, rmin, rmax, u.pos, needLos, center, u.id, true, avoidAdj);
    int p1 = -1, p2 = -1;
    if (slot >= 0) {
        if (planMove(u.pos, slot, 0, 0, false, p1, p2) && p1 >= 0) {
            if (emitMove(u, p1, p2, twoStep)) return true;
        }
    }
    if (planMove(u.pos, center, rmin, rmax, needLos, p1, p2) && p1 >= 0) {
        if (emitMove(u, p1, p2, twoStep)) return true;
    }
    // Greedy sidestep fallback to escape crowd deadlocks
    return greedyStepToward(u, center, rmin, rmax, u.stationary >= 4);
}

int estDamageVsUnit(const Unit& u, int targetKind) {
    return counterDamage(u.kind, targetKind, combatPower(u.kind, G.o->mask));
}

const Unit* pickUnitTargetNear(const Unit& u, int maxD, int focusPos, bool useFocus) {
    const Unit* best = nullptr;
    double bestScore = -1e18;
    int rng = unitRange(u, G.o->mask);
    for (auto& v : G.o->units) {
        if (v.team == G.o->me || v.hp <= 0) continue;
        int d = distance(u.pos, v.pos);
        if (d > maxD) continue;
        double s = 0;
        int dmg = estDamageVsUnit(u, v.kind);
        s += dmg * 1.6;
        s -= v.hp * 0.18;
        if (v.hp <= dmg) s += 85;
        if (v.kind == Trebuchet) s += 95;
        else if (v.kind == Ballista || v.kind == Gunner) s += 80;
        else if (v.kind == Archer || v.kind == Medic) s += 55;
        else if (v.kind == Knight) s += 30;
        else if (v.kind == Rider) s += 35;
        if (v.kind == Knight || v.kind == Rider || v.kind == Scout) {
            if (u.kind == Spear) s += 35;
        }
        if (u.kind == Shield && (v.kind == Archer || v.kind == Rider)) s += 40;
        if (u.kind == Archer || u.kind == Gunner) {
            if (v.kind == Spear || v.kind == Sapper) s += 35;
            if (v.kind == Shield && u.kind == Archer) s -= 20;
        }
        s -= d * 8.0;
        if (useFocus) {
            int df = distance(v.pos, focusPos);
            s -= df * 3.0;
        }
        // prefer enemies we can actually shoot (ranged LOS)
        if (rng > 1 && d <= rng && !hasLOS(u.pos, v.pos)) s -= 60;
        if (s > bestScore) { bestScore = s; best = &v; }
    }
    return best;
}

bool attackUnitSmart(const Unit& u, const Unit& t) {
    const Obs& o = *G.o;
    int d = distance(u.pos, t.pos);
    int rng = unitRange(u, o.mask);
    if (u.kind == Trebuchet) {
        bool inR = (d >= 4 && d <= 9);
        if (inR) { if (u.stationary >= 2) G.c->attack(u.id, t.id); return true; }
        return approachRing(u, t.pos, 5, 8, true, false);
    }
    if (u.kind == Ballista) {
        bool inR = (d <= rng && d >= 1);
        if (inR) { if (u.stationary >= 1) G.c->attack(u.id, t.id); return true; }
        return approachRing(u, t.pos, 4, 5, true, false);
    }
    if (u.kind == Archer || u.kind == Gunner) {
        if (d <= rng) { G.c->attack(u.id, t.id); return true; }
        return approachRing(u, t.pos, max(2, rng - 1), rng, true, false);
    }
    if (u.kind == Rider) {
        bool adjEnemy = false;
        for (auto& v : o.units) if (v.team != o.me && v.hp > 0 && v.kind != Archer && v.kind != Gunner && v.kind != Medic && v.kind != Ballista && v.kind != Trebuchet && distance(v.pos, u.pos) <= 1) adjEnemy = true;
        if (d <= rng && !adjEnemy) { G.c->attack(u.id, t.id); return true; }
        int bestN = -1, bestSc = -1 << 28;
        for (int n1 : neighbors(u.pos)) {
            if (!G.o->walk(n1) || G.unitOcc[n1] || G.enemyOcc[n1] || G.goalClaim[n1]) continue;
            if (distance(n1, t.pos) > rng) continue;
            int adjEn = 0;
            for (auto& v : o.units) if (v.team != o.me && v.hp > 0 && distance(v.pos, n1) == 1) adjEn++;
            int sc = -adjEn * 60 - distance(n1, t.pos) * 3;
            if (sc > bestSc) { bestSc = sc; bestN = n1; }
        }
        if (bestN >= 0) {
            G.goalClaim[bestN] = true;
            G.c->step_attack(u.id, bestN, t.id);
            return true;
        }
        if (d <= rng) { G.c->attack(u.id, t.id); return true; }
        return approachRing(u, t.pos, 2, max(2, rng - 1), false, true);
    }
    if (u.kind == Knight) {
        if (d == 1) { G.c->attack(u.id, t.id); return true; }
        for (int n1 : neighbors(u.pos)) {
            if (!G.o->walk(n1) || G.unitOcc[n1] || G.enemyOcc[n1]) continue;
            char tc = o.tiles[n1];
            if (tc == '~' || tc == 'T' || G.ownWall[n1]) continue;
            if (distance(n1, t.pos) == 1) { G.c->step_attack(u.id, n1, t.id); return true; }
            for (int n2 : neighbors(n1)) {
                if (!G.o->walk(n2) || G.unitOcc[n2] || G.enemyOcc[n2] || n2 == u.pos) continue;
                char t2 = o.tiles[n2];
                if (t2 == '~' || t2 == 'T' || G.ownWall[n2]) continue;
                if (distance(n2, t.pos) == 1) { G.c->step_attack(u.id, n1, t.id, n2); return true; }
            }
        }
        return approachRing(u, t.pos, 1, 1, false, true);
    }
    if (d == 1) { G.c->attack(u.id, t.id); return true; }
    return approachRing(u, t.pos, 1, 1, false, false);
}

bool attackBldSmart(const Unit& u, const Building& b) {
    const Obs& o = *G.o;
    int adj = 1 + radius(b.kind);
    int d = distance(u.pos, b.pos);
    int rng = unitRange(u, o.mask);
    if (u.kind == Trebuchet) {
        bool inR = (d >= 4 && d <= 9);
        if (inR) { if (u.stationary >= 2) G.c->attack(u.id, b.id); return true; }
        return approachRing(u, b.pos, 5, 8, true, false);
    }
    if (u.kind == Ballista) {
        bool inR = (d <= rng);
        if (inR) { if (u.stationary >= 1) G.c->attack(u.id, b.id); return true; }
        return approachRing(u, b.pos, 4, 5, true, false);
    }
    if (u.kind == Archer || u.kind == Gunner) {
        if (d <= rng) { G.c->attack(u.id, b.id); return true; }
        return approachRing(u, b.pos, max(2, rng - 1), rng, true, false);
    }
    if (u.kind == Rider) {
        if (d <= rng) { G.c->attack(u.id, b.id); return true; }
        return approachRing(u, b.pos, 2, rng, true, true);
    }
    if (u.kind == Knight) {
        if (d <= adj) { G.c->attack(u.id, b.id); return true; }
        return approachRing(u, b.pos, adj, adj, false, true);
    }
    if (d <= adj) { G.c->attack(u.id, b.id); return true; }
    return approachRing(u, b.pos, adj, adj, false, false);
}

const Building* pickBldForUnit(const Unit& u, int center, int maxDCenter, int maxDU) {
    const Building* best = nullptr;
    int bestSc = -1 << 28;
    for (auto& b : G.o->buildings) {
        if (b.team == G.o->me || b.hp <= 0) continue;
        int dc = center >= 0 ? distance(b.pos, center) : 0;
        if (center >= 0 && dc > maxDCenter) continue;
        int du = distance(u.pos, b.pos);
        if (du > maxDU) continue;
        int sc = -du * 10 - dc * 3;
        if (b.kind == Base) sc += 200;
        else if (b.kind == Castle) sc += 170;
        else if (b.kind == Tower || b.kind == Cannon) sc += 150;
        else if (b.kind == Barracks) sc += 120;
        else if (b.kind == Academy) sc += 110;
        else if (b.kind == Collector) sc += 100;
        else if (b.kind == Beacon) sc += 60;
        else if (b.kind == Wall) sc -= 120;
        if (sc > bestSc) { bestSc = sc; best = &b; }
    }
    return best;
}

bool placementsClash(int kind, int pos, int ore) {
    int r1 = radius(kind);
    for (size_t i = 0; i < G.turnPlaced.size(); ++i) {
        int k2 = G.turnPlaced[i].first, p2 = G.turnPlaced[i].second;
        int r2 = radius(k2);
        int gap = distance(pos, p2) - r1 - r2;
        if (gap <= int(r1 || r2)) return true;
        if (kind == Collector && k2 == Collector && ore >= 0 && G.turnPlacedOre[i] == ore) return true;
    }
    return false;
}

bool tryBuild(int kind, int pos, int ore = -1) {
    if (moneyLeft < prices[kind]) return false;
    if (placementsClash(kind, pos, ore)) return false;
    if (!G.o->can_build(kind, pos, ore)) return false;
    G.c->build(kind, pos, ore);
    moneyLeft -= prices[kind];
    G.turnPlaced.push_back({kind, pos});
    G.turnPlacedOre.push_back(ore);
    return true;
}

bool findBuildSpot(int kind, int anchorHint, int& bestPos) {
    bestPos = -1;
    int bestScore = -1 << 28;
    const Obs& o = *G.o;
    int r = radius(kind);
    int maxD = (kind == Tower || kind == Beacon || kind == Cannon) ? 18 : 16;
    int home = G.myBaseN > 0 ? G.myBasePos[0] : 1250;
    for (int pass = 0; pass < 2; ++pass) {
        int curMaxD = (pass == 0 ? maxD : 30);
        int curMinD = (kind == Tower || kind == Cannon) ? 2 : 2;
        int cnt = 0;
        for (int p = 0; p < N; ++p) {
            char tc = o.tiles[p];
            if (tc != '.' && tc != '^') continue;
            if (!G.pass[p]) continue;
            bool nearA = false;
            for (int k = 0; k < G.myBaseN; ++k) {
                int d = distance(p, G.myBasePos[k]);
                if (d >= curMinD && d <= curMaxD) nearA = true;
            }
            if (anchorHint >= 0) {
                int da = distance(p, anchorHint);
                if (da >= 1 && da <= 14) nearA = true;
            }
            if (!nearA) continue;
            if (r) {
                bool landOk = true;
                for (int nb : neighbors(p)) { char t2 = o.tiles[nb]; if (t2 != '.' && t2 != '^') { landOk = false; break; } }
                if (!landOk || neighbors(p).size() != 6) continue;
            }
            if (placementsClash(kind, p, -1)) continue;
            if (!o.can_build(kind, p)) continue;
            int dHome = distance(p, home);
            int score = -dHome * 5;
            for (int nb : neighbors(p)) if (isOreChar(o.tiles[nb])) score -= 6;
            if (kind == Tower || kind == Cannon) {
                // place between base and nearest non-owned shrine or toward enemy
                score -= dHome * 2;
            }
            if (anchorHint >= 0 && kind != Tower) score += 10 - distance(p, anchorHint);
            if (score > bestScore) { bestScore = score; bestPos = p; }
            if (++cnt > 900) break;
        }
        if (bestPos >= 0) return true;
    }
    return false;
}

double compShare[11] = {0.25, 0.1, 0.3, 0.05, 0, 0.05, 0.1, 0.03, 0.02, 0, 0};
bool compInit = false;

void updateEnemyComp() {
    int cnt[11] = {0}, tot = 0;
    for (auto& u : G.o->units) {
        if (u.team != G.o->me && u.hp > 0 && u.kind >= 0 && u.kind <= Trebuchet) { cnt[u.kind]++; tot++; }
    }
    for (auto& m : G.o->last_seen) {
        if (G.o->round - m.round <= 45 && m.kind >= 0 && m.kind <= Trebuchet) { cnt[m.kind] += 1; tot += 1; }
    }
    if (tot >= 5) {
        double alpha = compInit ? 0.12 : 1.0;
        for (int k = 0; k <= Trebuchet; ++k) {
            double obs = double(cnt[k]) / tot;
            compShare[k] = (1.0 - alpha) * compShare[k] + alpha * obs;
        }
        compInit = true;
    }
}

int countActiveCollectors() {
    int n = 0;
    for (int i = 0; i < G.oreN; ++i) if (G.oreBid[i] >= 0 && G.oreLeft[i] != 0) n++;
    return n;
}

void economyPhaseOld() {
    moneyLeft = G.o->money;
    popLeft = G.o->cap - G.o->pop;
    G.turnPlaced.clear();
    G.turnPlacedOre.clear();
    const Obs& o = *G.o;
    int bp = -1, bo = -1;

    int totalCol = 0, totalRax = 0, totalAcadB = 0;
    for (auto& b : o.buildings) {
        if (b.team != o.me || b.hp <= 0) continue;
        if (b.kind == Collector) totalCol++;
        if (b.kind == Barracks) totalRax++;
        if (b.kind == Academy) totalAcadB++;
    }

    bool wantKing = (o.age == 1 && o.upgrade == 0 && totalCol >= 3 && (totalRax >= 2 || o.round >= 45));
    bool wantOverlord = (o.age == 2 && o.upgrade == 0 && G.casDone >= 1 &&
                         (totalRax >= 4 && totalCol >= 4 || o.round >= 145 && totalCol >= 3));

    // Determine strategic savings target (reserve floor for training)
    int saveTarget = 0;
    bool techSaving = false;
    if (wantKing) saveTarget = 280;
    else if (o.age >= 2 && o.upgrade == 0) {
        if (o.age == 2 && G.casAll == 0) saveTarget = 260;
        else if (wantOverlord) saveTarget = 520;
    }
    if (o.age == 3 && o.upgrade == 0) {
        if (totalAcadB == 0) saveTarget = 180;
        else if (G.acadDone >= 1 && o.research < 0) {
            if (!(o.mask & (1 << Powder))) { saveTarget = 260; techSaving = true; }
            else if (!(o.mask & (1 << Veterans))) { saveTarget = 300; techSaving = true; }
            else if (!(o.mask & (1 << Mining)) && countActiveCollectors() >= 4) { saveTarget = 180; techSaving = true; }
        }
    }
    (void)techSaving;
    if (g_emergencyDefense) saveTarget = 0;
    // If upgrading currently, saveTarget stays 0 -> train at full speed during upgrade!

    // 1. Initial barracks immediately
    if (totalRax == 0 && moneyLeft >= prices[Barracks]) {
        if (findBuildSpot(Barracks, -1, bp)) { if (tryBuild(Barracks, bp)) totalRax++; }
    }

    // 2. Collectors on best free ores
    int desiredCol = (o.age == 1 ? 4 : (o.age == 2 ? 6 : 8));
    int boughtThisTurn = 0;
    bool failedOreRange = false;
    int rangeFailOre = -1;
    while (totalCol < desiredCol && boughtThisTurn < 2) {
        int bestOreIdx = -1, bestCp = -1, bestScore = -1 << 28;
        failedOreRange = false; rangeFailOre = -1;
        int maxOreD = o.age >= 2 ? 26 : 20;
        for (int i = 0; i < G.oreN; ++i) {
            if (G.oreOwner[i] >= 0) continue; // owned by us or enemy
            if (G.oreBid[i] >= 0) continue;
            if (G.oreLeft[i] == 0) continue;
            int op = G.orePos[i];
            int hd = 999;
            for (int k = 0; k < G.myBaseN; ++k) hd = min(hd, distance(op, G.myBasePos[k]));
            if (hd > maxOreD) continue;
            // skip ores heavily infested by visible enemies
            int enNear = 0;
            for (auto& u : o.units) if (u.team != o.me && u.hp > 0 && distance(u.pos, op) <= 8) enNear++;
            if (enNear >= 4) continue;
            bool anySpot = false;
            for (int cp : neighbors(op)) {
                if (placementsClash(Collector, cp, op)) continue;
                if (!o.can_build(Collector, cp, op)) continue;
                anySpot = true;
                if (moneyLeft < prices[Collector]) continue;
                int sc = -hd * 8 + (G.oreRich[i] ? 55 : 0) - enNear * 20;
                // prefer spots toward own base side
                for (auto& b : o.buildings) if (b.team != o.me && b.hp > 0 && distance(b.pos, cp) <= 14) sc -= 50;
                if (sc > bestScore) { bestScore = sc; bestOreIdx = i; bestCp = cp; }
            }
            if (!anySpot) {
                // check geometrically whether an unbuilt collector neighbor exists (for beacon extension)
                for (int cp : neighbors(op)) {
                    char tc = o.tiles[cp];
                    if (tc != '.' && tc != '^') continue;
                    if (rangeFailOre < 0 || hd < bestScore) { rangeFailOre = i; failedOreRange = true; break; }
                }
            }
        }
        if (bestOreIdx < 0 || bestCp < 0 || moneyLeft < prices[Collector]) break;
        // Budget: buy early collectors freely; after 3, only buy above savings floor
        int floorKeep = 0;
        if (o.age == 1 && totalCol < 3) floorKeep = 0;
        else floorKeep = saveTarget;
        if (moneyLeft - prices[Collector] < floorKeep) break;
        if (!tryBuild(Collector, bestCp, G.orePos[bestOreIdx])) break;
        boughtThisTurn++;
    }
    totalCol += boughtThisTurn;

    // Forward beacon extension if desired ore is out of build range
    if (desiredCol > totalCol && failedOreRange && rangeFailOre >= 0) {
        int beaconCnt = 0;
        for (auto& b : o.buildings) if (b.team == o.me && b.kind == Beacon && b.hp > 0) beaconCnt++;
        if (beaconCnt < 4 && moneyLeft >= prices[Beacon] + max(0, saveTarget - 60)) {
            int op = G.orePos[rangeFailOre];
            int bestB = -1, bestD = 1 << 28;
            int r0 = op / 50, c0 = op % 50;
            for (int r = max(0, r0 - 7); r <= min(49, r0 + 7); ++r)
                for (int col = max(0, c0 - 9); col <= min(49, c0 + 9); ++col) {
                    int p = r * 50 + col;
                    if (!valid(p)) continue;
                    int dOre = distance(p, op);
                    if (dOre < 1 || dOre > 5) continue;
                    int hd = 999;
                    for (int k = 0; k < G.myBaseN; ++k) hd = min(hd, distance(p, G.myBasePos[k]));
                    if (placementsClash(Beacon, p, -1)) continue;
                    if (!o.can_build(Beacon, p)) continue;
                    if (hd < bestD) { bestD = hd; bestB = p; }
                }
            if (bestB >= 0) tryBuild(Beacon, bestB);
        }
    }

    // 3. Barracks expansion & Castle construction
    int targetRax = (o.age == 1 ? 2 : (o.age == 2 ? 5 : 7));
    int maxCap = o.age == 1 ? 45 : (o.age == 2 ? 75 : 110);
    bool capPressure = (o.cap < maxCap && o.cap - o.pop < 16);

    // Second early barracks before saving king if cheap
    if (o.age == 1 && totalRax < 2 && moneyLeft >= prices[Barracks]) {
        if (moneyLeft - prices[Barracks] >= 60 || totalRax == 0) {
            if (findBuildSpot(Barracks, -1, bp)) { if (tryBuild(Barracks, bp)) totalRax++; }
        }
    }

    // Castle at age 2 as soon as affordable
    if (o.age >= 2 && G.casAll == 0 && moneyLeft >= prices[Castle]) {
        if (findBuildSpot(Castle, -1, bp)) tryBuild(Castle, bp);
    }

    // Expand barracks 2..N and cap relief
    if (totalRax < targetRax || capPressure) {
        if (moneyLeft - prices[Barracks] >= saveTarget + 25 || (o.age == 1 && !wantKing && totalRax < 2)) {
            if (findBuildSpot(Barracks, -1, bp)) { if (tryBuild(Barracks, bp)) totalRax++; }
        }
    }
    // Second castle when rich and below cap
    if (o.age >= 2 && G.casAll == 1 && o.cap < maxCap && moneyLeft - prices[Castle] >= saveTarget + 180 && o.round > 220) {
        if (findBuildSpot(Castle, -1, bp)) G.casAll += tryBuild(Castle, bp) ? 1 : 0;
    }

    // Defense towers from surplus
    if (o.age >= 2 && moneyLeft >= saveTarget + 170 && G.towDone < 3) {
        if (findBuildSpot(Tower, -1, bp)) { if (tryBuild(Tower, bp)) G.towDone++; }
    }
    if (o.age >= 3 && (o.mask & (1 << Powder)) && moneyLeft >= saveTarget + 520 && G.towDone < 5) {
        if (findBuildSpot(Cannon, -1, bp)) { if (tryBuild(Cannon, bp)) G.towDone++; }
    }

    // Age upgrades
    bool upgradeOrdered = false;
    if (wantKing && moneyLeft >= 280) {
        G.c->upgrade(); moneyLeft -= 280; upgradeOrdered = true;
    } else if (wantOverlord && moneyLeft >= 520) {
        G.c->upgrade(); moneyLeft -= 520; upgradeOrdered = true;
    }

    // Academy & research
    if (o.age == 3 && totalAcadB == 0 && moneyLeft >= prices[Academy]) {
        if (findBuildSpot(Academy, -1, bp)) tryBuild(Academy, bp);
    }
    if (o.age >= 3 && o.research < 0) {
        if (!(o.mask & (1 << Powder)) && o.can_research(Powder) && moneyLeft >= tech_price(Powder)) {
            G.c->research(Powder); moneyLeft -= tech_price(Powder);
        } else if ((o.mask & (1 << Powder)) && !(o.mask & (1 << Veterans)) && o.can_research(Veterans) && moneyLeft >= tech_price(Veterans)) {
            G.c->research(Veterans); moneyLeft -= tech_price(Veterans);
        } else if ((o.mask & (1 << Veterans)) && !(o.mask & (1 << Mining)) && countActiveCollectors() >= 4 && o.can_research(Mining) && moneyLeft >= tech_price(Mining)) {
            G.c->research(Mining); moneyLeft -= tech_price(Mining);
        }
    }

    int reserve = 0;
    if (!upgradeOrdered) reserve = saveTarget;
    if (!upgradeOrdered && !g_emergencyDefense && o.age == 3 && G.acadDone >= 1 && o.research < 0) {
        if (!(o.mask & (1 << Powder))) reserve = 260;
        else if (!(o.mask & (1 << Veterans))) reserve = 300;
    }
    g_reserve = reserve;
}

int g_trainFloor = 0;
int g_desperate = 0;
int g_startAge2 = 0;
int t_trebThisTurn = 0, t_balThisTurn = 0, t_cheapThisTurn = 0;

int s_rampGoal = 0, s_rampFloor = 0, s_rampRate = 10;

void economyPhase() {
    moneyLeft = G.o->money;
    popLeft = G.o->cap - G.o->pop;
    G.turnPlaced.clear();
    G.turnPlacedOre.clear();
    const Obs& o = *G.o;
    if (o.round == 1) { g_startAge2 = (o.age >= 2) ? 1 : 0; s_rampGoal = 0; s_rampFloor = 0; s_rampRate = 10; }

    int colAll = 0, colDone = 0, raxAll = 0, raxDone = 0, casAll = 0, casDone = 0;
    int acadAll = 0, acadDone = 0, towAll = 0, beaconAll = 0;
    for (auto& b : o.buildings) {
        if (b.team != o.me || b.hp <= 0) continue;
        bool fin = (b.left == 0);
        if (b.kind == Collector) { colAll++; if (fin) colDone++; }
        else if (b.kind == Barracks) { raxAll++; if (fin) raxDone++; }
        else if (b.kind == Castle) { casAll++; if (fin) casDone++; }
        else if (b.kind == Academy) { acadAll++; if (fin) acadDone++; }
        else if (b.kind == Tower || b.kind == Cannon) { if (fin) towAll++; }
        else if (b.kind == Beacon) { beaconAll++; }
    }
    G.casAll = casAll; G.casDone = casDone; G.raxDone = raxDone; G.colDone = colDone;

    int home = G.myBaseN > 0 ? G.myBasePos[0] : (o.me < (int)o.bases.size() ? o.bases[o.me] : 1250);
    int nearBaseEnPow = 0, myNearHomePow = 0, myCombat = 0;
    for (auto& v : o.units) {
        if (v.hp <= 0) continue;
        int d = distance(v.pos, home);
        if (v.team != o.me) {
            if (d <= 12) nearBaseEnPow += prices[v.kind];
        } else if (v.kind != Scout && v.kind != Medic) {
            myCombat++;
            if (d <= 14) myNearHomePow += prices[v.kind];
        }
    }
    g_desperate = 0;
    {
        int enVeryClose = 0;
        for (auto& v : o.units) if (v.team != o.me && v.hp > 0 && distance(v.pos, home) <= 9) enVeryClose++;
        bool bh = false;
        for (int k = 0; k < G.myBaseN; ++k) if (baseWasHurt(G.myBasePos[k])) bh = true;
        if (bh && nearBaseEnPow >= 200 && enVeryClose >= 4 && myNearHomePow * 2 < nearBaseEnPow) g_desperate = 1;
    }

    // First two barracks built early so production capacity exists before savings ramp
    if (raxAll == 0 && moneyLeft >= prices[Barracks]) {
        int bp = -1;
        if (findBuildSpot(Barracks, -1, bp) && tryBuild(Barracks, bp)) raxAll++;
    }
    if (o.age == 1 && raxAll < 2 && moneyLeft - prices[Barracks] >= 20) {
        int bp = -1;
        if (findBuildSpot(Barracks, -1, bp) && tryBuild(Barracks, bp)) raxAll++;
    }

    bool paidBig = false;
    static int s_saveKind = 0, s_saveSince = 0, s_saveCooldown = 0;
    if (o.round == 1) { s_saveKind = 0; s_saveSince = 0; s_saveCooldown = 0; }
    auto calcSaveTarget = [&]() -> int {
        if (paidBig || o.upgrade > 0 || o.research >= 0) { s_saveKind = 0; return 0; }
        if (g_desperate || (nearBaseEnPow >= 220 && myNearHomePow * 2 < nearBaseEnPow)) return 0;
        int wantK = 0, wantT = 0, cruise = 55, minArmy = 12, maxDur = 22;
        if (o.age == 1) {
            wantK = 1; wantT = 280; cruise = 40; minArmy = 7; maxDur = 22;
        } else if (o.age == 2) {
            if (casAll == 0) { wantK = 2; wantT = 260; cruise = 40; minArmy = 9; maxDur = 22; }
            else if (casDone == 0) { return 50; }
            else { wantK = 3; wantT = 520; cruise = 65; minArmy = 16; maxDur = 32; }
        } else {
            if (acadAll == 0) { wantK = 4; wantT = 180; cruise = 50; minArmy = 14; maxDur = 20; }
            else if (o.research < 0) {
                int tpSave = 0;
                if (!(o.mask & (1 << Powder))) tpSave = 260;
                else if (!(o.mask & (1 << Veterans))) tpSave = 300;
                else if (!(o.mask & (1 << Mining)) && countActiveCollectors() >= 4) tpSave = 180;
                if (tpSave > 0) { wantK = 5; wantT = tpSave; cruise = 65; minArmy = 18; maxDur = 24; }
            }
        }
        if (s_saveKind != 0) {
            int activeMax = (s_saveKind == 3 ? 32 : 23);
            if (o.round - s_saveSince >= activeMax && moneyLeft < wantT - 100) {
                s_saveKind = 0; s_saveCooldown = o.round + 16;
                return cruise;
            }
            return wantT > 0 ? wantT : 280;
        }
        if (wantK == 0 || o.round < s_saveCooldown) return cruise;
        if (myCombat >= minArmy || moneyLeft >= wantT - 40) {
            s_saveKind = wantK; s_saveSince = o.round;
            return wantT;
        }
        return cruise;
    };

    bool wantKingUp = (o.age == 1 && o.upgrade == 0);
    bool wantOLUp = (o.age == 2 && o.upgrade == 0 && casDone >= 1);
    if (wantKingUp && moneyLeft >= 280) {
        G.c->upgrade(); moneyLeft -= 280; paidBig = true;
    } else if (wantOLUp && moneyLeft >= 520) {
        G.c->upgrade(); moneyLeft -= 520; paidBig = true;
    }

    if (o.age >= 2 && casAll == 0 && moneyLeft >= prices[Castle]) {
        int bp = -1;
        if (findBuildSpot(Castle, -1, bp) && tryBuild(Castle, bp)) { casAll++; paidBig = true; }
    }

    int techFloor = calcSaveTarget();
    int buildFloor = (techFloor > 120 ? techFloor : 40);
    bool raxSpotFound = false, colSpotFound = false, boughtRaxNow = false;

    int targetRax = (o.age == 1 ? 2 : (o.age == 2 ? 4 : 5));
    int maxCap = o.age == 1 ? 45 : (o.age == 2 ? 75 : 110);
    bool capPressure = (o.cap - o.pop < 10 && o.cap < maxCap);
    if (raxAll < targetRax || (capPressure && raxAll < targetRax + 1)) {
        int bp = -1;
        if (findBuildSpot(Barracks, -1, bp)) {
            raxSpotFound = true;
            if (moneyLeft - prices[Barracks] >= buildFloor && tryBuild(Barracks, bp)) { raxAll++; boughtRaxNow = true; }
        }
    }

    int desiredCol = (o.age == 1 ? 4 : (o.age == 2 ? 5 : 6));
    int boughtCol = 0;
    bool failedOreRange = false;
    int rangeFailOre = -1, rangeFailDist = 1 << 28;
    int maxOreD = o.age >= 2 ? 30 : 22;
    while (colAll < desiredCol && boughtCol < 1) {
        int bestOreIdx = -1, bestCp = -1, bestScore = -1 << 28;
        for (int i = 0; i < G.oreN; ++i) {
            if (G.oreOwner[i] >= 0 || G.oreBid[i] >= 0 || G.oreLeft[i] == 0) continue;
            int op = G.orePos[i];
            int hd = distance(op, home);
            if (hd > maxOreD) continue;
            int enNear = 0;
            for (auto& u : o.units) if (u.team != o.me && u.hp > 0 && distance(u.pos, op) <= 8) enNear++;
            if (enNear >= 3) continue;
            bool geomSpot = false;
            for (int cp : neighbors(op)) {
                char tc = o.tiles[cp];
                if (tc != '.' && tc != '^') continue;
                geomSpot = true;
                if (placementsClash(Collector, cp, op)) continue;
                if (!o.can_build(Collector, cp, op)) continue;
                int sc = -hd * 8 + (G.oreRich[i] ? 130 : 0) - enNear * 25;
                if (sc > bestScore) { bestScore = sc; bestOreIdx = i; bestCp = cp; }
            }
            if (geomSpot && hd < rangeFailDist) {
                bool buildableAny = false;
                for (int cp : neighbors(op)) if (o.can_build(Collector, cp, G.orePos[i])) { buildableAny = true; break; }
                if (!buildableAny) { rangeFailDist = hd; rangeFailOre = i; failedOreRange = true; }
            }
        }
        if (bestOreIdx < 0 || bestCp < 0) break;
        colSpotFound = true;
        int colFloorKeep = (techFloor > 120 && colAll >= 3 ? techFloor : 0);
        if (moneyLeft - prices[Collector] < colFloorKeep) break;
        if (!tryBuild(Collector, bestCp, G.orePos[bestOreIdx])) break;
        boughtCol++; colAll++;
    }

    if (desiredCol > colAll && failedOreRange && rangeFailOre >= 0 && o.round >= 25 && beaconAll < 3) {
        if (moneyLeft - prices[Beacon] >= buildFloor && moneyLeft - prices[Beacon] >= 0) {
            int op = G.orePos[rangeFailOre];
            int bestB = -1, bestD = 1 << 28;
            int r0 = op / 50, c0 = op % 50;
            for (int r = max(0, r0 - 6); r <= min(49, r0 + 6); ++r)
                for (int col = max(0, c0 - 8); col <= min(49, c0 + 8); ++col) {
                    int p = r * 50 + col;
                    if (!valid(p)) continue;
                    int dOre = distance(p, op);
                    if (dOre < 1 || dOre > 5) continue;
                    if (placementsClash(Beacon, p, -1) || !o.can_build(Beacon, p)) continue;
                    if (dOre < bestD) { bestD = dOre; bestB = p; }
                }
            if (bestB >= 0) tryBuild(Beacon, bestB);
        }
    }

    if (o.age == 3 && acadAll == 0 && moneyLeft >= prices[Academy]) {
        int bp = -1;
        if (findBuildSpot(Academy, -1, bp) && tryBuild(Academy, bp)) { acadAll++; paidBig = true; }
    }

    if (o.age >= 3 && o.research < 0 && !paidBig) {
        if (!(o.mask & (1 << Powder))) {
            if (moneyLeft >= tech_price(Powder) && o.can_research(Powder)) {
                G.c->research(Powder); moneyLeft -= tech_price(Powder); paidBig = true;
            }
        } else if (!(o.mask & (1 << Veterans)) && moneyLeft >= tech_price(Veterans) && o.can_research(Veterans)) {
            G.c->research(Veterans); moneyLeft -= tech_price(Veterans); paidBig = true;
        } else if ((o.mask & (1 << Veterans)) && !(o.mask & (1 << Mining)) && countActiveCollectors() >= 4 && moneyLeft >= tech_price(Mining) && o.can_research(Mining)) {
            G.c->research(Mining); moneyLeft -= tech_price(Mining); paidBig = true;
        }
    }

    if (towAll < (o.age >= 2 ? 2 : 1) && o.round >= 25) {
        int bp = -1;
        if (moneyLeft - prices[Tower] >= calcSaveTarget() && findBuildSpot(Tower, home, bp) && tryBuild(Tower, bp)) towAll++;
    }

    static int s_smallStreak = 0, s_smallBanUntil = 0;
    if (o.round == 1) { s_smallStreak = 0; s_smallBanUntil = 0; }
    int tf = calcSaveTarget();
    int smallFloor = 0;
    if (tf == 0 && !boughtCol && !boughtRaxNow && o.round >= s_smallBanUntil) {
        int wantRaxNow = (o.age == 1 ? 2 : (o.age == 2 ? 4 : 5));
        int wantColNow = (o.age == 1 ? 3 : (o.age == 2 ? 5 : 6));
        if (raxAll < wantRaxNow && raxSpotFound) smallFloor = 65;
        else if (colAll < wantColNow && colSpotFound) smallFloor = 70;
    }
    if (smallFloor > 0) {
        s_smallStreak++;
        if (s_smallStreak > 5) { smallFloor = 0; s_smallBanUntil = o.round + 12; s_smallStreak = 0; }
    } else s_smallStreak = 0;
    if (smallFloor > tf) tf = smallFloor;
    g_trainFloor = tf;
    g_reserve = tf;
}

int chooseTrainKind(const Building& b, int combatN, int reserve) {
    const Obs& o = *G.o;
    // Scouts early
    if (myKindCnt[Scout] < 2 && o.round < 80 && (b.id % 3 == 0) && moneyLeft >= prices[Scout] + reserve + 20) return Scout;

    // Trebuchets up to 3-4 in age 3
    if (o.unlocked(Trebuchet) && myKindCnt[Trebuchet] < 4) {
        int need = myKindCnt[Trebuchet] < 2 ? 0 : 30;
        if (moneyLeft - prices[Trebuchet] >= reserve + need) return Trebuchet;
    }
    // Ballistas for age 2 siege / support
    int wantBal = o.age == 2 ? 3 : (myKindCnt[Trebuchet] >= 3 ? 1 : 2);
    if (o.unlocked(Ballista) && myKindCnt[Ballista] < wantBal && moneyLeft - prices[Ballista] >= reserve) return Ballista;
    // Medics for sustain
    if (o.round > 90 && myKindCnt[Medic] < max(1, combatN / 22) && moneyLeft - prices[Medic] >= reserve + 20) return Medic;

    // Core adaptive weights
    double w[11];
    for (int k = 0; k <= Trebuchet; ++k) w[k] = 0.001;
    double sArch = compShare[Archer] + compShare[Rider] + compShare[Gunner];
    double sSpear = compShare[Spear] + compShare[Sapper];
    double sKnight = compShare[Knight];

    if (o.age == 1) {
        w[Spear] = 0.22 + 0.9 * sKnight;
        w[Shield] = 0.24 + 0.7 * sArch;
        w[Archer] = 0.44 + 0.9 * sSpear;
        if (combatN >= 6 && myKindCnt[Sapper] < max(2, combatN / 10)) w[Sapper] = 0.08;
    } else if (o.age == 2) {
        w[Spear] = 0.12 + 0.8 * sKnight;
        w[Shield] = 0.16 + 0.5 * sArch;
        w[Archer] = 0.18 + 0.7 * sSpear;
        w[Knight] = 0.30 + 0.4 * sArch;
        w[Rider] = 0.14;
        if (myKindCnt[Sapper] < max(2, combatN / 14)) w[Sapper] = 0.06;
    } else {
        if (o.unlocked(Gunner)) {
            w[Gunner] = 0.36 + 0.4 * sSpear;
            w[Knight] = 0.25 + 0.3 * sArch;
            w[Spear] = 0.09 + 0.7 * sKnight;
            w[Shield] = 0.11 + 0.4 * sArch;
            w[Archer] = 0.07;
            w[Rider] = 0.06;
        } else {
            w[Knight] = 0.36;
            w[Rider] = 0.16;
            w[Spear] = 0.14 + 0.5 * sKnight;
            w[Shield] = 0.16 + 0.3 * sArch;
            w[Archer] = 0.14 + 0.4 * sSpear;
        }
    }
    for (int k = 0; k <= Rider; ++k) if (!o.unlocked(k)) w[k] = 0;
    w[Gunner] = o.unlocked(Gunner) ? w[Gunner] : 0;
    if (w[Sapper] > 0 && !o.unlocked(Sapper)) w[Sapper] = 0;

    int bestK = Spear;
    double bestD = 1e18;
    for (int k = 0; k <= Gunner; ++k) {
        if (w[k] <= 0.0) continue;
        double d = (myKindCnt[k] + 0.5) / w[k];
        if (d < bestD) { bestD = d; bestK = k; }
    }
    // Castle double-speed: prefer high-value units
    if (b.kind == Castle && bestK != Knight && bestK != Gunner && bestK != Trebuchet) {
        int alt = -1;
        double bd = 1e18;
        int cands[4] = {Gunner, Knight, Rider, Ballista};
        for (int c = 0; c < 4; ++c) {
            int k = cands[c];
            if (!o.unlocked(k) || w[k] <= 0.0) continue;
            double d = (myKindCnt[k] + 0.5) / w[k];
            if (d < bd) { bd = d; alt = k; }
        }
        if (alt >= 0) bestK = alt;
    }
    return bestK;
}

void trainingPhaseOld() {
    const Obs& o = *G.o;
    // Count threats near our assets
    int threat = 0;
    for (auto& v : o.units) {
        if (v.team == o.me || v.hp <= 0) continue;
        bool near = false;
        for (int k = 0; k < G.myBaseN; ++k) if (distance(v.pos, G.myBasePos[k]) <= 16) near = true;
        if (!near) {
            for (auto& b : o.buildings) if (b.team == o.me && b.kind != Wall && distance(b.pos, v.pos) <= 9) { near = true; break; }
        }
        if (near) threat++;
    }
    (void)threat;
    int reserve = g_emergencyDefense ? 0 : g_reserve;

    int combatN = 0;
    for (int k = 0; k <= Trebuchet; ++k) if (k != Scout && k != Medic) combatN += myKindCnt[k];

    vector<int> bIdx;
    for (int i = 0; i < (int)o.buildings.size(); ++i) {
        auto& b = o.buildings[i];
        if (b.team == o.me && b.hp > 0 && b.left == 0 && (b.kind == Barracks || b.kind == Castle)) bIdx.push_back(i);
    }
    // Castles first
    for (size_t i = 0; i < bIdx.size(); ++i)
        for (size_t j = i + 1; j < bIdx.size(); ++j)
            if (o.buildings[bIdx[j]].kind == Castle && o.buildings[bIdx[i]].kind != Castle)
                swap(bIdx[i], bIdx[j]);

    for (int bi : bIdx) {
        const Building& b = o.buildings[bi];
        int canAdd = 4 - b.queue;
        if (canAdd <= 0) continue;
        int maxOrders = 2;
        for (int t = 0; t < maxOrders && t < canAdd; ++t) {
            if (popLeft <= 0) break;
            int k = chooseTrainKind(b, combatN, reserve);
            if (!o.unlocked(k)) k = Spear;
            int cost = prices[k], w = weight(k);
            if (moneyLeft - cost < reserve || popLeft < w) {
                // fallback to affordable cheap counter unit above reserve
                int alt = -1;
                int cands[3] = {Spear, Archer, Shield};
                for (int c = 0; c < 3; ++c) {
                    int ck = cands[c];
                    if (o.unlocked(ck) && moneyLeft - prices[ck] >= reserve && popLeft >= 1) { alt = ck; break; }
                }
                if (alt < 0) break;
                k = alt; cost = prices[k]; w = weight(k);
            }
            G.c->train(b.id, k);
            moneyLeft -= cost;
            popLeft -= w;
            myKindCnt[k]++;
            combatN++;
        }
    }
}

int g_cumTrained[24];
int mt_prevId[600], mt_prevKind[600], mt_prevN = 0, mt_lostOre = 0, mt_minRallyUntil = 0, mt_oreAtPushStart = 0, mt_startOre = 0;

int pickCUnit(const int have[], int floor, int combatField) {
    const Obs& o = *G.o;
    if (have[Scout] < 1 && o.round < 70 && moneyLeft - prices[Scout] >= floor) return Scout;
    double sArch = compShare[Archer] + compShare[Rider] * 0.7 + compShare[Gunner];
    double sInf = compShare[Spear] + compShare[Sapper];
    double w[11] = {0};
    w[Spear] = 0.36 + 1.5 * compShare[Knight];
    w[Shield] = 0.20 + 0.8 * compShare[Archer];
    w[Archer] = 0.28 + 0.7 * sInf;
    if (o.unlocked(Rider)) w[Rider] = 0.06;
    if (g_cumTrained[Sapper] < 8 && combatField >= 6) w[Sapper] = 0.06;
    if (o.round >= 30 && have[Medic] < min(3, max(1, combatField / 16))) w[Medic] = 0.25;

    int cands[7] = {Spear, Shield, Archer, Sapper, Rider, Medic, Scout};
    int bestK = -1;
    double bestD = 1e18;
    for (int i = 0; i < 7; ++i) {
        int k = cands[i];
        if (!o.unlocked(k) || w[k] <= 0.0) continue;
        if (moneyLeft - prices[k] < floor || weight(k) > popLeft) continue;
        double d = (g_cumTrained[k] + 0.5) / w[k];
        if (d < bestD) { bestD = d; bestK = k; }
    }
    return bestK;
}

int pickEUnit(const int have[], int floor, int combatField) {
    const Obs& o = *G.o;
    if (o.unlocked(Trebuchet)) {
        int wantT = (combatField >= 24 ? 3 : 2);
        if (have[Trebuchet] < wantT && t_trebThisTurn < 1 && moneyLeft - prices[Trebuchet] >= floor && popLeft >= weight(Trebuchet)) return Trebuchet;
    }
    double sArch = compShare[Archer] + compShare[Rider] * 0.7 + compShare[Gunner];
    double sInf = compShare[Spear] + compShare[Sapper];
    double w[11] = {0};
    if (o.unlocked(Gunner)) {
        w[Gunner] = 0.58 + 0.25 * sInf;
        w[Knight] = 0.32 + 0.45 * sArch;
        w[Ballista] = (have[Ballista] < 3 ? 0.35 : 0.10);
    } else {
        w[Knight] = 0.62 + 0.6 * sArch;
        w[Ballista] = (have[Ballista] < 3 ? 0.85 : 0.22);
    }
    int cands[3] = {Gunner, Knight, Ballista};
    int bestK = -1;
    double bestD = 1e18;
    for (int i = 0; i < 3; ++i) {
        int k = cands[i];
        if (!o.unlocked(k) || w[k] <= 0.0) continue;
        if (k == Ballista && have[Ballista] + t_balThisTurn >= 5) continue;
        if (moneyLeft - prices[k] < floor || weight(k) > popLeft) continue;
        double d = (g_cumTrained[k] + 0.5) / w[k];
        if (d < bestD) { bestD = d; bestK = k; }
    }
    return bestK;
}

int pickTrainUnit(const Building& b, const int have[], int floor, int combatField) {
    const Obs& o = *G.o;
    if (have[Scout] < 1 && o.round < 60 && moneyLeft - prices[Scout] >= floor) return Scout;
    double sArch = compShare[Archer] + compShare[Rider] * 0.5 + compShare[Gunner] * 0.7 + compShare[Ballista] * 0.9;
    double sInf = compShare[Spear] + compShare[Sapper];
    double sMelee = compShare[Knight] + compShare[Spear] + compShare[Shield];
    double w[11] = {0};
    w[Spear] = 0.20 + 2.0 * compShare[Knight] + 0.4 * compShare[Rider];
    w[Shield] = 0.22 + 1.2 * compShare[Archer] + 0.4 * compShare[Ballista];
    w[Archer] = 0.22 + 0.4 * sInf;
    if (o.unlocked(Rider)) w[Rider] = 0.08 + 0.2 * compShare[Archer];
    if (g_cumTrained[Sapper] < 8 && combatField >= 8) w[Sapper] = 0.04;
    if (o.round >= 35 && have[Medic] < min(4, max(1, combatField / 12))) w[Medic] = 0.18;
    if (o.unlocked(Knight)) w[Knight] = 0.46 + 0.7 * sArch;
    if (o.unlocked(Ballista)) w[Ballista] = (have[Ballista] < 4 ? (0.34 + 0.3 * sMelee) : 0.08);
    if (o.unlocked(Gunner)) w[Gunner] = 0.65 + 0.3 * sInf;
    if (o.unlocked(Trebuchet) && have[Trebuchet] + t_trebThisTurn < 3) w[Trebuchet] = (combatField >= 14 ? 0.24 : 0.12);
    if (b.kind == Castle) {
        w[Spear] *= 0.6; w[Shield] *= 0.6; w[Archer] *= 0.7;
        w[Knight] *= 1.3; w[Gunner] *= 1.3;
    }
    int bestK = -1;
    double bestD = 1e18;
    for (int k = 0; k <= Trebuchet; ++k) {
        if (w[k] <= 0.0 || !o.unlocked(k)) continue;
        if (k == Ballista && have[Ballista] + t_balThisTurn >= 5) continue;
        int cost = prices[k], wt = weight(k);
        if (moneyLeft - cost < floor || wt > popLeft) continue;
        if (k == Trebuchet && moneyLeft - cost < floor + 40) continue;
        double d = (g_cumTrained[k] + 0.5) / w[k];
        if (d < bestD) { bestD = d; bestK = k; }
    }
    return bestK;
}

void trainingPhase() {
    const Obs& o = *G.o;
    t_trebThisTurn = 0; t_balThisTurn = 0; t_cheapThisTurn = 0;
    if (o.round == 1) memset(g_cumTrained, 0, sizeof(g_cumTrained));

    int strategicFloor = g_trainFloor;

    vector<int> bIdx;
    for (int i = 0; i < (int)o.buildings.size(); ++i) {
        auto& b = o.buildings[i];
        if (b.team == o.me && b.hp > 0 && b.left == 0 && (b.kind == Barracks || b.kind == Castle)) bIdx.push_back(i);
    }
    for (size_t i = 0; i < bIdx.size(); ++i) {
        for (size_t j = i + 1; j < bIdx.size(); ++j) {
            auto& A = o.buildings[bIdx[i]];
            auto& B = o.buildings[bIdx[j]];
            bool sw = false;
            if (A.queue != B.queue) sw = (B.queue < A.queue);
            else if (A.kind != B.kind) sw = (B.kind == Castle);
            if (sw) swap(bIdx[i], bIdx[j]);
        }
    }

    int have[24];
    memcpy(have, myKindCnt, sizeof(have));
    int combatField = 0;
    for (int k = 0; k <= Trebuchet; ++k) if (k != Scout && k != Medic) combatField += myKindCnt[k];

    for (int bi : bIdx) {
        const Building& b = o.buildings[bi];
        int added = 0;
        while (b.queue + added < 2 && popLeft > 0) {
            if (G.c->orders.size() > 490) break;
            int k = pickTrainUnit(b, have, strategicFloor, combatField);
            if (k < 0 || !o.unlocked(k)) break;
            int cost = prices[k], w = weight(k);
            int fl = strategicFloor;
            if (moneyLeft - cost < fl) break;
            if (popLeft < w) break;

            G.c->train(b.id, k);
            moneyLeft -= cost;
            popLeft -= w;
            myKindCnt[k]++; have[k]++;
            g_cumTrained[k]++;
            if (k == Trebuchet) t_trebThisTurn++;
            if (k == Ballista) t_balThisTurn++;
            combatField++;
            added++;
        }
    }
}

bool enemyNearPos(int p, int rad) {
    for (auto& v : G.o->units) if (v.team != G.o->me && v.hp > 0 && distance(v.pos, p) <= rad) return true;
    return false;
}

int averagePositions(const vector<int>& ps) {
    if (ps.empty()) return -1;
    double sx = 0, sz = 0;
    for (int p : ps) { sx += axial(p); sz += p / 50; }
    double ax = sx / ps.size(), z = sz / ps.size();
    int row = (int)(z >= 0 ? z + 0.5 : z - 0.5);
    int col = (int)(ax + row / 2.0 + (ax + row / 2.0 >= 0 ? 0.5 : -0.5));
    int p = row * 50 + col;
    if (!valid(p)) p = ps[0];
    return p;
}

const Building* pickSiegeBldInRange(const Unit& u, int dmin, int dmax) {
    const Building* best = nullptr;
    int bestSc = -1 << 28;
    for (auto& b : G.o->buildings) {
        if (b.team == G.o->me || b.hp <= 0) continue;
        int d = distance(u.pos, b.pos);
        if (d < dmin || d > dmax) continue;
        int sc = -d * 8 - b.hp / 20;
        if (hasLOS(u.pos, b.pos)) sc += 40;
        if (b.kind == Base) sc += 200;
        else if (b.kind == Castle) sc += 170;
        else if (b.kind == Tower || b.kind == Cannon) sc += 160;
        else if (b.kind == Barracks) sc += 130;
        else if (b.kind == Academy) sc += 120;
        else if (b.kind == Collector) sc += 100;
        else if (b.kind == Wall) sc -= 80;
        if (sc > bestSc) { bestSc = sc; best = &b; }
    }
    return best;
}

bool canHitFromHere(const Unit& u, int tp) {
    int d = distance(u.pos, tp);
    int rng = unitRange(u, G.o->mask);
    if (u.kind == Trebuchet) return d >= 4 && d <= 9 && u.stationary >= 2;
    if (u.kind == Ballista) return d >= 1 && d <= rng && u.stationary >= 1;
    if (u.kind == Medic) return false;
    if (rng > 1) return d <= rng;
    return d <= 1;
}

void microPhaseUnused() {
    const Obs& o = *G.o;
    static int s_siteIdx = -1;
    if (o.round == 1) {
        g_mainGoal = -1; g_goalType = 0; g_goalLockUntil = 0; s_siteIdx = -1;
    }

    int home = G.myBaseN > 0 ? G.myBasePos[0] : 1250;
    vector<int> homeList;
    for (int i = 0; i < G.myBaseN; ++i) homeList.push_back(G.myBasePos[i]);
    if (!homeList.empty()) { int h = averagePositions(homeList); if (h >= 0) home = h; }

    vector<int> threatIdx;
    int nearBaseEnemies = 0;
    bool baseUnderAttack = false;
    int underAtkBase = home;
    int raidShrine = -1;

    for (int k = 0; k < G.myBaseN; ++k) if (baseWasHurt(G.myBasePos[k])) { baseUnderAttack = true; underAtkBase = G.myBasePos[k]; }
    static int s_raidCooldown = 0;
    if (o.round == 1) s_raidCooldown = 0;
    for (int s = 0; s < (int)o.sites.size(); ++s) {
        if (o.sites[s].owner == o.me && enemyNearPos(o.sites[s].pos, 2) && o.round >= s_raidCooldown) raidShrine = s;
    }

    for (int i = 0; i < (int)o.units.size(); ++i) {
        const auto& v = o.units[i];
        if (v.team == o.me || v.hp <= 0) continue;
        bool t = false;
        for (int k = 0; k < G.myBaseN; ++k) {
            int d = distance(v.pos, G.myBasePos[k]);
            if (d <= 16) t = true;
            if (d <= 13) {
                nearBaseEnemies++;
                if (underAtkBase == home) underAtkBase = G.myBasePos[k];
            }
        }
        if (nearBaseEnemies >= 3) baseUnderAttack = true;
        if (!t) {
            for (auto& bd : o.buildings) {
                if (bd.team == o.me && bd.kind != Wall && bd.hp > 0 && distance(bd.pos, v.pos) <= 9) { t = true; break; }
            }
        }
        if (!t && raidShrine >= 0) t = true; // raiders handled via shrine goal
        if (t) threatIdx.push_back(i);
    }

    vector<int> armyPos;
    for (auto& u : o.units) {
        if (u.team == o.me && u.hp > 0 && u.kind != Scout && u.kind != Medic) armyPos.push_back(u.pos);
    }
    int blobCenter = armyPos.empty() ? home : averagePositions(armyPos);
    if (blobCenter < 0) blobCenter = home;

    // Check current goal completion
    bool goalDone = (g_mainGoal < 0);
    if (g_goalType == 1) {
        if (s_siteIdx < 0 || s_siteIdx >= (int)o.sites.size()) goalDone = true;
        else if (o.sites[s_siteIdx].owner == o.me && !enemyNearPos(o.sites[s_siteIdx].pos, 2)) goalDone = true;
    } else if (g_goalType == 2) {
        bool anyAlive = false;
        for (int i = 0; i < G.enBaseN; ++i) if (G.enBaseAlive[i] && distance(G.enBasePos[i], g_mainGoal) <= 4) anyAlive = true;
        bool bldNear = false;
        for (auto& b : o.buildings) if (b.team != o.me && b.hp > 0 && distance(b.pos, g_mainGoal) <= 5) bldNear = true;
        if (!anyAlive && !bldNear) goalDone = true;
    } else if (g_goalType == 3) {
        if (threatIdx.empty() && !baseUnderAttack && nearBaseEnemies == 0) goalDone = true;
    }

    int shrinesOwnedByMe = 0;
    for (auto& s : o.sites) if (s.owner == o.me) shrinesOwnedByMe++;

    // Strategic goal selection with priorities: base defense > owned shrine raid > current valid goal > expansion
    bool doBaseDef = (baseUnderAttack || nearBaseEnemies >= 4);
    if (doBaseDef) {
        if (g_goalType != 3 || o.round >= g_goalLockUntil || baseUnderAttack) {
            g_mainGoal = underAtkBase;
            g_goalType = 3; s_siteIdx = -1;
            g_goalLockUntil = o.round + 10;
        }
    } else if (raidShrine >= 0 && (g_goalType != 1 || s_siteIdx != raidShrine)) {
        g_goalType = 1; s_siteIdx = raidShrine; g_mainGoal = o.sites[raidShrine].pos;
        g_goalLockUntil = o.round + 35;
        s_raidCooldown = o.round + 45;
    } else if (g_mainGoal < 0 || goalDone || o.round >= g_goalLockUntil || g_goalType == 3) {
        int bestS = -1, bestSS = 1 << 28;
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            if (o.sites[s].owner == o.me) continue;
            int enN = 0;
            for (auto& v : o.units) if (v.team != o.me && v.hp > 0 && distance(v.pos, o.sites[s].pos) <= 6) enN++;
            int dA = distance(blobCenter, o.sites[s].pos);
            int dH = distance(home, o.sites[s].pos);
            int sc = dA * 10 + dH * 3 + enN * 10;
            if (sc < bestSS) { bestSS = sc; bestS = s; }
        }
        int enBaseTarget = -1, bestBD = 1 << 28;
        for (int i = 0; i < G.enBaseN; ++i) {
            if (!G.enBaseAlive[i]) continue;
            int d = distance(blobCenter, G.enBasePos[i]);
            if (d < bestBD) { bestBD = d; enBaseTarget = G.enBasePos[i]; }
        }
        bool chooseShrine = (bestS >= 0);
        if (chooseShrine && enBaseTarget >= 0 && shrinesOwnedByMe >= 1 && (int)armyPos.size() >= 32) {
            int enAtS = 0;
            for (auto& v : o.units) if (v.team != o.me && v.hp > 0 && distance(v.pos, o.sites[bestS].pos) <= 6) enAtS++;
            int sd = distance(blobCenter, o.sites[bestS].pos);
            if (!(enAtS == 0 && sd < bestBD * 0.65)) chooseShrine = false;
        }
        if (o.round >= 560 && shrinesOwnedByMe == 0 && bestS >= 0) chooseShrine = true;
        if (chooseShrine) {
            g_goalType = 1; s_siteIdx = bestS; g_mainGoal = o.sites[bestS].pos;
            g_goalLockUntil = o.round + 45;
        } else if (enBaseTarget >= 0) {
            g_goalType = 2; s_siteIdx = -1; g_mainGoal = enBaseTarget;
            g_goalLockUntil = o.round + 65;
        } else {
            int bp = -1, bd = 1 << 28;
            for (auto& b : o.buildings) if (b.team != o.me && b.hp > 0) { int d = distance(blobCenter, b.pos); if (d < bd) { bd = d; bp = b.pos; } }
            if (bp < 0) for (auto& m : o.last_seen) { int d = distance(blobCenter, m.pos); if (d < bd) { bd = d; bp = m.pos; } }
            g_goalType = 2; s_siteIdx = -1;
            g_mainGoal = bp >= 0 ? bp : home;
            g_goalLockUntil = o.round + 50;
        }
    }

    // Backdoor assignments for up to 4 fast Riders to undefended non-owned shrines far from main goal
    vector<int> backdoorFor(o.units.size(), -1);
    if ((int)armyPos.size() >= 26) {
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            if (o.sites[s].owner == o.me) continue;
            int sp = o.sites[s].pos;
            if (distance(sp, g_mainGoal) < 15 || enemyNearPos(sp, 7)) continue;
            int already = 0;
            for (auto& u : o.units) if (u.team == o.me && u.hp > 0 && u.kind != Scout && distance(u.pos, sp) <= 5) already++;
            if (already >= 2) continue;
            int bestU = -1, bestD = 1 << 28, secondU = -1, secondD = 1 << 28;
            for (int i = 0; i < (int)o.units.size(); ++i) {
                auto& u = o.units[i];
                if (u.team != o.me || u.hp <= 0 || u.kind != Rider) continue;
                int d = distance(u.pos, sp);
                if (d > 30) continue;
                if (d < bestD) { secondU = bestU; secondD = bestD; bestU = i; bestD = d; }
                else if (d < secondD) { secondU = i; secondD = d; }
            }
            if (bestU >= 0) backdoorFor[bestU] = s;
            if (secondU >= 0 && already + 2 <= 2) backdoorFor[secondU] = s;
        }
    }

    // Tower/castle/cannon/base target preference
    for (auto& bd : o.buildings) {
        if (bd.team != o.me || bd.left != 0 || bd.hp <= 0) continue;
        if (bd.kind == Tower || bd.kind == Castle || bd.kind == Cannon || bd.kind == Base) {
            if (bd.kind == Base && o.age < 2) continue;
            int br = (bd.kind == Tower ? 5 : (bd.kind == Cannon ? 7 : (bd.kind == Castle ? 5 : 5))) + ((o.mask & (1 << Powder)) && bd.kind != Base ? 1 : 0);
            const Unit* bestT = nullptr;
            int bestSc = 0;
            for (auto& v : o.units) {
                if (v.team == o.me || v.hp <= 0) continue;
                int d = distance(bd.pos, v.pos);
                if (d > br) continue;
                int sc = 100 - v.hp;
                if (v.kind == Trebuchet || v.kind == Ballista || v.kind == Sapper) sc += 90;
                if (v.kind == Knight || v.kind == Gunner) sc += 40;
                if (sc > bestSc) { bestSc = sc; bestT = &v; }
            }
            if (bestT && G.c->orders.size() < 480) G.c->attack(bd.id, bestT->id);
        }
    }

    for (size_t i = 0; i < o.units.size(); ++i) {
        const Unit& u = o.units[i];
        if (u.team != o.me || u.hp <= 0) continue;
        if (G.c->orders.size() > 492) break;
        int rng = unitRange(u, o.mask);

        // Medic micro
        if (u.kind == Medic) {
            bool injured = false;
            for (auto& v : o.units) if (v.team == o.me && v.hp > 0 && v.kind != Ballista && v.kind != Trebuchet && v.hp < health[v.kind] && distance(v.pos, u.pos) <= 2) injured = true;
            if (injured) continue;
            int bestP = -1, bestMiss = 12;
            for (auto& v : o.units) {
                if (v.team == o.me && v.hp > 0 && v.kind != Ballista && v.kind != Trebuchet) {
                    int miss = health[v.kind] - v.hp;
                    int d = distance(u.pos, v.pos);
                    if (miss > bestMiss && d <= 18) { bestMiss = miss; bestP = v.pos; }
                }
            }
            if (bestP >= 0) approachRing(u, bestP, 1, 2, false, false);
            else if (distance(u.pos, blobCenter) > 4) approachRing(u, blobCenter, 2, 4, false, false);
            continue;
        }

        // Scout micro
        if (u.kind == Scout) {
            const Unit* danger = pickUnitTargetNear(u, 5, u.pos, false);
            if (danger && distance(u.pos, home) > 12) {
                // flee away from danger toward home side
                int bestN = -1, bestSc = -1 << 28;
                for (int n1 : neighbors(u.pos)) {
                    if (!G.o->walk(n1) || G.unitOcc[n1] || G.enemyOcc[n1]) continue;
                    int sc = distance(n1, danger->pos) * 20 - distance(n1, home);
                    if (sc > bestSc) { bestSc = sc; bestN = n1; }
                }
                if (bestN >= 0) emitMove(u, bestN, -1, false);
                else approachRing(u, home, 0, 8, false, true);
                continue;
            }
            // early scout captures a non-owned shrine or scouts enemy base
            int targetP = -1;
            if (o.round < 70) {
                int bd = 1 << 28;
                for (auto& s : o.sites) if (s.owner != o.me) { int d = distance(u.pos, s.pos); if (d < bd) { bd = d; targetP = s.pos; } }
            }
            if (targetP < 0) {
                int phase = (o.round / 45 + (int)(u.id % 5)) % 4;
                if (phase == 0 && o.sites.size() > 0) {
                    int si = (phase + (int)u.id) % (int)o.sites.size();
                    targetP = o.sites[si].pos;
                    approachRing(u, targetP, 0, 2, false, true);
                    continue;
                } else if (G.enBaseN > 0) {
                    int bi = (u.id + o.round / 60) % G.enBaseN;
                    targetP = G.enBasePos[bi];
                    approachRing(u, targetP, 9, 12, false, true);
                    continue;
                } else targetP = o.sites[0].pos;
            }
            if (distance(u.pos, targetP) > 2 || o.sites.size() == 0) approachRing(u, targetP, 0, 2, false, true);
            else {
                // captured area; move to next waypoint
                int si = (int)(u.id + o.round / 30) % (int)o.sites.size();
                approachRing(u, o.sites[si].pos, 0, 2, false, true);
            }
            continue;
        }

        // Backdoor shrine detachment (Riders)
        if (backdoorFor[i] >= 0) {
            int sp = o.sites[backdoorFor[i]].pos;
            if (distance(u.pos, sp) <= 2) {
                if (enemyNearPos(u.pos, rng + 2)) {
                    const Unit* en = pickUnitTargetNear(u, rng + 2, u.pos, false);
                    if (en) attackUnitSmart(u, *en);
                }
                continue;
            }
            const Unit* en = pickUnitTargetNear(u, 6, sp, true);
            if (en && canHitFromHere(u, en->pos)) { attackUnitSmart(u, *en); continue; }
            approachRing(u, sp, 0, 2, false, true);
            continue;
        }

        // Siege units: Trebuchet & Ballista handled with building priority + cohesion
        if (u.kind == Trebuchet || u.kind == Ballista) {
            int dminR = (u.kind == Trebuchet ? 4 : 1);
            int dmaxR = (u.kind == Trebuchet ? 9 : rng);
            int needSt = (u.kind == Trebuchet ? 2 : 1);
            const Building* tb = pickSiegeBldInRange(u, dminR, dmaxR);
            if (tb) {
                if (u.stationary >= needSt) G.c->attack(u.id, tb->id);
                continue; // stand still to keep setup (and cooldown)
            }
            // local defense unit in range
            const Unit* en = pickUnitTargetNear(u, dmaxR, g_mainGoal, true);
            if (en && canHitFromHere(u, en->pos)) { attackUnitSmart(u, *en); continue; }
            // retreat if melee enemy adjacent
            const Unit* adjE = pickUnitTargetNear(u, 2, u.pos, false);
            if (adjE && distance(adjE->pos, u.pos) <= 1) {
                approachRing(u, blobCenter, 1, 4, false, false);
                continue;
            }
            // Find nearby target building to approach
            const Building* appB = pickBldForUnit(u, g_mainGoal, 30, 34);
            int tp = appB ? appB->pos : g_mainGoal;
            // Cohesion leash: don't advance alone far ahead of army blob
            if (appB == nullptr || distance(appB->pos, g_mainGoal) > 12) {
                int dU = distance(u.pos, g_mainGoal), dB = distance(blobCenter, g_mainGoal);
                if (g_goalType != 3 && dU > 8 && dU + 4 < dB && distance(u.pos, blobCenter) > 7) continue;
            }
            if (appB) {
                if (u.kind == Trebuchet) approachRing(u, appB->pos, 5, 8, true, false);
                else approachRing(u, appB->pos, 4, 5, true, false);
            } else {
                if (u.kind == Trebuchet) approachRing(u, tp, g_goalType == 1 ? 1 : 5, g_goalType == 1 ? 4 : 8, false, false);
                else approachRing(u, tp, g_goalType == 1 ? 1 : 4, g_goalType == 1 ? 3 : 6, false, false);
            }
            continue;
        }

        // Sapper: prioritize buildings near objective/unit
        if (u.kind == Sapper) {
            const Building* sb = pickBldForUnit(u, g_mainGoal, 24, 22);
            if (sb) {
                int dU = distance(u.pos, g_mainGoal), dB = distance(blobCenter, g_mainGoal);
                bool ahead = (g_goalType != 3 && dU > 8 && dU + 5 < dB && distance(u.pos, blobCenter) > 7);
                if (!ahead || distance(u.pos, sb->pos) <= 2) { if (attackBldSmart(u, *sb)) continue; }
            }
        }

        // Combat units (Spear, Shield, Archer, Knight, Rider, Gunner, plus Sapper fallback)
        int aggroR = (u.kind == Knight) ? 11 : (u.kind == Rider ? 10 : (rng > 1 ? rng + 3 : 6));
        const Unit* localEn = pickUnitTargetNear(u, aggroR, g_mainGoal, g_goalType == 1);

        if (localEn) {
            if (canHitFromHere(u, localEn->pos)) {
                attackUnitSmart(u, *localEn);
                continue;
            }
            // Target not hittable right now. Check leash so units don't chase far from army/goal.
            int dU = distance(u.pos, g_mainGoal), dB = distance(blobCenter, g_mainGoal);
            bool farAhead = (g_goalType != 3 && dU > 8 && dU + 5 < dB && distance(u.pos, blobCenter) > 7);
            int enToGoal = distance(localEn->pos, g_mainGoal);
            bool chasingAway = (g_goalType == 1 && enToGoal > 14 && distance(u.pos, g_mainGoal) > 10);
            if (!farAhead && !chasingAway) {
                if (attackUnitSmart(u, *localEn)) continue;
            }
        }

        // No engaging target: objective behavior
        if (g_goalType == 1) {
            int goalC = g_mainGoal;
            if (s_siteIdx >= 0 && s_siteIdx < (int)o.sites.size() && o.sites[s_siteIdx].second >= 0) {
                if ((u.id & 1) != 0) goalC = o.sites[s_siteIdx].second;
            }
            int dU = distance(u.pos, goalC);
            int dB = distance(blobCenter, goalC);
            if (dU <= 2) {
                // within capture radius: shoot buildings in range if any (siege handled above) else auto-attack
                const Building* bb = (rng > 1) ? pickBldForUnit(u, -1, 0, rng) : nullptr;
                if (bb && hasLOS(u.pos, bb->pos)) attackBldSmart(u, *bb);
                continue;
            }
            // cohesion leash on march to shrine
            if (g_goalLockUntil - o.round > 0 && !(baseUnderAttack || threatIdx.size() >= 6)) {
                if (dU > 8 && dU + 5 < dB && distance(u.pos, blobCenter) > 7) continue;
            }
            approachRing(u, goalC, 0, 2, false, true);
        } else if (g_goalType == 2 || g_goalType == 3) {
            const Building* targetB = pickBldForUnit(u, g_goalType == 2 ? g_mainGoal : -1, 22, g_goalType == 2 ? 30 : 22);
            int dU = distance(u.pos, g_mainGoal), dB = distance(blobCenter, g_mainGoal);
            bool ahead = (g_goalType != 3 && dU > 9 && dU + 5 < dB && distance(u.pos, blobCenter) > 7);
            if (targetB && (!ahead || distance(u.pos, targetB->pos) <= rng + 1)) {
                if (attackBldSmart(u, *targetB)) continue;
            }
            // If standing adjacent to enemy base footprint without building id, auto-attack handles it
            bool adjBase = false;
            for (int i = 0; i < G.enBaseN; ++i) if (G.enBaseAlive[i] && distance(u.pos, G.enBasePos[i]) <= 2) adjBase = true;
            if (adjBase && u.kind != Rider) continue;
            if (ahead) continue;
            int rmin = 2, rmax = 3;
            if (g_goalType == 3) { rmin = 1; rmax = 4; }
            else if (u.kind == Archer || u.kind == Gunner) { rmin = 2; rmax = max(3, rng); }
            else if (u.kind == Rider) { rmin = 3; rmax = max(4, rng); }
            approachRing(u, g_mainGoal, rmin, rmax, false, true);
        } else {
            if (distance(u.pos, home) > 6) approachRing(u, home, 3, 6, false, true);
        }
    }
}

int unitCostPower(int k) {
    if (k < 0 || k > Trebuchet) return 20;
    return prices[k];
}

int enemyPowerNearPos(int p, int rad) {
    if (p < 0) return 0;
    int s = 0;
    for (auto& v : G.o->units) if (v.team != G.o->me && v.hp > 0 && distance(v.pos, p) <= rad) s += unitCostPower(v.kind);
    return s;
}

int computeRallyToward(int home, int objPos) {
    int D = distance(home, objPos);
    int steps = min(9, max(3, D / 4));
    int cur = home;
    for (int i = 0; i < steps; ++i) {
        int bestN = cur, bestD = distance(cur, objPos);
        for (int nb : neighbors(cur)) {
            if (!G.pass[nb]) continue;
            int d = distance(nb, objPos);
            if (d < bestD) { bestD = d; bestN = nb; }
        }
        if (bestN == cur) break;
        cur = bestN;
    }
    return cur;
}

void microPhaseOld() {
    const Obs& o = *G.o;
    static int s_mode = 0; // 0 rally, 1 push, 2 defend
    static int s_objPos = -1, s_objKind = 0, s_objSite = -1;
    static int s_rallyPos = -1, s_startArmy = 0, s_modeSince = 0, s_avoidSite = -1, s_avoidUntil = 0;
    if (o.round == 1) {
        s_mode = 0; s_objPos = -1; s_objKind = 0; s_objSite = -1;
        s_rallyPos = -1; s_startArmy = 0; s_modeSince = 0; s_avoidSite = -1; s_avoidUntil = 0;
    }

    int home = G.myBaseN > 0 ? G.myBasePos[0] : 1250;
    vector<int> homeList;
    for (int i = 0; i < G.myBaseN; ++i) homeList.push_back(G.myBasePos[i]);
    if (!homeList.empty()) { int h = averagePositions(homeList); if (h >= 0) home = h; }

    bool baseHurt = false;
    for (int k = 0; k < G.myBaseN; ++k) if (baseWasHurt(G.myBasePos[k])) baseHurt = true;

    int enNearBase = 0;
    vector<int> threatPosList;
    for (auto& v : o.units) {
        if (v.team == o.me || v.hp <= 0) continue;
        bool closeB = false;
        for (int k = 0; k < G.myBaseN; ++k) {
            int d = distance(v.pos, G.myBasePos[k]);
            if (d <= 11) enNearBase++;
            if (d <= 14) closeB = true;
        }
        if (closeB) { threatPosList.push_back(v.pos); continue; }
        bool nearBld = false;
        for (auto& bd : o.buildings) {
            if (bd.team == o.me && bd.kind != Wall && bd.hp > 0 && distance(bd.pos, v.pos) <= 8) { nearBld = true; break; }
        }
        if (nearBld) threatPosList.push_back(v.pos);
    }
    bool needDefend = (enNearBase >= 2 || (baseHurt && !threatPosList.empty()) || threatPosList.size() >= 5);

    vector<int> myCombatIdx;
    for (int i = 0; i < (int)o.units.size(); ++i) {
        auto& u = o.units[i];
        if (u.team == o.me && u.hp > 0 && u.kind != Scout && u.kind != Medic) myCombatIdx.push_back(i);
    }
    int totCombat = (int)myCombatIdx.size();
    vector<int> friendNear6(o.units.size(), 0);
    for (int ii : myCombatIdx) {
        int c = 0;
        for (int jj : myCombatIdx) {
            if (ii == jj) continue;
            if (distance(o.units[ii].pos, o.units[jj].pos) <= 6) c++;
        }
        friendNear6[ii] = c;
    }

    int shrinesOwnedByMe = 0;
    for (auto& s : o.sites) if (s.owner == o.me) shrinesOwnedByMe++;

    auto pickStrategicObj = [&](int avoidSite) {
        int bestS = -1, bestScore = 1 << 28;
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            if (o.sites[s].owner == o.me || s == avoidSite) continue;
            int sp = o.sites[s].pos;
            int ep = enemyPowerNearPos(sp, 9);
            int dH = distance(home, sp);
            int sc = dH * 100 + ep * 4;
            if (sc < bestScore) { bestScore = sc; bestS = s; }
        }
        if (avoidSite >= 0 && bestS < 0) {
            // fallback allow avoided site if only one left
            for (int s = 0; s < (int)o.sites.size(); ++s) if (o.sites[s].owner != o.me) { bestS = s; break; }
        }
        int enBaseTarget = -1, bestBD = 1 << 28;
        for (int i = 0; i < G.enBaseN; ++i) {
            if (!G.enBaseAlive[i]) continue;
            int d = distance(home, G.enBasePos[i]);
            if (d < bestBD) { bestBD = d; enBaseTarget = G.enBasePos[i]; }
        }
        int targetBldPos = -1, bestBD2 = 1 << 28;
        for (auto& b : o.buildings) {
            if (b.team == o.me || b.hp <= 0 || b.kind == Wall) continue;
            int d = distance(home, b.pos);
            if (d < bestBD2) { bestBD2 = d; targetBldPos = b.pos; }
        }
        int baseGoal = enBaseTarget >= 0 ? enBaseTarget : targetBldPos;

        bool wantShrine = (bestS >= 0);
        if (shrinesOwnedByMe >= 2 && baseGoal >= 0) wantShrine = false;
        if (shrinesOwnedByMe == 1 && baseGoal >= 0 && bestS >= 0 && o.round > 120 && (int)myCombatIdx.size() >= 28) {
            // with 1 shrine and sizeable army sometimes push base directly
            int ep = enemyPowerNearPos(o.sites[bestS].pos, 9);
            if (ep > 250) wantShrine = false;
        }
        if (wantShrine) {
            s_objKind = 1; s_objSite = bestS; s_objPos = o.sites[bestS].pos;
        } else if (baseGoal >= 0) {
            s_objKind = 2; s_objSite = -1; s_objPos = baseGoal;
        } else if (bestS >= 0) {
            s_objKind = 1; s_objSite = bestS; s_objPos = o.sites[bestS].pos;
        } else {
            s_objKind = 2; s_objSite = -1; s_objPos = home;
        }
    };

    auto enterRally = [&](int avoidSite, int newObj) {
        s_mode = 0; s_modeSince = o.round;
        pickStrategicObj(avoidSite);
        s_rallyPos = computeRallyToward(home, s_objPos);
        (void)newObj;
    };

    // Mode transitions
    if (needDefend) {
        if (s_mode != 2) { s_mode = 2; s_modeSince = o.round; s_rallyPos = home; }
        s_objKind = 2; s_objSite = -1;
        int dp = threatPosList.empty() ? home : averagePositions(threatPosList);
        s_objPos = dp >= 0 ? dp : home;
        s_rallyPos = home;
    } else if (s_mode == 2) {
        enterRally(-1, 1);
    } else if (s_mode == 0) {
        // Check if current rally objective became owned/invalid
        bool invalid = (s_objPos < 0);
        if (s_objKind == 1 && s_objSite >= 0 && s_objSite < (int)o.sites.size() && o.sites[s_objSite].owner == o.me) invalid = true;
        if (invalid) {
            pickStrategicObj(-1);
            s_rallyPos = computeRallyToward(home, s_objPos);
        }
        int rallyNear = 0, rallyPow = 0, objNear = 0, objPow = 0;
        for (int ii : myCombatIdx) {
            int up = unitCostPower(o.units[ii].kind);
            if (distance(o.units[ii].pos, s_rallyPos) <= 8) { rallyNear++; rallyPow += up; }
            if (distance(o.units[ii].pos, s_objPos) <= 12) { objNear++; objPow += up; }
        }
        int enObjPow = enemyPowerNearPos(s_objPos, s_objKind == 1 ? 10 : 13);
        if (s_objKind == 2) enObjPow += 150; // defensive structures estimate

        bool push = false;
        if (enObjPow <= 120 && rallyNear >= 4) push = true; // nearly undefended shrine/objective
        if (rallyNear >= 9 && rallyNear * 2 >= totCombat && rallyPow * 4 >= enObjPow * 3) push = true;
        if (totCombat >= 35 && rallyNear >= totCombat / 2) push = true;
        if (objNear >= 8 && objPow >= enObjPow) push = true; // already fighting at objective with strength
        if (push) {
            s_mode = 1; s_modeSince = o.round; s_startArmy = totCombat;
        }
    } else if (s_mode == 1) {
        bool achieved = false;
        if (s_objKind == 1) {
            if (s_objSite < 0 || s_objSite >= (int)o.sites.size()) achieved = true;
            else if (o.sites[s_objSite].owner == o.me && !enemyNearPos(s_objPos, 3)) achieved = true;
        } else {
            bool baseAlive = false;
            for (int i = 0; i < G.enBaseN; ++i) if (G.enBaseAlive[i] && distance(G.enBasePos[i], s_objPos) <= 4) baseAlive = true;
            bool bldNear = false;
            for (auto& b : o.buildings) if (b.team != o.me && b.hp > 0 && distance(b.pos, s_objPos) <= 6) bldNear = true;
            if (!baseAlive && !bldNear) achieved = true;
        }
        if (achieved) {
            if (totCombat >= 8) {
                pickStrategicObj(-1);
                s_startArmy = totCombat;
                s_modeSince = o.round;
                s_mode = 1;
            } else enterRally(-1, 1);
        } else {
            bool heavyLoss = (s_startArmy >= 8 && totCombat < max(4, s_startArmy * 52 / 100));
            bool stalled = (o.round - s_modeSince > 100);
            if (heavyLoss || stalled) {
                int av = (stalled && s_objKind == 1) ? s_objSite : -1;
                s_avoidSite = av; s_avoidUntil = o.round + 120;
                enterRally(stalled ? av : -1, 1);
            }
        }
    }

    // Opportunistic small detachments to grab undefended far shrines when main army is pushing elsewhere
    vector<int> detachTarget(o.units.size(), -1);
    if (totCombat >= 18 && s_mode == 1) {
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            if (o.sites[s].owner == o.me) continue;
            int sp = o.sites[s].pos;
            if (distance(sp, s_objPos) < 14) continue;
            if (enemyPowerNearPos(sp, 8) > 40) continue; // only lightly defended
            int nearOwn = 0;
            for (int ii : myCombatIdx) if (distance(o.units[ii].pos, sp) <= 5) nearOwn++;
            if (nearOwn >= 3) continue;
            // pick up to 2-3 nearest units to go capture
            int cntAssign = 0;
            for (int kPick = 0; kPick < 3; ++kPick) {
                int bestU = -1, bestD = 1 << 28;
                for (int ii : myCombatIdx) {
                    if (detachTarget[ii] >= 0) continue;
                    int d = distance(o.units[ii].pos, sp);
                    if (d < bestD) { bestD = d; bestU = ii; }
                }
                if (bestU >= 0 && bestD <= 28) { detachTarget[bestU] = s; cntAssign++; }
            }
        }
    }

    // Tower/castle/base aim
    for (auto& bd : o.buildings) {
        if (bd.team != o.me || bd.left != 0 || bd.hp <= 0) continue;
        if (bd.kind == Tower || bd.kind == Castle || bd.kind == Cannon || (bd.kind == Base && o.age >= 2)) {
            int br = (bd.kind == Tower ? 5 : (bd.kind == Cannon ? 7 : (bd.kind == Castle ? 5 : 5))) + ((o.mask & (1 << Powder)) && bd.kind != Base ? 1 : 0);
            const Unit* bestT = nullptr;
            int bestSc = 0;
            for (auto& v : o.units) {
                if (v.team == o.me || v.hp <= 0 || distance(bd.pos, v.pos) > br) continue;
                int sc = 100 - v.hp;
                if (v.kind == Trebuchet || v.kind == Ballista || v.kind == Sapper) sc += 90;
                if (v.kind == Knight || v.kind == Gunner) sc += 35;
                if (sc > bestSc) { bestSc = sc; bestT = &v; }
            }
            if (bestT && G.c->orders.size() < 470) G.c->attack(bd.id, bestT->id);
        }
    }

    int enObjPowForMarch = (s_objKind == 1 || s_mode == 0) ? enemyPowerNearPos(s_objPos, 10) : enemyPowerNearPos(s_objPos, 12);

    for (size_t i = 0; i < o.units.size(); ++i) {
        const Unit& u = o.units[i];
        if (u.team != o.me || u.hp <= 0) continue;
        if (G.c->orders.size() > 492) break;
        int rng = unitRange(u, o.mask);

        // Medic
        if (u.kind == Medic) {
            bool injured = false;
            for (auto& v : o.units) if (v.team == o.me && v.hp > 0 && v.kind != Ballista && v.kind != Trebuchet && v.hp < health[v.kind] && distance(v.pos, u.pos) <= 2) injured = true;
            if (injured) continue;
            int bestP = -1, bestMiss = 12;
            for (auto& v : o.units) {
                if (v.team == o.me && v.hp > 0 && v.kind != Ballista && v.kind != Trebuchet) {
                    int miss = health[v.kind] - v.hp;
                    if (miss > bestMiss && distance(u.pos, v.pos) <= 18) { bestMiss = miss; bestP = v.pos; }
                }
            }
            if (bestP >= 0) approachRing(u, bestP, 1, 2, false, false);
            else {
                int ref = (s_mode == 0 ? s_rallyPos : (s_objPos >= 0 ? s_objPos : home));
                if (distance(u.pos, ref) > 5) approachRing(u, ref, 2, 5, false, false);
            }
            continue;
        }

        // Scout
        if (u.kind == Scout) {
            const Unit* danger = pickUnitTargetNear(u, 4, u.pos, false);
            if (danger) {
                int bestN = -1, bestSc = -1 << 28;
                for (int n1 : neighbors(u.pos)) {
                    if (!G.o->walk(n1) || G.unitOcc[n1] || G.enemyOcc[n1]) continue;
                    int sc = distance(n1, danger->pos) * 20 - distance(n1, home);
                    if (sc > bestSc) { bestSc = sc; bestN = n1; }
                }
                if (bestN >= 0) { emitMove(u, bestN, -1, false); continue; }
            }
            int targetP = -1;
            if (o.round < 60) {
                int bd = 1 << 28;
                for (auto& s : o.sites) if (s.owner != o.me && enemyPowerNearPos(s.pos, 7) < 60) {
                    int d = distance(u.pos, s.pos); if (d < bd) { bd = d; targetP = s.pos; }
                }
            }
            if (targetP >= 0) {
                if (distance(u.pos, targetP) > 2) approachRing(u, targetP, 0, 2, false, true);
                else {
                    int si = (int)(u.id + o.round / 30) % (int)o.sites.size();
                    approachRing(u, o.sites[si].pos, 0, 2, false, true);
                }
            } else if (G.enBaseN > 0) {
                int bi = (u.id + o.round / 60) % G.enBaseN;
                approachRing(u, G.enBasePos[bi], 9, 12, false, true);
            } else if (o.sites.size() > 0) {
                int si = (int)(u.id + o.round / 40) % (int)o.sites.size();
                approachRing(u, o.sites[si].pos, 0, 2, false, true);
            }
            continue;
        }

        // Detachment for undefended shrine
        if (detachTarget[i] >= 0) {
            int sp = o.sites[detachTarget[i]].pos;
            if (distance(u.pos, sp) <= 2) {
                const Unit* en = pickUnitTargetNear(u, rng > 1 ? rng : 3, u.pos, false);
                if (en && canHitFromHere(u, en->pos)) attackUnitSmart(u, *en);
                continue;
            }
            approachRing(u, sp, 0, 2, false, true);
            continue;
        }

        // RALLY MODE: hold formation near rally point, auto-attack incoming enemies
        if (s_mode == 0) {
            // siege units shoot buildings in range if convenient
            if (u.kind == Trebuchet || u.kind == Ballista) {
                const Building* bb = pickSiegeBldInRange(u, u.kind == Trebuchet ? 4 : 1, u.kind == Trebuchet ? 9 : rng);
                if (bb && u.stationary >= (u.kind == Trebuchet ? 2 : 1)) { G.c->attack(u.id, bb->id); continue; }
            }
            if (distance(u.pos, s_rallyPos) <= 5) continue; // hold & auto-attack
            approachRing(u, s_rallyPos, 0, 5, false, true);
            continue;
        }

        // PUSH or DEFEND modes
        // 1. Siege units (Trebuchet, Ballista)
        if (u.kind == Trebuchet || u.kind == Ballista) {
            int dminR = (u.kind == Trebuchet ? 4 : 1);
            int dmaxR = (u.kind == Trebuchet ? 9 : rng);
            int needSt = (u.kind == Trebuchet ? 2 : 1);
            const Building* tb = pickSiegeBldInRange(u, dminR, dmaxR);
            if (tb) {
                if (u.stationary >= needSt) G.c->attack(u.id, tb->id);
                continue;
            }
            const Unit* en = pickUnitTargetNear(u, dmaxR, s_objPos, true);
            if (en) {
                int d = distance(u.pos, en->pos);
                if (u.kind == Trebuchet ? (d >= 4 && d <= 9) : (d <= rng)) {
                    if (u.stationary >= needSt) G.c->attack(u.id, en->id);
                    continue;
                }
            }
            const Unit* adjE = pickUnitTargetNear(u, 1, u.pos, false);
            if (adjE && u.kind == Ballista) {
                // Ballista retreat 1 step toward friendly center if melee adjacent
                approachRing(u, home, 2, 8, false, false);
                continue;
            }
            const Building* appB = s_mode == 2 ? pickBldForUnit(u, home, 16, 20) : pickBldForUnit(u, s_objPos, 30, 32);
            if (appB) {
                bool mv = (u.kind == Trebuchet) ? approachRing(u, appB->pos, 5, 8, true, false) : approachRing(u, appB->pos, 4, 5, true, false);
                (void)mv;
            } else {
                approachRing(u, s_mode == 2 ? home : s_objPos, u.kind == Trebuchet ? 5 : 3, u.kind == Trebuchet ? 8 : 5, false, false);
            }
            continue;
        }

        // 2. Local combat target
        int aggroR = (u.kind == Knight) ? 9 : (u.kind == Rider ? 8 : (rng > 1 ? rng + 2 : (u.kind == Sapper ? 4 : 6)));
        const Unit* localEn = pickUnitTargetNear(u, aggroR, s_objPos, true);
        if (localEn) {
            int d = distance(u.pos, localEn->pos);
            if (canHitFromHere(u, localEn->pos)) { attackUnitSmart(u, *localEn); continue; }
            // Chase rules: keep melee from over-chasing past objectives; ranged only step slightly
            int chaseMax = (u.kind == Archer || u.kind == Gunner) ? (rng + 1) : (u.kind == Knight || u.kind == Rider ? 8 : 6);
            if (s_mode == 2) chaseMax += 2;
            bool nearObj = (distance(localEn->pos, s_objPos) <= 8 && distance(u.pos, s_objPos) <= 16);
            if (d <= chaseMax || nearObj) {
                if (attackUnitSmart(u, *localEn)) continue;
            }
        }

        // 3. Sapper & generic shooting of buildings in range when no unit shot happened
        if (u.kind == Sapper || rng > 1) {
            const Building* bb = pickSiegeBldInRange(u, 1, u.kind == Sapper ? 0 : rng);
            if (u.kind == Sapper) {
                const Building* sb = pickBldForUnit(u, s_objPos, 20, 16);
                if (sb && attackBldSmart(u, *sb)) continue;
            } else if (bb) {
                // shoot visible enemy building in weapon range
                G.c->attack(u.id, bb->id);
                continue;
            }
        }

        // 4. Objective march / siege
        if (s_objKind == 1) {
            int goalC = s_objPos;
            if (s_objSite >= 0 && s_objSite < (int)o.sites.size() && o.sites[s_objSite].second >= 0 && (u.id & 1)) {
                goalC = o.sites[s_objSite].second;
            }
            int dU = distance(u.pos, goalC);
            if (dU <= 2) {
                // standing in capture zone: if enemy unit in range auto-attack handles via no order; also shoot buildings
                const Building* bb = (rng > 1) ? pickSiegeBldInRange(u, 1, rng) : nullptr;
                if (bb) G.c->attack(u.id, bb->id);
                continue;
            }
            // Regroup isolated stragglers instead of feeding into defended shrine
            if (s_mode == 1 && friendNear6[i] <= 1 && dU > 9 && enObjPowForMarch > 160 && distance(u.pos, s_rallyPos) > 7) {
                if (approachRing(u, s_rallyPos, 0, 6, false, true)) continue;
            }
            approachRing(u, goalC, 0, 2, false, true);
        } else {
            const Building* targetB = nullptr;
            if (s_mode == 2) targetB = pickBldForUnit(u, home, 18, 20);
            else targetB = pickBldForUnit(u, s_objPos, 22, 30);
            if (targetB) {
                if (attackBldSmart(u, *targetB)) continue;
            }
            // isolated stragglers regroup toward main rally before long siege push
            int dObj = distance(u.pos, s_objPos);
            if (s_mode == 1 && friendNear6[i] <= 1 && dObj > 12 && enObjPowForMarch > 250 && distance(u.pos, s_rallyPos) > 7) {
                if (approachRing(u, s_rallyPos, 0, 6, false, true)) continue;
            }
            bool adjBase = false;
            for (int k = 0; k < G.enBaseN; ++k) if (G.enBaseAlive[k] && distance(u.pos, G.enBasePos[k]) <= 2) adjBase = true;
            if (adjBase && u.kind != Rider) continue; // auto-attack base footprint
            int rmin = (s_mode == 2) ? 1 : 2, rmax = (s_mode == 2) ? 4 : 3;
            if (u.kind == Archer || u.kind == Gunner) { rmin = max(2, rng - 1); rmax = max(rmin, rng); }
            approachRing(u, s_objPos, rmin, rmax, false, true);
        }
    }
}

const Building* pickSiegeTarget2(const Unit& u, int dmin, int dmax, int objPos) {
    const Building* best = nullptr;
    int bestSc = -1 << 28;
    for (auto& b : G.o->buildings) {
        if (b.team == G.o->me || b.hp <= 0) continue;
        int d = distance(u.pos, b.pos);
        if (d < dmin || d > dmax) continue;
        int sc = -d * 8 - b.hp / 25;
        if (hasLOS(u.pos, b.pos)) sc += 35;
        if (b.kind == Base) sc += 220;
        else if (b.kind == Castle) sc += 180;
        else if (b.kind == Tower || b.kind == Cannon) sc += 170;
        else if (b.kind == Barracks) sc += 140;
        else if (b.kind == Academy) sc += 120;
        else if (b.kind == Collector) sc += 100;
        else if (b.kind == Beacon) sc += 40;
        else if (b.kind == Wall) sc -= 320;
        (void)objPos;
        if (sc > bestSc) { bestSc = sc; best = &b; }
    }
    return best;
}

bool retreatFromUnit(const Unit& u, int fromPos, int towardPos) {
    int bestN = -1, bestSc = -1 << 28;
    for (int n : neighbors(u.pos)) {
        if (!G.o->walk(n) || G.unitOcc[n] || G.enemyOcc[n] || G.goalClaim[n]) continue;
        if (G.blockUntil[n] > G.o->round) continue;
        int sc = distance(n, fromPos) * 30;
        if (towardPos >= 0) sc -= distance(n, towardPos) * 3;
        sc += ((n * 17 + u.id) % 7);
        if (sc > bestSc) { bestSc = sc; bestN = n; }
    }
    if (bestN >= 0) {
        G.goalClaim[bestN] = true;
        return emitMove(u, bestN, -1, false);
    }
    return false;
}

void microPhaseV1() {
    const Obs& o = *G.o;
    static int s_mode = 0;
    static int s_objKind = 1, s_objSite = -1, s_objPos = -1;
    static int s_rallyPos = -1, s_modeSince = 0, s_startFront = 0;
    static int s_avoidSite = -1, s_avoidUntil = 0, s_avoidBaseUntil = 0, s_avoidBasePos = -1;
    static int s_defClearSince = -1;
    if (o.round == 1) {
        s_mode = 0; s_objKind = 1; s_objSite = -1; s_objPos = -1;
        s_rallyPos = -1; s_modeSince = 0; s_startFront = 0;
        s_avoidSite = -1; s_avoidUntil = 0; s_avoidBaseUntil = 0; s_avoidBasePos = -1;
        s_defClearSince = -1;
    }

    vector<int> homeList;
    for (int i = 0; i < G.myBaseN; ++i) homeList.push_back(G.myBasePos[i]);
    int home = !homeList.empty() ? averagePositions(homeList) : (o.me < (int)o.bases.size() ? o.bases[o.me] : 1250);
    if (home < 0) home = 1250;

    bool baseHurt = false;
    for (int k = 0; k < G.myBaseN; ++k) if (baseWasHurt(G.myBasePos[k])) baseHurt = true;

    vector<int> threatPosList;
    int enNearBase = 0;
    for (auto& v : o.units) {
        if (v.team == o.me || v.hp <= 0) continue;
        bool closeB = false;
        for (int k = 0; k < G.myBaseN; ++k) {
            int d = distance(v.pos, G.myBasePos[k]);
            if (d <= 12) enNearBase++;
            if (d <= 13) closeB = true;
        }
        if (closeB) { threatPosList.push_back(v.pos); continue; }
        bool nearBld = false;
        for (auto& bd : o.buildings) {
            if (bd.team != o.me || bd.kind == Wall || bd.kind == Beacon || bd.hp <= 0) continue;
            if (distance(bd.pos, v.pos) <= 6) { nearBld = true; break; }
        }
        if (nearBld) threatPosList.push_back(v.pos);
    }
    int threatPow = 0;
    for (auto& v : o.units) {
        if (v.team == o.me || v.hp <= 0) continue;
        bool inT = false;
        for (int tp : threatPosList) if (tp == v.pos) { inT = true; break; }
        if (inT) threatPow += prices[v.kind];
    }
    bool needDefend = (enNearBase >= 2 || (baseHurt && !threatPosList.empty()) || (threatPosList.size() >= 6 && threatPow >= 180));

    vector<int> myCombatIdx, frontIdx;
    for (int i = 0; i < (int)o.units.size(); ++i) {
        auto& u = o.units[i];
        if (u.team != o.me || u.hp <= 0 || u.kind == Scout || u.kind == Medic) continue;
        myCombatIdx.push_back(i);
        if (u.kind != Ballista && u.kind != Trebuchet) frontIdx.push_back(i);
    }
    int totCombat = (int)myCombatIdx.size();
    int frontN = (int)frontIdx.size();

    vector<int> frontPos;
    for (int ii : frontIdx) frontPos.push_back(o.units[ii].pos);
    if (frontPos.empty()) for (int ii : myCombatIdx) frontPos.push_back(o.units[ii].pos);
    int armyCenter = frontPos.empty() ? home : averagePositions(frontPos);
    if (armyCenter < 0) armyCenter = home;

    vector<int> friendNear6(o.units.size(), 0);
    for (int ii : frontIdx) {
        int c = 0;
        for (int jj : frontIdx) {
            if (ii != jj && distance(o.units[ii].pos, o.units[jj].pos) <= 6) c++;
        }
        friendNear6[ii] = c;
    }

    int mySites = 0, siteCnt[8] = {0,0,0,0,0,0,0,0};
    for (auto& s : o.sites) {
        if (s.owner >= 0 && s.owner < 8) siteCnt[s.owner]++;
        if (s.owner == o.me) mySites++;
    }
    int maxOtherSites = 0, leaderTeam = -1;
    for (int t = 0; t < 8; ++t) {
        if (t == o.me) continue;
        if (siteCnt[t] > maxOtherSites) { maxOtherSites = siteCnt[t]; leaderTeam = t; }
    }

    auto pickObjective = [&](int avoidS) {
        int bestS = -1, bestScore = 1 << 28;
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            if (o.sites[s].owner == o.me) continue;
            int sp = o.sites[s].pos;
            int ep = enemyPowerNearPos(sp, 9) + (o.sites[s].owner == -1 ? 40 : 120);
            int dA = distance(armyCenter, sp);
            int dH = distance(home, sp);
            int sc = dA * 12 + dH * 5 + ep * 2;
            if (o.sites[s].owner == -1) sc -= 250;
            if (o.sites[s].owner == leaderTeam && maxOtherSites >= 2) sc -= 3500;
            if (mySites == 0 || (o.round >= 430 && mySites < maxOtherSites)) sc -= 4000;
            if (s == s_avoidSite && o.round < s_avoidUntil) sc += 8000;
            if (s == avoidS) sc += 9000;
            if (sc < bestScore) { bestScore = sc; bestS = s; }
        }
        int enBaseTarget = -1, bestBD = 1 << 28;
        for (int i = 0; i < G.enBaseN; ++i) {
            if (!G.enBaseAlive[i]) continue;
            int d = distance(home, G.enBasePos[i]);
            if (G.enBasePos[i] == s_avoidBasePos && o.round < s_avoidBaseUntil) d += 40;
            if (d < bestBD) { bestBD = d; enBaseTarget = G.enBasePos[i]; }
        }
        int targetBldPos = -1, bestBD2 = 1 << 28;
        for (auto& b : o.buildings) {
            if (b.team == o.me || b.hp <= 0 || b.kind == Wall) continue;
            int d = distance(home, b.pos);
            if (d < bestBD2) { bestBD2 = d; targetBldPos = b.pos; }
        }
        int baseGoal = enBaseTarget >= 0 ? enBaseTarget : targetBldPos;

        bool wantShrine = (bestS >= 0);
        if (bestS >= 0) {
            int sp = o.sites[bestS].pos;
            int ep = enemyPowerNearPos(sp, 9);
            if (mySites == 0 || (o.round >= 430 && mySites < maxOtherSites) || (o.round >= 560 && mySites <= maxOtherSites && mySites < 2)) wantShrine = true;
            else if (maxOtherSites >= 2) wantShrine = true;
            else if (mySites >= 2) wantShrine = false;
            else {
                if (ep < 130 && frontN >= 10) wantShrine = true;
                else wantShrine = !(frontN >= 22 || myKindCnt[Trebuchet] >= 2);
            }
        }
        if (baseGoal < 0 && bestS >= 0) wantShrine = true;
        if (wantShrine && bestS >= 0) {
            s_objKind = 1; s_objSite = bestS; s_objPos = o.sites[bestS].pos;
        } else if (baseGoal >= 0) {
            s_objKind = 2; s_objSite = -1; s_objPos = baseGoal;
        } else {
            s_objKind = 3; s_objSite = -1; s_objPos = home;
        }
    };

    auto enterRally = [&](int avoidS) {
        s_mode = 0; s_modeSince = o.round; s_defClearSince = -1;
        pickObjective(avoidS);
        s_rallyPos = computeRallyToward(home, s_objPos);
    };

    if (needDefend) {
        if (s_mode != 2) { s_mode = 2; s_modeSince = o.round; }
        s_defClearSince = -1;
        s_objKind = 3; s_objSite = -1; s_rallyPos = home;
        if (!threatPosList.empty()) {
            int seedP = threatPosList[0], bestDH = distance(seedP, home);
            for (int tp : threatPosList) { int d = distance(tp, home); if (d < bestDH) { bestDH = d; seedP = tp; } }
            vector<int> cl;
            for (int tp : threatPosList) if (distance(tp, seedP) <= 8) cl.push_back(tp);
            int ap = averagePositions(cl);
            s_objPos = ap >= 0 ? ap : seedP;
        } else s_objPos = home;
    } else if (s_mode == 2) {
        bool clearNow = (enNearBase == 0 && !baseHurt && threatPosList.size() < 3);
        if (clearNow) {
            if (s_defClearSince < 0) s_defClearSince = o.round;
            if (o.round - s_defClearSince >= 2 || o.round - s_modeSince > 90) enterRally(-1);
            else {
                s_objKind = 3; s_rallyPos = home;
                if (!threatPosList.empty()) s_objPos = threatPosList[0];
            }
        } else {
            s_defClearSince = -1;
            s_objKind = 3; s_rallyPos = home;
            if (!threatPosList.empty()) {
                int seedP = threatPosList[0], bestDH = distance(seedP, home);
                for (int tp : threatPosList) { int d = distance(tp, home); if (d < bestDH) { bestDH = d; seedP = tp; } }
                s_objPos = seedP;
            } else s_objPos = home;
        }
    } else if (s_mode == 0) {
        bool invalid = (s_objPos < 0);
        if (s_objKind == 1 && (s_objSite < 0 || s_objSite >= (int)o.sites.size() || o.sites[s_objSite].owner == o.me)) invalid = true;
        if (invalid) pickObjective(-1);
        if (o.round % 25 == 0 || s_rallyPos < 0) s_rallyPos = computeRallyToward(home, s_objPos);

        int rallyNear = 0, rallyPow = 0, objNear = 0, objPow = 0;
        for (int ii : frontIdx) {
            int up = prices[o.units[ii].kind];
            if (distance(o.units[ii].pos, s_rallyPos) <= 8) { rallyNear++; rallyPow += up; }
            if (distance(o.units[ii].pos, s_objPos) <= 11) { objNear++; objPow += up; }
        }
        int enObjPow = enemyPowerNearPos(s_objPos, s_objKind == 1 ? 9 : 12) + (s_objKind == 1 ? 40 : 140);
        bool push = false;
        if (rallyNear >= 4 && enObjPow <= 150) push = true;
        if (rallyNear >= 9 && rallyNear * 2 >= frontN && rallyPow * 4 >= enObjPow * 3) push = true;
        if (frontN >= 28 && rallyNear >= 14) push = true;
        if (objNear >= 8 && objPow >= enObjPow) push = true;
        if (o.round - s_modeSince > 40 && rallyNear >= 7 && rallyPow >= enObjPow) push = true;
        if (push) {
            s_mode = 1; s_modeSince = o.round; s_startFront = frontN;
        }
    } else {
        bool achieved = false;
        if (s_objKind == 1) {
            if (s_objSite < 0 || s_objSite >= (int)o.sites.size()) achieved = true;
            else if (o.sites[s_objSite].owner == o.me && !enemyNearPos(s_objPos, 4)) achieved = true;
        } else if (s_objKind == 2) {
            bool baseAlive = false;
            for (int i = 0; i < G.enBaseN; ++i) if (G.enBaseAlive[i] && distance(G.enBasePos[i], s_objPos) <= 4) baseAlive = true;
            bool bldNear = false;
            for (auto& b : o.buildings) if (b.team != o.me && b.hp > 0 && b.kind != Wall && distance(b.pos, s_objPos) <= 6) bldNear = true;
            if (!baseAlive && !bldNear) achieved = true;
        } else achieved = true;

        if (achieved) {
            if (frontN >= 8) {
                pickObjective(-1);
                s_startFront = frontN;
                s_modeSince = o.round;
            } else enterRally(-1);
        } else {
            bool heavyLoss = (s_startFront >= 10 && frontN < max(5, s_startFront * 48 / 100));
            bool stalled = (o.round - s_modeSince > 115);
            if (heavyLoss) enterRally(-1);
            else if (stalled) {
                int av = (s_objKind == 1) ? s_objSite : -1;
                if (s_objKind == 1) { s_avoidSite = s_objSite; s_avoidUntil = o.round + 90; }
                else if (s_objKind == 2) { s_avoidBasePos = s_objPos; s_avoidBaseUntil = o.round + 60; }
                enterRally(av);
            }
        }
    }

    vector<int> specGoal(o.units.size(), -1);
    // Defend owned shrines from raiders when they are outside immediate home defense
    for (int s = 0; s < (int)o.sites.size(); ++s) {
        if (o.sites[s].owner != o.me) continue;
        int sp = o.sites[s].pos;
        int rp = enemyPowerNearPos(sp, 5);
        if (rp <= 0) continue;
        int myNear = 0;
        for (int ii : myCombatIdx) if (distance(o.units[ii].pos, sp) <= 5) myNear++;
        if (myNear * 45 >= rp) continue;
        int assignedPow = myNear * 35;
        for (int kPick = 0; kPick < 5 && assignedPow < rp + 60; ++kPick) {
            int bestU = -1, bestD = 1 << 28;
            for (int ii : frontIdx) {
                if (specGoal[ii] >= 0) continue;
                int d = distance(o.units[ii].pos, sp);
                if (d < bestD) { bestD = d; bestU = ii; }
            }
            if (bestU < 0 || bestD > 30) break;
            specGoal[bestU] = s;
            assignedPow += prices[o.units[bestU].kind];
        }
    }
    // Opportunistic small squads for lightly defended far shrines
    if (totCombat >= 16 && s_mode == 1) {
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            if (o.sites[s].owner == o.me) continue;
            int sp = o.sites[s].pos;
            if (distance(sp, s_objPos) < 12) continue;
            if (enemyPowerNearPos(sp, 8) >= 90) continue;
            int assignedPow = 0, cntA = 0;
            for (int kPick = 0; kPick < 3; ++kPick) {
                int bestU = -1, bestD = 1 << 28;
                for (int ii : frontIdx) {
                    if (specGoal[ii] >= 0) continue;
                    int d = distance(o.units[ii].pos, sp);
                    if (d < bestD) { bestD = d; bestU = ii; }
                }
                if (bestU < 0 || bestD > 26) break;
                specGoal[bestU] = s;
                assignedPow += prices[o.units[bestU].kind];
                cntA++;
            }
            (void)cntA; (void)assignedPow;
        }
    }

    // Building aim
    for (auto& bd : o.buildings) {
        if (bd.team != o.me || bd.left != 0 || bd.hp <= 0) continue;
        if (bd.kind == Tower || bd.kind == Castle || bd.kind == Cannon || (bd.kind == Base && o.age >= 2)) {
            int br = (bd.kind == Cannon ? 7 : 6) + ((o.mask & (1 << Powder)) && bd.kind != Cannon && bd.kind != Base ? 1 : 0);
            const Unit* bestT = nullptr;
            int bestSc = 0;
            for (auto& v : o.units) {
                if (v.team == o.me || v.hp <= 0 || distance(bd.pos, v.pos) > br) continue;
                int sc = 100 - v.hp;
                if (v.kind == Trebuchet || v.kind == Ballista || v.kind == Sapper) sc += 90;
                if (v.kind == Knight || v.kind == Gunner) sc += 35;
                if (sc > bestSc) { bestSc = sc; bestT = &v; }
            }
            if (bestT && G.c->orders.size() < 470) G.c->attack(bd.id, bestT->id);
        }
    }

    int enObjPowForMarch = enemyPowerNearPos(s_objPos, s_objKind == 1 ? 10 : 12);

    for (size_t i = 0; i < o.units.size(); ++i) {
        const Unit& u = o.units[i];
        if (u.team != o.me || u.hp <= 0) continue;
        if (G.c->orders.size() > 486) break;
        int rng = unitRange(u, o.mask);

        if (u.kind == Medic) {
            bool injured = false;
            for (auto& v : o.units) if (v.team == o.me && v.hp > 0 && v.kind != Ballista && v.kind != Trebuchet && v.hp < health[v.kind] && distance(v.pos, u.pos) <= 2) injured = true;
            if (injured) continue;
            int bestP = -1, bestMiss = 12;
            for (auto& v : o.units) {
                if (v.team == o.me && v.hp > 0 && v.kind != Ballista && v.kind != Trebuchet) {
                    int miss = health[v.kind] - v.hp;
                    if (miss > bestMiss && distance(u.pos, v.pos) <= 20) { bestMiss = miss; bestP = v.pos; }
                }
            }
            if (bestP >= 0) approachRing(u, bestP, 1, 2, false, false);
            else {
                int ref = (s_mode == 0 && s_rallyPos >= 0) ? s_rallyPos : armyCenter;
                if (distance(u.pos, ref) > 4) approachRing(u, ref, 2, 4, false, false);
            }
            continue;
        }

        if (u.kind == Scout) {
            const Unit* danger = pickUnitTargetNear(u, 4, u.pos, false);
            if (danger) {
                int bestN = -1, bestSc = -1 << 28;
                for (int n1 : neighbors(u.pos)) {
                    if (!o.walk(n1) || G.unitOcc[n1] || G.enemyOcc[n1]) continue;
                    int sc = distance(n1, danger->pos) * 20 - distance(n1, home);
                    if (sc > bestSc) { bestSc = sc; bestN = n1; }
                }
                if (bestN >= 0) { emitMove(u, bestN, -1, false); continue; }
            }
            int targetP = -1;
            if (o.round < 70) {
                int bd = 1 << 28;
                for (auto& s : o.sites) if (s.owner != o.me && enemyPowerNearPos(s.pos, 6) < 60) {
                    int d = distance(u.pos, s.pos); if (d < bd) { bd = d; targetP = s.pos; }
                }
            } else {
                int bd = 1 << 28;
                for (auto& s : o.sites) if (s.owner != o.me && enemyPowerNearPos(s.pos, 8) == 0 && distance(u.pos, s.pos) <= 22) {
                    int d = distance(u.pos, s.pos); if (d < bd) { bd = d; targetP = s.pos; }
                }
            }
            if (targetP >= 0) {
                if (distance(u.pos, targetP) > 2) approachRing(u, targetP, 0, 2, false, true);
                continue;
            }
            int ref = (s_mode == 1 && s_objPos >= 0) ? s_objPos : (s_rallyPos >= 0 ? s_rallyPos : home);
            approachRing(u, ref, 6, 8, false, true);
            continue;
        }

        if (specGoal[i] >= 0) {
            int sp = o.sites[specGoal[i]].pos;
            if (distance(u.pos, sp) <= 2) {
                const Unit* en = pickUnitTargetNear(u, max(rng, 3), sp, true);
                if (en) attackUnitSmart(u, *en);
                continue;
            }
            approachRing(u, sp, 0, 2, false, true);
            continue;
        }

        // Siege units
        if (u.kind == Trebuchet || u.kind == Ballista) {
            int needSt = (u.kind == Trebuchet ? 2 : 1);
            int dminR = (u.kind == Trebuchet ? 5 : 1);
            int dmaxR = (u.kind == Trebuchet ? 9 : rng);
            const Building* tb = pickSiegeTarget2(u, dminR, dmaxR, s_objPos);
            if (tb) {
                if (u.stationary >= needSt) G.c->attack(u.id, tb->id);
                continue;
            }
            if (u.kind == Trebuchet) {
                const Unit* closeE = pickUnitTargetNear(u, 4, u.pos, false);
                if (closeE) { if (retreatFromUnit(u, closeE->pos, armyCenter)) continue; }
            } else {
                int adjCnt = 0; int adjPos = u.pos;
                for (auto& v : o.units) if (v.team != o.me && v.hp > 0 && distance(v.pos, u.pos) <= 1) { adjCnt++; adjPos = v.pos; }
                if (adjCnt >= 2) { if (retreatFromUnit(u, adjPos, armyCenter)) continue; }
            }
            const Unit* en = pickUnitTargetNear(u, dmaxR, s_objPos, true);
            if (en) {
                int de = distance(u.pos, en->pos);
                bool inR = (u.kind == Trebuchet ? (de >= 5 && de <= 9) : (de <= rng));
                if (inR && (s_mode != 1 || distance(en->pos, s_objPos) <= 12 || distance(u.pos, armyCenter) <= 9)) {
                    if (u.stationary >= needSt) G.c->attack(u.id, en->id);
                    continue;
                }
            }
            if (s_mode == 0) {
                approachRing(u, s_rallyPos, 1, 4, false, false);
                continue;
            }
            if (s_mode == 1 && distance(u.pos, s_objPos) + 7 < distance(armyCenter, s_objPos)) {
                if (distance(u.pos, armyCenter) > 9) approachRing(u, armyCenter, 0, 7, false, false);
                continue;
            }
            const Building* appB = (s_mode == 2) ? pickBldForUnit(u, home, 16, 22) : pickBldForUnit(u, s_objPos, 26, 32);
            int tp = appB ? appB->pos : (s_mode == 2 ? home : s_objPos);
            int rmin, rmax;
            if (u.kind == Trebuchet) { rmin = appB ? 5 : 4; rmax = appB ? 7 : 7; }
            else { rmin = appB ? 4 : 3; rmax = 5; }
            approachRing(u, tp, rmin, rmax, true, false);
            continue;
        }

        // Non-siege units: local combat first
        int refPos = (s_mode == 0 && s_rallyPos >= 0) ? s_rallyPos : s_objPos;
        if (refPos < 0) refPos = home;
        int aggroR = (u.kind == Knight) ? 9 : (u.kind == Rider ? 8 : (rng > 1 ? rng + 2 : (u.kind == Sapper ? 5 : 6)));
        const Unit* localEn = pickUnitTargetNear(u, aggroR, refPos, true);
        if (localEn) {
            if (canHitFromHere(u, localEn->pos)) { attackUnitSmart(u, *localEn); continue; }
            int d = distance(u.pos, localEn->pos);
            int dEnRef = distance(localEn->pos, refPos);
            int leashR = (s_mode == 0 ? 8 : (s_mode == 2 ? 14 : 11));
            int chaseMax = (u.kind == Knight ? 10 : (u.kind == Rider ? 9 : (rng > 1 ? rng + 3 : 8)));
            if (dEnRef <= leashR && d <= chaseMax) {
                if (attackUnitSmart(u, *localEn)) continue;
            }
        }

        if (u.kind == Sapper) {
            const Building* sb = pickBldForUnit(u, refPos, s_mode == 2 ? 16 : 20, 16);
            if (sb && attackBldSmart(u, *sb)) continue;
        }

        if (s_mode == 0) {
            if (distance(u.pos, s_rallyPos) <= 4) {
                if (rng > 1) {
                    const Building* bb = pickSiegeBldInRange(u, 1, rng);
                    if (bb && distance(bb->pos, s_rallyPos) <= 10) { G.c->attack(u.id, bb->id); continue; }
                }
                continue;
            }
            approachRing(u, s_rallyPos, 0, 4, false, true);
            continue;
        }

        int dObj = distance(u.pos, s_objPos), dArmyObj = distance(armyCenter, s_objPos);
        if (s_mode == 1) {
            if (friendNear6[i] <= 1 && dObj > 10 && distance(u.pos, armyCenter) > 6 && dObj < dArmyObj) {
                if (approachRing(u, armyCenter, 0, 4, false, true)) continue;
            }
            if (dObj > 8 && dObj + 7 < dArmyObj && friendNear6[i] < 3 && enObjPowForMarch > 120) continue;
        }

        if (s_objKind == 1) {
            int goalC = s_objPos;
            if (s_objSite >= 0 && s_objSite < (int)o.sites.size() && o.sites[s_objSite].second >= 0 && (u.id & 1)) goalC = o.sites[s_objSite].second;
            if (distance(u.pos, goalC) <= 2) {
                if (rng > 1) {
                    const Building* bb = pickSiegeBldInRange(u, 1, rng);
                    if (bb) G.c->attack(u.id, bb->id);
                }
                continue;
            }
            approachRing(u, goalC, 0, 2, false, true);
        } else {
            int cCenter = (s_mode == 2 ? home : s_objPos);
            const Building* targetB = pickBldForUnit(u, cCenter, s_mode == 2 ? 14 : 22, s_mode == 2 ? 18 : 28);
            if (targetB && attackBldSmart(u, *targetB)) continue;
            int rmin = 0, rmax = 3;
            if (s_objKind != 3) {
                if (u.kind == Archer || u.kind == Gunner) { rmin = max(2, rng - 1); rmax = max(rmin, rng); }
                else if (u.kind == Rider) { rmin = 2; rmax = max(3, rng); }
                else { rmin = 1; rmax = 2; }
            }
            approachRing(u, s_objPos, rmin, rmax, false, true);
        }
    }
}

int threatEstPower(int center, int rad) {
    if (center < 0) return 0;
    int visP = 0, memP = 0;
    for (auto& v : G.o->units) {
        if (v.team != G.o->me && v.hp > 0 && distance(v.pos, center) <= rad) visP += prices[v.kind];
    }
    for (auto& m : G.o->last_seen) {
        if (m.team != G.o->me && m.kind >= 0 && m.kind <= Trebuchet && G.o->round - m.round <= 35 && distance(m.pos, center) <= rad) memP += prices[m.kind];
    }
    int estMem = memP * 4 / 5;
    return max(visP, estMem);
}

int makeRallyPoint(int home, int objPos, int steps) {
    if (objPos < 0) objPos = home;
    int cur = home;
    for (int i = 0; i < steps; ++i) {
        int bestN = cur, bestD = distance(cur, objPos);
        for (int nb : neighbors(cur)) {
            if (!G.pass[nb]) continue;
            int d = distance(nb, objPos);
            if (d < bestD) { bestD = d; bestN = nb; }
        }
        if (bestN == cur) break;
        cur = bestN;
    }
    return cur;
}

void microPhase() {
    const Obs& o = *G.o;
    static int s_mode = 0;
    static int s_objKind = 1, s_objSite = -1, s_objPos = -1;
    static int s_rallyPos = -1, s_modeSince = 0, s_startFront = 0, s_minPushUntil = 0;
    static int s_avoidSite = -1, s_avoidUntil = 0, s_avoidBaseUntil = 0, s_avoidBasePos = -1;
    static int s_defClearSince = -1;
    if (o.round == 1) {
        s_mode = 0; s_objKind = 1; s_objSite = -1; s_objPos = -1;
        s_rallyPos = -1; s_modeSince = 0; s_startFront = 0; s_minPushUntil = 0;
        s_avoidSite = -1; s_avoidUntil = 0; s_avoidBaseUntil = 0; s_avoidBasePos = -1;
        s_defClearSince = -1;
    }

    vector<int> homeList;
    for (int i = 0; i < G.myBaseN; ++i) homeList.push_back(G.myBasePos[i]);
    int home = !homeList.empty() ? averagePositions(homeList) : (o.me < (int)o.bases.size() ? o.bases[o.me] : 1250);
    if (home < 0) home = 1250;

    bool baseHurt = false;
    for (int k = 0; k < G.myBaseN; ++k) if (baseWasHurt(G.myBasePos[k])) baseHurt = true;

    vector<int> threatPosList;
    int enNearBase = 0;
    for (auto& v : o.units) {
        if (v.team == o.me || v.hp <= 0) continue;
        bool closeB = false;
        for (int k = 0; k < G.myBaseN; ++k) {
            int d = distance(v.pos, G.myBasePos[k]);
            if (d <= 12) enNearBase++;
            if (d <= 13) closeB = true;
        }
        if (closeB) { threatPosList.push_back(v.pos); continue; }
        int dHomeAny = 999;
        for (int k = 0; k < G.myBaseN; ++k) dHomeAny = min(dHomeAny, distance(v.pos, G.myBasePos[k]));
        if (dHomeAny <= 13) { threatPosList.push_back(v.pos); continue; }
        bool nearCoreBld = false;
        for (auto& bd : o.buildings) {
            if (bd.team != o.me || bd.kind == Wall || bd.hp <= 0) continue;
            if (bd.kind != Barracks && bd.kind != Castle && bd.kind != Academy && bd.kind != Base) continue;
            if (distance(bd.pos, v.pos) <= 5) { nearCoreBld = true; break; }
        }
        if (nearCoreBld && dHomeAny <= 18) threatPosList.push_back(v.pos);
    }
    int threatPow = 0;
    for (auto& v : o.units) {
        if (v.team != o.me && v.hp > 0) {
            for (int tp : threatPosList) if (tp == v.pos) { threatPow += prices[v.kind]; break; }
        }
    }
    bool needDefend = (enNearBase >= 2 || (baseHurt && !threatPosList.empty()) || threatPosList.size() >= 3 || (threatPosList.size() >= 2 && threatPow >= 80));

    vector<int> myCombatIdx, frontIdx;
    for (int i = 0; i < (int)o.units.size(); ++i) {
        auto& u = o.units[i];
        if (u.team != o.me || u.hp <= 0 || u.kind == Scout || u.kind == Medic) continue;
        myCombatIdx.push_back(i);
        if (u.kind != Ballista && u.kind != Trebuchet) frontIdx.push_back(i);
    }
    int totCombat = (int)myCombatIdx.size();
    int frontN = (int)frontIdx.size();

    vector<int> frontPos;
    for (int ii : frontIdx) frontPos.push_back(o.units[ii].pos);
    if (frontPos.empty()) for (int ii : myCombatIdx) frontPos.push_back(o.units[ii].pos);
    int armyCenter = frontPos.empty() ? home : averagePositions(frontPos);
    if (armyCenter < 0) armyCenter = home;

    vector<int> friendNear6(o.units.size(), 0);
    for (int ii : frontIdx) {
        int c = 0;
        for (int jj : frontIdx) if (ii != jj && distance(o.units[ii].pos, o.units[jj].pos) <= 6) c++;
        friendNear6[ii] = c;
    }

    int mySites = 0, siteCnt[8] = {0,0,0,0,0,0,0,0};
    for (auto& s : o.sites) {
        if (s.owner >= 0 && s.owner < 8) siteCnt[s.owner]++;
        if (s.owner == o.me) mySites++;
    }
    int maxOtherSites = 0, leaderTeam = -1;
    for (int t = 0; t < 8; ++t) {
        if (t == o.me) continue;
        if (siteCnt[t] > maxOtherSites) { maxOtherSites = siteCnt[t]; leaderTeam = t; }
    }

    auto pickObjective = [&](int avoidS) {
        int bestS = -1, bestScore = 1 << 28;
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            if (o.sites[s].owner == o.me) continue;
            int sp = o.sites[s].pos;
            int ep = threatEstPower(sp, 9) + (o.sites[s].owner == -1 ? 20 : 90);
            int dA = distance(armyCenter, sp);
            int dH = distance(home, sp);
            int sc = dA * 10 + dH * 4 + ep * 3;
            if (o.sites[s].owner == -1) sc -= 200;
            if (o.sites[s].owner == leaderTeam && maxOtherSites >= 2) sc -= 3500;
            if (mySites == 0 || (o.round >= 430 && mySites < maxOtherSites)) sc -= 3500;
            if (s == s_avoidSite && o.round < s_avoidUntil) sc += 8000;
            if (s == avoidS) sc += 9000;
            if (sc < bestScore) { bestScore = sc; bestS = s; }
        }
        int enBaseTarget = -1, bestBD = 1 << 28;
        for (int i = 0; i < G.enBaseN; ++i) {
            if (!G.enBaseAlive[i]) continue;
            int d = distance(home, G.enBasePos[i]);
            if (G.enBasePos[i] == s_avoidBasePos && o.round < s_avoidBaseUntil) d += 40;
            if (d < bestBD) { bestBD = d; enBaseTarget = G.enBasePos[i]; }
        }
        int targetBldPos = -1, bestBD2 = 1 << 28;
        for (auto& b : o.buildings) {
            if (b.team == o.me || b.hp <= 0 || b.kind == Wall) continue;
            int d = distance(home, b.pos);
            if (d < bestBD2) { bestBD2 = d; targetBldPos = b.pos; }
        }
        int baseGoal = enBaseTarget >= 0 ? enBaseTarget : targetBldPos;

        bool wantShrine = (bestS >= 0);
        if (bestS >= 0) {
            int sp = o.sites[bestS].pos;
            int ep = threatEstPower(sp, 9);
            if (mySites == 0 || (o.round >= 430 && mySites < maxOtherSites) || (o.round >= 560 && mySites <= maxOtherSites && mySites < 2)) wantShrine = true;
            else if (maxOtherSites >= 2) wantShrine = true;
            else if (mySites >= 2) wantShrine = false;
            else {
                if (ep < 160 && frontN >= 12) wantShrine = true;
                else wantShrine = !(frontN >= 24 || myKindCnt[Trebuchet] >= 2);
            }
        }
        if (baseGoal < 0 && bestS >= 0) wantShrine = true;
        if (wantShrine && bestS >= 0) {
            s_objKind = 1; s_objSite = bestS; s_objPos = o.sites[bestS].pos;
        } else if (baseGoal >= 0) {
            s_objKind = 2; s_objSite = -1; s_objPos = baseGoal;
        } else {
            s_objKind = 3; s_objSite = -1; s_objPos = home;
        }
    };

    auto enterRally = [&](int avoidS) {
        s_mode = 0; s_modeSince = o.round; s_defClearSince = -1;
        pickObjective(avoidS);
        s_rallyPos = makeRallyPoint(home, s_objPos, frontN < 20 ? 2 : 4);
    };

    if (needDefend) {
        if (s_mode != 2) { s_mode = 2; s_modeSince = o.round; }
        s_defClearSince = -1;
        s_objKind = 3; s_objSite = -1; s_rallyPos = home;
        if (!threatPosList.empty()) {
            int seedP = threatPosList[0], bestDH = distance(seedP, home);
            for (int tp : threatPosList) { int d = distance(tp, home); if (d < bestDH) { bestDH = d; seedP = tp; } }
            vector<int> cl;
            for (int tp : threatPosList) if (distance(tp, seedP) <= 8) cl.push_back(tp);
            int ap = averagePositions(cl);
            s_objPos = ap >= 0 ? ap : seedP;
        } else s_objPos = home;
    } else if (s_mode == 2) {
        bool clearNow = (enNearBase == 0 && !baseHurt && threatPosList.size() < 3);
        if (clearNow) {
            if (s_defClearSince < 0) s_defClearSince = o.round;
            if (o.round - s_defClearSince >= 2 || o.round - s_modeSince > 90) enterRally(-1);
            else {
                s_objKind = 3; s_rallyPos = home;
                if (!threatPosList.empty()) s_objPos = threatPosList[0];
            }
        } else {
            s_defClearSince = -1;
            s_objKind = 3; s_rallyPos = home;
            if (!threatPosList.empty()) {
                int seedP = threatPosList[0], bestDH = distance(seedP, home);
                for (int tp : threatPosList) { int d = distance(tp, home); if (d < bestDH) { bestDH = d; seedP = tp; } }
                s_objPos = seedP;
            } else s_objPos = home;
        }
    } else if (s_mode == 0) {
        bool invalid = (s_objPos < 0);
        if (s_objKind == 1 && (s_objSite < 0 || s_objSite >= (int)o.sites.size() || o.sites[s_objSite].owner == o.me)) invalid = true;
        if (invalid) pickObjective(-1);
        if (o.round % 20 == 0 || s_rallyPos < 0) s_rallyPos = makeRallyPoint(home, s_objPos, frontN < 20 ? 2 : 4);

        int rallyNear = 0, rallyPow = 0, objNear = 0, objPow = 0;
        for (int ii : frontIdx) {
            int up = prices[o.units[ii].kind];
            if (distance(o.units[ii].pos, s_rallyPos) <= 7) { rallyNear++; rallyPow += up; }
            if (distance(o.units[ii].pos, s_objPos) <= 11) { objNear++; objPow += up; }
        }
        int enObjPow = threatEstPower(s_objPos, s_objKind == 1 ? 10 : 12) + (s_objKind == 1 ? 30 : 150);
        bool push = false;
        if (s_objKind == 1 && rallyNear >= 8 && enObjPow <= 120) push = true;
        if (rallyNear >= 12 && rallyNear * 2 >= frontN && rallyPow * 10 >= enObjPow * 8) push = true;
        if (frontN >= 18 && rallyNear >= 14 && rallyPow * 10 >= enObjPow * 6) push = true;
        if (frontN >= 24 && rallyNear >= 16) push = true;
        if (objNear >= 10 && objPow >= enObjPow) push = true;
        if (o.round < mt_minRallyUntil && !(frontN >= 24 && rallyNear >= 18)) push = false;
        if (push) {
            s_mode = 1; s_modeSince = o.round; s_startFront = frontN; s_minPushUntil = o.round + 15;
            mt_oreAtPushStart = mt_lostOre; mt_startOre = 0;
            for (int ii : frontIdx) mt_startOre += prices[o.units[ii].kind];
        }
    } else {
        bool achieved = false;
        if (s_objKind == 1) {
            if (s_objSite < 0 || s_objSite >= (int)o.sites.size()) achieved = true;
            else if (o.sites[s_objSite].owner == o.me && !enemyNearPos(s_objPos, 4)) achieved = true;
        } else if (s_objKind == 2) {
            bool baseAlive = false;
            for (int i = 0; i < G.enBaseN; ++i) if (G.enBaseAlive[i] && distance(G.enBasePos[i], s_objPos) <= 4) baseAlive = true;
            bool bldNear = false;
            for (auto& b : o.buildings) if (b.team != o.me && b.hp > 0 && b.kind != Wall && distance(b.pos, s_objPos) <= 6) bldNear = true;
            if (!baseAlive && !bldNear) achieved = true;
        } else achieved = true;

        if (achieved) {
            if (frontN >= 10) {
                pickObjective(-1);
                s_startFront = frontN;
                s_modeSince = o.round;
                s_minPushUntil = o.round + 15;
                mt_oreAtPushStart = mt_lostOre; mt_startOre = 0;
                for (int ii : frontIdx) mt_startOre += prices[o.units[ii].kind];
            } else { enterRally(-1); mt_minRallyUntil = o.round + 8; }
        } else {
            int oreLost = mt_lostOre - mt_oreAtPushStart;
            int lossLimit = max(220, mt_startOre * 40 / 100);
            bool heavyLoss = (frontN <= max(4, s_startFront * 45 / 100) || (mt_startOre >= 200 && oreLost >= lossLimit));
            int objMyPow = 0, objNearN = 0;
            for (int ii : frontIdx) {
                if (distance(o.units[ii].pos, s_objPos) <= 12) { objMyPow += prices[o.units[ii].kind]; objNearN++; }
            }
            int enObjP = threatEstPower(s_objPos, 12);
            if (s_objKind == 1 && o.round >= s_minPushUntil && objNearN >= 6 && objMyPow * 10 < enObjP * 4) heavyLoss = true;
            if (o.round < s_minPushUntil && frontN > 3) heavyLoss = false;
            bool stalled = (o.round - s_modeSince > 105);
            if (heavyLoss) { enterRally(-1); mt_minRallyUntil = o.round + 6; }
            else if (stalled) {
                int av = (s_objKind == 1) ? s_objSite : -1;
                if (s_objKind == 1) { s_avoidSite = s_objSite; s_avoidUntil = o.round + 50; }
                else if (s_objKind == 2) { s_avoidBasePos = s_objPos; s_avoidBaseUntil = o.round + 45; }
                enterRally(av);
                mt_minRallyUntil = o.round + 8;
            }
        }
    }

    vector<int> specGoal(o.units.size(), -1);
    for (int s = 0; s < (int)o.sites.size(); ++s) {
        if (o.sites[s].owner != o.me) continue;
        int sp = o.sites[s].pos;
        int rp = enemyPowerNearPos(sp, 5);
        if (rp <= 0) continue;
        int myNear = 0;
        for (int ii : myCombatIdx) if (distance(o.units[ii].pos, sp) <= 5) myNear++;
        if (myNear * 45 >= rp) continue;
        int assignedPow = myNear * 35;
        for (int kPick = 0; kPick < 4 && assignedPow < rp + 50; ++kPick) {
            int bestU = -1, bestD = 1 << 28;
            for (int ii : frontIdx) {
                if (specGoal[ii] >= 0) continue;
                int d = distance(o.units[ii].pos, sp);
                if (d < bestD) { bestD = d; bestU = ii; }
            }
            if (bestU < 0 || bestD > 28) break;
            specGoal[bestU] = s;
            assignedPow += prices[o.units[bestU].kind];
        }
    }
    if (false && totCombat >= 18 && s_mode != 0) {
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            if (o.sites[s].owner == o.me) continue;
            int sp = o.sites[s].pos;
            if (distance(sp, s_objPos) < 12) continue;
            if (threatEstPower(sp, 8) >= 60) continue;
            for (int kPick = 0; kPick < 2; ++kPick) {
                int bestU = -1, bestD = 1 << 28;
                for (int ii : frontIdx) {
                    if (specGoal[ii] >= 0) continue;
                    int d = distance(o.units[ii].pos, sp);
                    if (d < bestD) { bestD = d; bestU = ii; }
                }
                if (bestU < 0 || bestD > 24) break;
                specGoal[bestU] = s;
            }
        }
    }

    for (auto& bd : o.buildings) {
        if (bd.team != o.me || bd.left != 0 || bd.hp <= 0) continue;
        if (bd.kind == Tower || bd.kind == Castle || bd.kind == Cannon || (bd.kind == Base && o.age >= 2)) {
            int br = (bd.kind == Cannon ? 7 : 6) + ((o.mask & (1 << Powder)) && bd.kind != Cannon && bd.kind != Base ? 1 : 0);
            const Unit* bestT = nullptr;
            int bestSc = 0;
            for (auto& v : o.units) {
                if (v.team == o.me || v.hp <= 0 || distance(bd.pos, v.pos) > br) continue;
                int sc = 100 - v.hp;
                if (v.kind == Trebuchet || v.kind == Ballista || v.kind == Sapper) sc += 90;
                if (v.kind == Knight || v.kind == Gunner) sc += 35;
                if (sc > bestSc) { bestSc = sc; bestT = &v; }
            }
            if (bestT && G.c->orders.size() < 470) G.c->attack(bd.id, bestT->id);
        }
    }

    int enObjPowForMarch = threatEstPower(s_objPos, s_objKind == 1 ? 10 : 12);

    for (size_t i = 0; i < o.units.size(); ++i) {
        const Unit& u = o.units[i];
        if (u.team != o.me || u.hp <= 0) continue;
        if (G.c->orders.size() > 486) break;
        int rng = unitRange(u, o.mask);

        if (u.kind == Medic) {
            bool injured = false;
            for (auto& v : o.units) if (v.team == o.me && v.hp > 0 && v.kind != Ballista && v.kind != Trebuchet && v.hp < health[v.kind] && distance(v.pos, u.pos) <= 2) injured = true;
            if (injured) continue;
            int bestP = -1, bestMiss = 12;
            for (auto& v : o.units) {
                if (v.team == o.me && v.hp > 0 && v.kind != Ballista && v.kind != Trebuchet) {
                    int miss = health[v.kind] - v.hp;
                    if (miss > bestMiss && distance(u.pos, v.pos) <= 18) { bestMiss = miss; bestP = v.pos; }
                }
            }
            if (bestP >= 0) approachRing(u, bestP, 1, 2, false, false);
            else {
                int ref = (s_mode == 0 && s_rallyPos >= 0) ? s_rallyPos : armyCenter;
                if (distance(u.pos, ref) > 4) approachRing(u, ref, 2, 4, false, false);
            }
            continue;
        }

        if (u.kind == Scout) {
            const Unit* danger = pickUnitTargetNear(u, 4, u.pos, false);
            if (danger) {
                int bestN = -1, bestSc = -1 << 28;
                for (int n1 : neighbors(u.pos)) {
                    if (!o.walk(n1) || G.unitOcc[n1] || G.enemyOcc[n1]) continue;
                    int sc = distance(n1, danger->pos) * 20 - distance(n1, home);
                    if (sc > bestSc) { bestSc = sc; bestN = n1; }
                }
                if (bestN >= 0) { emitMove(u, bestN, -1, false); continue; }
            }
            int targetP = -1;
            if (o.round < 70) {
                int bd = 1 << 28;
                for (auto& s : o.sites) if (s.owner != o.me && threatEstPower(s.pos, 6) < 40) {
                    int d = distance(u.pos, s.pos); if (d < bd) { bd = d; targetP = s.pos; }
                }
            } else {
                int bd = 1 << 28;
                for (auto& s : o.sites) if (s.owner != o.me && threatEstPower(s.pos, 8) == 0 && distance(u.pos, s.pos) <= 22) {
                    int d = distance(u.pos, s.pos); if (d < bd) { bd = d; targetP = s.pos; }
                }
            }
            if (targetP >= 0) {
                if (distance(u.pos, targetP) > 2) approachRing(u, targetP, 0, 2, false, true);
                continue;
            }
            int ref = (s_mode == 1 && s_objPos >= 0) ? s_objPos : (s_rallyPos >= 0 ? s_rallyPos : home);
            approachRing(u, ref, 5, 7, false, true);
            continue;
        }

        if (specGoal[i] >= 0 && s_mode == 1) {
            int sp = o.sites[specGoal[i]].pos;
            if (distance(u.pos, sp) <= 2) {
                const Unit* en = pickUnitTargetNear(u, max(rng, 3), sp, true);
                if (en) attackUnitSmart(u, *en);
                continue;
            }
            approachRing(u, sp, 0, 2, false, true);
            continue;
        }

        if (u.kind == Trebuchet || u.kind == Ballista) {
            int needSt = (u.kind == Trebuchet ? 2 : 1);
            int dminR = (u.kind == Trebuchet ? 5 : 1);
            int dmaxR = (u.kind == Trebuchet ? 9 : rng);
            if (u.kind == Ballista) {
                const Unit* enB = pickUnitTargetNear(u, rng, s_objPos, true);
                if (enB && distance(u.pos, enB->pos) <= rng) {
                    if (u.stationary >= 1) { G.c->attack(u.id, enB->id); continue; }
                    continue;
                }
            }
            const Building* tb = pickSiegeTarget2(u, dminR, dmaxR, s_objPos);
            if (tb) {
                if (u.stationary >= needSt) G.c->attack(u.id, tb->id);
                continue;
            }
            if (u.kind == Trebuchet) {
                const Unit* closeE = pickUnitTargetNear(u, 4, u.pos, false);
                if (closeE) { if (retreatFromUnit(u, closeE->pos, armyCenter)) continue; }
            } else {
                int adjCnt = 0; int adjPos = u.pos;
                for (auto& v : o.units) if (v.team != o.me && v.hp > 0 && distance(v.pos, u.pos) <= 1) { adjCnt++; adjPos = v.pos; }
                if (adjCnt >= 2) { if (retreatFromUnit(u, adjPos, armyCenter)) continue; }
            }
            if (u.kind == Trebuchet) {
                const Unit* en = pickUnitTargetNear(u, dmaxR, s_objPos, true);
                if (en) {
                    int de = distance(u.pos, en->pos);
                    if (de >= 5 && de <= 9 && (s_mode != 1 || distance(en->pos, armyCenter) <= 10)) {
                        if (u.stationary >= needSt) G.c->attack(u.id, en->id);
                        continue;
                    }
                }
            }
            if (s_mode == 0) {
                approachRing(u, s_rallyPos, 1, 4, false, false);
                continue;
            }
            int dBlob = distance(u.pos, armyCenter);
            if (s_mode == 1 && dBlob > 8) {
                approachRing(u, armyCenter, 2, 6, false, false);
                continue;
            }
            const Building* appB = (s_mode == 2) ? pickBldForUnit(u, home, 15, 20) : pickBldForUnit(u, s_objPos, 22, 26);
            int tp = appB ? appB->pos : (s_mode == 2 ? home : s_objPos);
            if (s_mode == 1 && distance(tp, armyCenter) > 16) tp = armyCenter;
            int rmin, rmax;
            if (u.kind == Trebuchet) { rmin = appB ? 5 : 7; rmax = appB ? 7 : 8; }
            else { rmin = appB ? 4 : 5; rmax = appB ? 5 : 6; }
            approachRing(u, tp, rmin, rmax, true, false);
            continue;
        }

        // Non-siege combat units
        if (s_mode == 0) {
            int guardC = (s_rallyPos >= 0 ? s_rallyPos : home);
            if (rng > 1) {
                const Unit* en = pickUnitTargetNear(u, rng + 3, guardC, true);
                if (en) {
                    int dE = distance(u.pos, en->pos);
                    if (dE <= rng) { G.c->attack(u.id, en->id); continue; }
                    if (distance(en->pos, home) <= 10 || distance(en->pos, guardC) <= 8) {
                        if (attackUnitSmart(u, *en)) continue;
                    }
                }
            } else {
                const Unit* en = pickUnitTargetNear(u, 8, home, false);
                if (en && (distance(en->pos, home) <= 8 || distance(en->pos, guardC) <= 6)) {
                    if (friendNear6[i] >= 1 || distance(en->pos, home) <= 6) {
                        if (attackUnitSmart(u, *en)) continue;
                    }
                }
            }
            if (distance(u.pos, guardC) <= 3) continue;
            approachRing(u, guardC, 0, 3, false, true);
            continue;
        }

        int refPos = s_objPos >= 0 ? s_objPos : home;
        if (s_mode == 2) {
            const Unit* en = pickUnitTargetNear(u, 11, home, true);
            if (en) {
                if (canHitFromHere(u, en->pos)) { attackUnitSmart(u, *en); continue; }
                int dEnHome = distance(en->pos, home);
                int maxChaseHome = (u.kind == Knight || u.kind == Rider) ? 16 : (u.kind == Archer || u.kind == Gunner ? 12 : 13);
                if (dEnHome <= maxChaseHome && distance(u.pos, home) <= 15) {
                    if (attackUnitSmart(u, *en)) continue;
                }
            }
            if (distance(u.pos, home) > 5) { approachRing(u, home, 1, 5, false, true); continue; }
            continue;
        }
        if (s_mode == 1 && s_objKind == 1) {
            int goalC = s_objPos;
            if (s_objSite >= 0 && s_objSite < (int)o.sites.size() && o.sites[s_objSite].second >= 0 && (u.id & 1)) goalC = o.sites[s_objSite].second;
            int dC = distance(u.pos, goalC);
            int aggroR = (u.kind == Knight) ? 9 : (u.kind == Rider ? 8 : (rng > 1 ? rng + 2 : 6));
            const Unit* en = pickUnitTargetNear(u, aggroR, goalC, true);
            if (en && distance(en->pos, goalC) <= 11) {
                if (canHitFromHere(u, en->pos)) { attackUnitSmart(u, *en); continue; }
                int deU = distance(u.pos, en->pos);
                int chaseMax = (u.kind == Knight ? 9 : (u.kind == Rider ? 8 : (rng > 1 ? rng + 2 : 6)));
                bool okChase = (deU <= chaseMax && (friendNear6[i] >= 1 || u.kind == Knight || rng > 1 || distance(u.pos, armyCenter) <= 6));
                if (okChase && attackUnitSmart(u, *en)) continue;
            }
            if (dC <= 2) {
                if (rng > 1) {
                    const Unit* en2 = pickUnitTargetNear(u, rng, u.pos, false);
                    if (en2) { G.c->attack(u.id, en2->id); continue; }
                }
                continue;
            }
            if (friendNear6[i] <= 1 && dC > 12 && distance(u.pos, armyCenter) > 5) {
                if (approachRing(u, armyCenter, 0, 4, false, true)) continue;
            }
            approachRing(u, goalC, 0, 2, false, true);
            continue;
        }

        int aggroR = (u.kind == Knight) ? 8 : (u.kind == Rider ? 7 : (rng > 1 ? rng + 1 : (u.kind == Sapper ? 4 : 5)));
        const Unit* localEn = pickUnitTargetNear(u, aggroR, refPos, true);
        if (localEn) {
            if (canHitFromHere(u, localEn->pos)) { attackUnitSmart(u, *localEn); continue; }
            int d = distance(u.pos, localEn->pos);
            int dEnRef = distance(localEn->pos, refPos);
            int chaseMax = (u.kind == Knight ? 8 : (u.kind == Rider ? 7 : (rng > 1 ? rng + 2 : 6)));
            bool blobOk = (friendNear6[i] >= 2 || distance(u.pos, armyCenter) <= 7);
            if (dEnRef <= 10 && d <= chaseMax && blobOk) {
                if (attackUnitSmart(u, *localEn)) continue;
            }
        }

        if (u.kind == Sapper) {
            const Building* sb = pickBldForUnit(u, s_mode == 2 ? home : s_objPos, s_mode == 2 ? 16 : 20, 16);
            if (sb && attackBldSmart(u, *sb)) continue;
        }

        int dObj = distance(u.pos, s_objPos);
        {
            int cCenter = (s_mode == 2 ? home : s_objPos);
            const Building* targetB = pickBldForUnit(u, cCenter, s_mode == 2 ? 14 : 22, s_mode == 2 ? 18 : 28);
            if (targetB && attackBldSmart(u, *targetB)) continue;
            int rmin = 0, rmax = 3;
            if (s_objKind != 3) {
                if (u.kind == Archer || u.kind == Gunner) { rmin = max(2, rng - 1); rmax = max(rmin, rng); }
                else if (u.kind == Rider) { rmin = 2; rmax = max(3, rng); }
                else { rmin = 1; rmax = 2; }
            }
            approachRing(u, s_objPos, rmin, rmax, false, true);
        }
    }
}

} // namespace

void act(const arena::Obs& o, arena::Commands& c) {
    using namespace arena;
    G.o = &o;
    G.c = &c;
    if (o.round == 1) {
        memset(G.blockUntil, 0, sizeof(G.blockUntil));
        memset(G.prevBaseHp, 0, sizeof(G.prevBaseHp));
        memset(G.orderDest, -1, sizeof(G.orderDest));
        G.bfsStamp = 0;
        memset(G.bfsMark, 0, sizeof(G.bfsMark));
        compInit = false;
        for (int k = 0; k <= Trebuchet; ++k) compShare[k] = 0.1;
        compShare[Archer] = 0.25;
    }
    prepareObs();
    if (o.round == 1) { mt_prevN = 0; mt_lostOre = 0; }
    else {
        int nPrev = mt_prevN;
        for (int i = 0; i < nPrev; ++i) {
            bool found = false;
            for (auto& u : o.units) if (u.id == mt_prevId[i]) { found = true; break; }
            if (!found && mt_prevKind[i] >= 0 && mt_prevKind[i] <= Trebuchet) mt_lostOre += prices[mt_prevKind[i]];
        }
    }
    mt_prevN = 0;
    for (auto& u : o.units) {
        if (u.team != o.me || u.hp <= 0 || mt_prevN >= 600) continue;
        mt_prevId[mt_prevN] = u.id; mt_prevKind[mt_prevN] = u.kind; mt_prevN++;
    }
    updateEnemyComp();
    economyPhase();
    trainingPhase();
    microPhase();
    for (auto& cmd : c.orders) if (cmd.op == 1) {
        for (auto& u : o.units) if (u.id == cmd.a && u.team == o.me &&
                (u.kind == Spear || u.kind == Shield)) {
            if (enemyNearPos(u.pos, 1)) cmd = {3, u.id, 0, 0};
            break;
        }
    }

    // Snapshot data for next turn diagnostics and memory
    for (int i = 0; i < 600; ++i) G.orderDest[i] = -1;
    for (size_t i = 0; i < c.orders.size() && i < 600; ++i) {
        G.orderDest[i] = (c.orders[i].op == 1 ? c.orders[i].b : -1);
    }
    updateBaseHpMemory();
}
