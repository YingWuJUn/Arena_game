#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>
#include <vector>

using namespace arena;

static const int INF = 1000000;

static int g_nbr[2500][6];
static unsigned char g_deg[2500];
static bool g_init = false;

static unsigned char g_blk[2500];
static unsigned char g_eocc[2500];
static unsigned char g_ownocc[2500];
static unsigned char g_claim[2500];
static int g_q[2500];

static int g_gsrc[48];
static int g_gcnt = 0;
static int g_field[48][2500];

static signed char g_role[32768];
static signed char g_gsite[32768];

static unsigned char g_blockBig[2500];
static unsigned char g_blockSmall[2500];
static unsigned char g_extBig[2500];
static unsigned char g_extSmall[2500];
static unsigned char g_oreUsed[2500];
static bool g_buildMasksReady = false;
static int g_markStamp[2500];
static int g_markCur = 0;
static int g_markQ[2500];
static int g_markD[2500];

struct PendingBuild {
    int kind;
    int pos;
    int ore;
};

static void initTables() {
    if (g_init) return;
    for (int p = 0; p < 2500; ++p) {
        int n = 0;
        const std::vector<int>& nb = neighbors(p);
        for (int q : nb) {
            if (n < 6) g_nbr[p][n++] = q;
        }
        g_deg[p] = (unsigned char)n;
    }
    g_init = true;
}

static void buildBlocked(const Obs& o) {
    for (int i = 0; i < 2500; ++i) {
        g_blk[i] = walkableTerrain(o.tiles[i]) ? 0 : 1;
        g_eocc[i] = 0;
        g_ownocc[i] = 0;
    }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (!o.alive[i]) continue;
        int b = o.bases[i];
        if (!valid(b)) continue;
        g_blk[b] = 1;
        for (int k = 0; k < g_deg[b]; ++k) g_blk[g_nbr[b][k]] = 1;
    }
    for (const Building& b : o.buildings) {
        if (!valid(b.pos)) continue;
        g_blk[b.pos] = 1;
        int r = radius(b.kind);
        if (r) {
            for (int k = 0; k < g_deg[b.pos]; ++k) g_blk[g_nbr[b.pos][k]] = 1;
        }
    }
    for (const Unit& u : o.units) {
        if (!valid(u.pos)) continue;
        if (u.team == o.me) g_ownocc[u.pos] = 1;
        else g_eocc[u.pos] = 1;
    }
}

static int nearestFreeCell(int p) {
    if (valid(p) && !g_blk[p]) return p;
    int best = valid(p) ? p : 0;
    int bd = INF;
    for (int i = 0; i < 2500; ++i) {
        if (g_blk[i]) continue;
        int d = distance(p, i);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static int* getField(const Obs& o, int goalPos) {
    (void)o;
    for (int i = 0; i < g_gcnt; ++i) {
        if (g_gsrc[i] == goalPos) return g_field[i];
    }
    int slot;
    if (g_gcnt < 48) {
        slot = g_gcnt++;
    } else {
        slot = 47;
    }
    g_gsrc[slot] = goalPos;
    int* d = g_field[slot];
    for (int i = 0; i < 2500; ++i) d[i] = INF;
    int src = nearestFreeCell(goalPos);
    if (!valid(src)) return d;
    int head = 0, tail = 0;
    d[src] = 0;
    g_q[tail++] = src;
    while (head < tail) {
        int u = g_q[head++];
        int nd = d[u] + 1;
        for (int k = 0; k < g_deg[u]; ++k) {
            int v = g_nbr[u][k];
            if (g_blk[v]) continue;
            if (d[v] == INF) {
                d[v] = nd;
                g_q[tail++] = v;
            }
        }
    }
    return d;
}

static int effRange(int kind, int mask) {
    int r = ranges[kind];
    if (mask & (1 << Powder)) {
        if (kind == Archer || kind == Rider || kind == Gunner || kind == Tower || kind == Castle) r += 1;
    }
    return r;
}

static bool isSiege(int kind) {
    return kind == Ballista || kind == Trebuchet;
}

static bool canStep(const Obs& o, int q, int selfPos) {
    if (!valid(q)) return false;
    if (g_blk[q]) return false;
    if (g_eocc[q]) return false;
    if (g_claim[q]) return false;
    if (q != selfPos && g_ownocc[q]) return false;
    (void)o;
    return true;
}

static int terrainCost(char ch) {
    if (ch == '^') return 0;
    if (ch == 'T') return 1;
    if (ch == '~') return 2;
    return 1;
}

static int pickNextStep(const Obs& o, int cur, int selfPos, int goalPos, const int* dist, int prev) {
    int best = -1;
    int bestScore = INF * 4;
    int curDist = valid(cur) ? dist[cur] : INF;
    int fallback = -1;
    int fbScore = INF * 4;
    for (int k = 0; k < g_deg[cur]; ++k) {
        int q = g_nbr[cur][k];
        if (q == prev) continue;
        if (!canStep(o, q, selfPos)) continue;
        int d = dist[q];
        int sc;
        if (d < INF) {
            sc = d * 16 + terrainCost(o.tiles[q]) * 2;
        } else {
            sc = INF * 2 + distance(q, goalPos) * 16;
        }
        if (d >= curDist && curDist < INF) {
            sc += 100000;
        }
        if (sc < bestScore) {
            bestScore = sc;
            best = q;
        }
        if (fallback < 0 || sc < fbScore) {
            fbScore = sc;
            fallback = q;
        }
    }
    if (best >= 0) return best;
    return fallback;
}

static int pickGreedy(const Obs& o, int cur, int selfPos, int goal) {
    int curD = distance(cur, goal);
    int best = -1;
    int bestSc = INF;
    for (int k = 0; k < g_deg[cur]; ++k) {
        int q = g_nbr[cur][k];
        if (!canStep(o, q, selfPos)) continue;
        int d = distance(q, goal);
        if (d >= curD) continue;
        int sc = d * 10 + terrainCost(o.tiles[q]);
        if (sc < bestSc) {
            bestSc = sc;
            best = q;
        }
    }
    return best;
}

static int checkGreedySteps(const Obs& o, int pos, int kind, int selfPos, int goalPos, int* out1, int* out2) {
    *out1 = -1;
    *out2 = -1;
    int p1 = pickGreedy(o, pos, selfPos, goalPos);
    if (p1 < 0) return 0;
    *out1 = p1;
    if (fast(kind)) {
        int p2 = pickGreedy(o, p1, selfPos, goalPos);
        if (p2 >= 0) {
            *out2 = p2;
            return 2;
        }
    }
    return 1;
}

static int checkPathSteps(const Obs& o, int pos, int kind, int goalPos, const int* dist, int* out1, int* out2) {
    *out1 = -1;
    *out2 = -1;
    if (!valid(pos)) return 0;
    int d0 = dist[pos];
    if (d0 == 0) return 0;
    int p1 = pickNextStep(o, pos, pos, goalPos, dist, -1);
    if (p1 < 0) return 0;
    *out1 = p1;
    if (fast(kind)) {
        int p2 = pickNextStep(o, p1, pos, goalPos, dist, pos);
        if (p2 >= 0) *out2 = p2;
    }
    return (*out2 >= 0) ? 2 : 1;
}

static bool quickLand(const Obs& o, int p, int r) {
    if (!valid(p)) return false;
    auto land = [&](int i) { return o.tiles[i] == '.' || o.tiles[i] == '^'; };
    if (!land(p)) return false;
    if (r) {
        if (neighbors(p).size() != 6) return false;
        for (int q : neighbors(p)) {
            if (!land(q)) return false;
        }
    }
    return true;
}

static bool pendingConflict(const std::vector<PendingBuild>& pend, int kind, int p, int ore) {
    int r = radius(kind);
    for (const PendingBuild& pb : pend) {
        if (kind == Collector && pb.kind == Collector && ore >= 0 && ore == pb.ore) return true;
        int r2 = radius(pb.kind);
        int gap = distance(p, pb.pos) - r - r2;
        int lim = (r != 0) ? r : r2;
        if (gap <= lim) return true;
    }
    return false;
}

static bool placementPrefilter(const Obs& o, int kind, int p, int ore, const std::vector<PendingBuild>& pend, bool* inRange) {
    int r = radius(kind);
    if (!quickLand(o, p, r)) return false;
    if (p < 0 || p >= 2500) return false;
    for (const Site& s : o.sites) {
        if (distance(p, s.pos) <= 1 + r) return false;
        if (s.second >= 0 && distance(p, s.second) <= 1 + r) return false;
    }
    for (const Unit& u : o.units) {
        if (distance(p, u.pos) <= r) return false;
    }
    bool rangeFound = false;
    for (const Building& b : o.buildings) {
        int rb = radius(b.kind);
        int gap = distance(p, b.pos) - r - rb;
        int lim = (r != 0) ? r : rb;
        if (gap <= lim) return false;
        if (kind == Collector && ore >= 0 && b.ore == ore) return false;
        if (b.team != o.me) {
            if (gap <= (b.kind == Wall ? 3 : 9)) return false;
        } else if (b.left == 0 && extends(b.kind) && gap <= 5) {
            rangeFound = true;
        }
    }
    if (!rangeFound) return false;
    if (pendingConflict(pend, kind, p, ore)) return false;
    *inRange = true;
    return true;
}

static void markDisc(unsigned char* mask, int center, int rad) {
    if (!valid(center)) return;
    g_markCur++;
    if (g_markCur >= 1000000000) {
        for (int i = 0; i < 2500; ++i) g_markStamp[i] = 0;
        g_markCur = 1;
    }
    int head = 0, tail = 0;
    g_markStamp[center] = g_markCur;
    g_markQ[tail] = center;
    g_markD[tail] = 0;
    tail++;
    mask[center] = 1;
    while (head < tail) {
        int u = g_markQ[head];
        int d = g_markD[head];
        head++;
        if (d >= rad) continue;
        for (int k = 0; k < g_deg[u]; ++k) {
            int v = g_nbr[u][k];
            if (g_markStamp[v] == g_markCur) continue;
            g_markStamp[v] = g_markCur;
            mask[v] = 1;
            g_markQ[tail] = v;
            g_markD[tail] = d + 1;
            tail++;
        }
    }
}

static void prepareBuildMasks(const Obs& o) {
    if (g_buildMasksReady) return;
    for (int i = 0; i < 2500; ++i) {
        g_blockBig[i] = 0;
        g_blockSmall[i] = 0;
        g_extBig[i] = 0;
        g_extSmall[i] = 0;
        g_oreUsed[i] = 0;
    }
    for (const Building& b : o.buildings) {
        int rb = radius(b.kind);
        if (b.ore >= 0 && b.ore < 2500) g_oreUsed[b.ore] = 1;
        if (b.team == o.me) {
            if (rb) {
                markDisc(g_blockBig, b.pos, 3);
                markDisc(g_blockSmall, b.pos, 2);
            } else {
                markDisc(g_blockBig, b.pos, 2);
                markDisc(g_blockSmall, b.pos, 0);
            }
            if (b.left == 0 && extends(b.kind)) {
                markDisc(g_extBig, b.pos, 6 + rb);
                markDisc(g_extSmall, b.pos, 5 + rb);
            }
        } else {
            if (b.kind == Wall) {
                markDisc(g_blockBig, b.pos, 4);
                markDisc(g_blockSmall, b.pos, 3);
            } else if (rb) {
                markDisc(g_blockBig, b.pos, 11);
                markDisc(g_blockSmall, b.pos, 10);
            } else {
                markDisc(g_blockBig, b.pos, 10);
                markDisc(g_blockSmall, b.pos, 9);
            }
        }
    }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (!o.alive[i]) continue;
        int bc = o.bases[i];
        if ((int)i == o.me) {
            markDisc(g_blockBig, bc, 3);
            markDisc(g_blockSmall, bc, 2);
            markDisc(g_extBig, bc, 7);
            markDisc(g_extSmall, bc, 6);
        } else {
            markDisc(g_blockBig, bc, 11);
            markDisc(g_blockSmall, bc, 10);
        }
    }
    for (const Site& s : o.sites) {
        markDisc(g_blockBig, s.pos, 2);
        markDisc(g_blockSmall, s.pos, 1);
        if (s.second >= 0) {
            markDisc(g_blockBig, s.second, 2);
            markDisc(g_blockSmall, s.second, 1);
        }
    }
    for (const Unit& u : o.units) {
        markDisc(g_blockBig, u.pos, 1);
        markDisc(g_blockSmall, u.pos, 0);
    }
    g_buildMasksReady = true;
}

static int findBuildSpot(const Obs& o, int kind, int myBase, int preferNearKind,
                         const std::vector<PendingBuild>& pend) {
    prepareBuildMasks(o);
    int r = radius(kind);
    unsigned char* block = r ? g_blockBig : g_blockSmall;
    unsigned char* ext = r ? g_extBig : g_extSmall;
    std::vector<std::pair<int, int>> cands;
    cands.reserve(128);
    for (int p = 0; p < 2500; ++p) {
        if (block[p] || !ext[p]) continue;
        if (!quickLand(o, p, r)) continue;
        if (pendingConflict(pend, kind, p, -1)) continue;
        int score = 0;
        if (kind == Workshop) {
            int bestGap = 100;
            for (const Building& b : o.buildings) {
                if (b.team != o.me) continue;
                if (b.kind != Barracks && b.kind != Castle) continue;
                int gap = distance(p, b.pos) - r - radius(b.kind);
                if (gap < bestGap) bestGap = gap;
            }
            if (bestGap > 3) score += (bestGap - 3) * 200;
            score += bestGap * 20;
            score += distance(p, myBase) * 2;
        } else if (kind == Tower || kind == Cannon) {
            score += distance(p, myBase) * 10;
            if (preferNearKind >= 0) score += distance(p, preferNearKind) * 4;
        } else if (kind == Beacon && preferNearKind >= 0) {
            score += distance(p, preferNearKind) * 14;
            score += distance(p, myBase) * 1;
        } else {
            score += distance(p, myBase) * 8;
            if (preferNearKind >= 0) score += distance(p, preferNearKind) * 3;
        }
        score += terrainCost(o.tiles[p]) * 3;
        cands.push_back({score, p});
    }
    if (cands.empty()) return -1;
    std::sort(cands.begin(), cands.end());
    int tried = 0;
    for (const auto& c : cands) {
        if (tried++ > 100) break;
        if (o.can_build(kind, c.second)) return c.second;
    }
    return -1;
}

static int findCollectorSpot(const Obs& o, int myBase, const std::vector<PendingBuild>& pend, int* outOre) {
    prepareBuildMasks(o);
    struct Cand { int score; int pos; int ore; };
    std::vector<Cand> cands;
    cands.reserve(128);
    for (const Ore& m : o.ores) {
        if (m.left == 0) continue;
        if (m.owner >= 0) continue;
        if (!valid(m.pos)) continue;
        if (g_oreUsed[m.pos]) continue;
        bool unknown = (m.left == -1 || m.owner == -2);
        int baseScore = distance(m.pos, myBase) * 8;
        if (o.tiles[m.pos] == '*') baseScore -= 30;
        if (unknown) baseScore += 35;
        for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
            if (i == (size_t)o.me || !o.alive[i]) continue;
            if (distance(m.pos, o.bases[i]) < 8) baseScore += 50;
        }
        for (const Unit& u : o.units) {
            if (u.team != o.me && distance(m.pos, u.pos) <= 4) baseScore += 40;
        }
        for (int q : neighbors(m.pos)) {
            if (!valid(q)) continue;
            if (g_blockSmall[q] || !g_extSmall[q]) continue;
            if (!quickLand(o, q, 0)) continue;
            if (pendingConflict(pend, Collector, q, m.pos)) continue;
            int score = baseScore + terrainCost(o.tiles[q]) * 3;
            cands.push_back({score, q, m.pos});
        }
    }
    if (cands.empty()) return -1;
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
        if (a.score != b.score) return a.score < b.score;
        if (a.pos != b.pos) return a.pos < b.pos;
        return a.ore < b.ore;
    });
    int tried = 0;
    for (const Cand& cd : cands) {
        if (tried++ > 100) break;
        if (o.can_build(Collector, cd.pos, cd.ore)) {
            *outOre = cd.ore;
            return cd.pos;
        }
    }
    return -1;
}

static int siteAnchor(const Obs& o, int si) {
    if (si < 0 || si >= (int)o.sites.size()) return -1;
    return o.sites[si].pos;
}

static int sitePost(const Obs& o, int si, int myBase) {
    if (si < 0 || si >= (int)o.sites.size()) return myBase;
    const Site& s = o.sites[si];
    int best = -1;
    int bestScore = INF;
    for (int p = 0; p < 2500; ++p) {
        if (g_blk[p]) continue;
        int dp = distance(p, s.pos);
        int d2 = (s.second >= 0) ? distance(p, s.second) : INF;
        int dm = std::min(dp, d2);
        if (dm > 2) continue;
        int score = dm * 30 + terrainCost(o.tiles[p]) * 2 + distance(p, myBase) / 8;
        if (dp <= 2) score -= 5;
        if (score < bestScore) {
            bestScore = score;
            best = p;
        }
    }
    if (best < 0) best = nearestFreeCell(s.pos);
    return best;
}

struct MyUInfo { int idx, id, pos, kind, hp, ready, stationary; };
struct EnUInfo { int id, pos, kind, hp, team; };
struct EnBInfo { int id, pos, kind, hp, left, team; };

static int g_buildFailUntil[21];
static int g_colFailUntil = 0;
static MyUInfo g_mu[700];
static int g_nMu = 0;
static EnUInfo g_eu[700];
static int g_nEu = 0;
static EnBInfo g_eb[700];
static int g_nEb = 0;

static const signed char ROLE_HOME = 1;
static const signed char ROLE_SITE = 2;
static const signed char ROLE_ARMY = 3;

static int roleOf(int id) {
    if (id >= 0 && id < 32768 && g_role[id] != 0) return g_role[id];
    return ROLE_ARMY;
}

static int siteOf(int id) {
    if (id >= 0 && id < 32768) return g_gsite[id];
    return -1;
}

static int chooseUnitKind(const Obs& o, const int* kc, int nUnits, int nQueued) {
    if (nUnits + nQueued == 0 && o.sites.size() > 0 && o.unlocked(Scout)) return Scout;
    int w[21];
    for (int i = 0; i < 21; ++i) w[i] = 0;
    if (o.age <= 1) {
        w[Spear] = 3; w[Shield] = 3; w[Archer] = 3;
    } else if (o.age == 2) {
        if (o.income < 18) {
            w[Spear] = 4; w[Shield] = 4; w[Archer] = 4; w[Medic] = 1; w[Sapper] = 1; w[Knight] = 2; w[Rider] = 1;
        } else {
            w[Spear] = 2; w[Shield] = 5; w[Archer] = 2; w[Medic] = 1; w[Sapper] = 1; w[Knight] = 5; w[Rider] = 1;
        }
    } else {
        if (o.mask & (1 << Powder)) {
            if (o.income < 26) {
                w[Spear] = 2; w[Shield] = 4; w[Archer] = 3; w[Medic] = 1; w[Sapper] = 1; w[Knight] = 3; w[Gunner] = 3; w[Rider] = 1;
            } else {
                w[Spear] = 1; w[Shield] = 5; w[Archer] = 1; w[Medic] = 1; w[Sapper] = 1; w[Knight] = 5; w[Gunner] = 5; w[Rider] = 1;
            }
        } else {
            if (o.income < 26) {
                w[Spear] = 3; w[Shield] = 4; w[Archer] = 4; w[Medic] = 1; w[Sapper] = 1; w[Knight] = 3; w[Rider] = 1;
            } else {
                w[Spear] = 2; w[Shield] = 5; w[Archer] = 2; w[Medic] = 1; w[Sapper] = 1; w[Knight] = 5; w[Rider] = 2;
            }
        }
    }
    int bestKind = -1;
    int bestScore = INF;
    for (int k = Spear; k <= Rider; ++k) {
        if (k == Scout) continue;
        if (w[k] <= 0) continue;
        if (!o.unlocked(k)) continue;
        if (k == Knight || k == Rider || k == Gunner) {
            if (o.round < 20) continue;
        }
        int score = (kc[k] + 1) * 100 / w[k];
        if (score < bestScore || (score == bestScore && bestKind >= 0 && prices[k] < prices[bestKind])) {
            bestScore = score;
            bestKind = k;
        }
    }
    if (bestKind < 0) bestKind = Spear;
    return bestKind;
}

static int chooseNextTech(const Obs& o, int nCollector) {
    (void)nCollector;
    if (!(o.mask & (1 << Mining))) return Mining;
    if (!(o.mask & (1 << Veterans))) return Veterans;
    if (!(o.mask & (1 << Powder))) return Powder;
    return -1;
}

static bool isRangedKind(int k) {
    return k == Archer || k == Rider || k == Gunner || k == Ballista || k == Trebuchet;
}

static bool ordinaryRanged(int k) {
    return k == Archer || k == Rider || k == Ballista || k == Trebuchet;
}

static int estimateHit(int myKind, int mask, int enemyKind, int enemyHp) {
    int pw = combatPower(myKind, mask);
    if (pw <= 0) return 0;
    int dmg = counterDamage(myKind, enemyKind, pw);
    if (enemyKind == Shield && ordinaryRanged(myKind)) dmg = dmg / 2;
    if (dmg < 1) dmg = 1;
    (void)enemyHp;
    return dmg;
}

static int chooseEnemyUnitTarget(const Obs& o, const MyUInfo& u, int anchor, int role, bool attacking, int siteAnchorPos) {
    int effR = effRange(u.kind, o.mask);
    int engage = effR + 2;
    if (engage < 6) engage = 6;
    int best = -1;
    int bestScore = -1000000;
    for (int i = 0; i < g_nEu; ++i) {
        const EnUInfo& e = g_eu[i];
        int d = distance(u.pos, e.pos);
        if (d > engage) continue;
        if (role == ROLE_HOME) {
            if (distance(e.pos, anchor) > 12 && d > 4) continue;
        } else if (role == ROLE_SITE) {
            if (distance(e.pos, siteAnchorPos) > 6 && d > 3) continue;
        } else {
            if (!attacking) {
                if (distance(e.pos, anchor) > 14 && d > 5) continue;
            }
        }
        int hit = estimateHit(u.kind, o.mask, e.kind, e.hp);
        int score = hit * 30 / (e.hp + 8);
        if (d <= effR) score += 60;
        score -= d * 3;
        if (e.kind == Medic || e.kind == Trebuchet || e.kind == Ballista) score += 15;
        if (score > bestScore) {
            bestScore = score;
            best = i;
        }
    }
    return best;
}

void act(const Obs& o, Commands& c) {
    initTables();
    g_gcnt = 0;
    g_buildMasksReady = false;
    if (o.round <= 1) {
        for (int i = 0; i < 32768; ++i) { g_role[i] = 0; g_gsite[i] = 0; }
        for (int i = 0; i < 21; ++i) g_buildFailUntil[i] = 0;
        g_colFailUntil = 0;
        g_markCur = 0;
        for (int i = 0; i < 2500; ++i) g_markStamp[i] = 0;
    }
    buildBlocked(o);
    for (int i = 0; i < 2500; ++i) g_claim[i] = 0;

    int me = o.me;
    int myBase = (me >= 0 && me < (int)o.bases.size()) ? o.bases[me] : 0;

    g_nMu = 0;
    g_nEu = 0;
    g_nEb = 0;
    int kc[21];
    for (int i = 0; i < 21; ++i) kc[i] = 0;
    for (const Unit& u : o.units) {
        if (u.team == me) {
            if (g_nMu < 700) {
                g_mu[g_nMu].idx = g_nMu;
                g_mu[g_nMu].id = u.id;
                g_mu[g_nMu].pos = u.pos;
                g_mu[g_nMu].kind = u.kind;
                g_mu[g_nMu].hp = u.hp;
                g_mu[g_nMu].ready = u.ready;
                g_mu[g_nMu].stationary = u.stationary;
                g_nMu++;
                if (u.kind >= 0 && u.kind < 21) kc[u.kind]++;
            }
        } else {
            if (g_nEu < 700) {
                g_eu[g_nEu].id = u.id;
                g_eu[g_nEu].pos = u.pos;
                g_eu[g_nEu].kind = u.kind;
                g_eu[g_nEu].hp = u.hp;
                g_eu[g_nEu].team = u.team;
                g_nEu++;
            }
        }
    }
    for (const Building& b : o.buildings) {
        if (b.team != me && g_nEb < 700) {
            g_eb[g_nEb].id = b.id;
            g_eb[g_nEb].pos = b.pos;
            g_eb[g_nEb].kind = b.kind;
            g_eb[g_nEb].hp = b.hp;
            g_eb[g_nEb].left = b.left;
            g_eb[g_nEb].team = b.team;
            g_nEb++;
        }
    }

    int nCollector = 0, nBarracks = 0, nBarracksDone = 0, nWorkshop = 0;
    int nCastle = 0, nCastleDone = 0, nAcademy = 0, nAcademyDone = 0, nTower = 0;
    int nBeacon = 0, nBeaconBuilding = 0, nCannon = 0;
    int ownBaseHp = 0;
    bool baseSeen = false;
    for (const Building& b : o.buildings) {
        if (b.team != me) continue;
        if (b.kind == Base && b.pos == myBase && b.hp > 0) {
            ownBaseHp = b.hp;
            baseSeen = true;
        }
        if (b.kind == Collector) nCollector++;
        else if (b.kind == Barracks) { nBarracks++; if (b.left == 0) nBarracksDone++; }
        else if (b.kind == Workshop) nWorkshop++;
        else if (b.kind == Castle) { nCastle++; if (b.left == 0) nCastleDone++; }
        else if (b.kind == Academy) { nAcademy++; if (b.left == 0) nAcademyDone++; }
        else if (b.kind == Tower) nTower++;
        else if (b.kind == Beacon) { nBeacon++; if (b.left != 0) nBeaconBuilding++; }
        else if (b.kind == Cannon) nCannon++;
    }
    int maxBaseHp = (o.age == 1) ? 1800 : ((o.age == 2) ? 2400 : 3200);
    if (!baseSeen) ownBaseHp = maxBaseHp;

    int ns = (int)o.sites.size();
    if (ns > 8) ns = 8;
    int aliveTeams = 0;
    for (size_t i = 0; i < o.alive.size(); ++i) if (o.alive[i]) aliveTeams++;
    int homeWant = 2;
    int siteBaseWant = (o.round >= 560 && g_nMu >= 24) ? 2 : 1;
    int wantGuards[8];
    bool enemyNearSite[8];
    for (int si = 0; si < 8; ++si) { wantGuards[si] = 0; enemyNearSite[si] = false; }
    for (int si = 0; si < ns; ++si) {
        int cnt6 = 0;
        int cnt9 = 0;
        for (int k = 0; k < g_nEu; ++k) {
            int d = distance(g_eu[k].pos, o.sites[si].pos);
            if (o.sites[si].second >= 0) d = std::min(d, distance(g_eu[k].pos, o.sites[si].second));
            if (d <= 6) cnt6++;
            if (d <= 9) cnt9++;
        }
        int want = siteBaseWant;
        if (o.sites[si].owner == me && cnt6 > 0) want = std::max(want, 2);
        if (want > 2) want = 2;
        wantGuards[si] = want;
        enemyNearSite[si] = (cnt9 > 0);
    }
    int guardCnt[8];
    for (int i = 0; i < 8; ++i) guardCnt[i] = 0;
    int homeCnt = 0, armyCnt = 0;
    for (int i = 0; i < g_nMu; ++i) {
        const MyUInfo& u = g_mu[i];
        int r = (u.id >= 0 && u.id < 32768) ? g_role[u.id] : 0;
        if (r == ROLE_SITE) {
            int si = (u.id >= 0 && u.id < 32768) ? g_gsite[u.id] : -1;
            if (si >= 0 && si < ns) guardCnt[si]++;
            else armyCnt++;
        } else if (r == ROLE_HOME) {
            homeCnt++;
        } else if (r == ROLE_ARMY) {
            armyCnt++;
        }
    }
    for (int i = 0; i < g_nMu; ++i) {
        MyUInfo& u = g_mu[i];
        if (u.id < 0 || u.id >= 32768) continue;
        if (g_role[u.id] != 0) continue;
        int totalGuards = 0;
        for (int si = 0; si < ns; ++si) totalGuards += guardCnt[si];
        int bestSite = -1;
        int bestD = INF;
        for (int si = 0; si < ns; ++si) {
            if (guardCnt[si] >= wantGuards[si]) continue;
            int d = distance(u.pos, o.sites[si].pos);
            if (d < bestD) { bestD = d; bestSite = si; }
        }
        bool isScout = (u.kind == Scout);
        if (u.kind == Medic) {
            g_role[u.id] = ROLE_ARMY;
            armyCnt++;
            continue;
        }
        if (bestSite >= 0 && (isScout || g_nMu >= totalGuards + homeWant + 1)) {
            g_role[u.id] = ROLE_SITE;
            g_gsite[u.id] = (signed char)bestSite;
            guardCnt[bestSite]++;
        } else if (homeCnt < homeWant && g_nMu >= 2) {
            g_role[u.id] = ROLE_HOME;
            homeCnt++;
        } else {
            g_role[u.id] = ROLE_ARMY;
            armyCnt++;
        }
    }
    for (int si = 0; si < ns; ++si) {
        int want = wantGuards[si];
        while (guardCnt[si] < want && armyCnt > 1) {
            int bestU = -1;
            int bestD = INF;
            for (int i = 0; i < g_nMu; ++i) {
                const MyUInfo& u = g_mu[i];
                if (u.id < 0 || u.id >= 32768) continue;
                if (u.kind == Medic) continue;
                if (g_role[u.id] != ROLE_ARMY) continue;
                int d = distance(u.pos, o.sites[si].pos);
                if (d < bestD) { bestD = d; bestU = i; }
            }
            if (bestU < 0) break;
            int id = g_mu[bestU].id;
            g_role[id] = ROLE_SITE;
            g_gsite[id] = (signed char)si;
            guardCnt[si]++;
            armyCnt--;
        }
        if (guardCnt[si] > wantGuards[si] && guardCnt[si] > 1 && !enemyNearSite[si]) {
            int farU = -1;
            int farD = -1;
            for (int i = 0; i < g_nMu; ++i) {
                const MyUInfo& u = g_mu[i];
                if (u.id < 0 || u.id >= 32768) continue;
                if (g_role[u.id] != ROLE_SITE || g_gsite[u.id] != si) continue;
                int d = distance(u.pos, o.sites[si].pos);
                if (d > farD) { farD = d; farU = i; }
            }
            if (farU >= 0) {
                g_role[g_mu[farU].id] = ROLE_ARMY;
                guardCnt[si]--;
                armyCnt++;
            }
        }
    }
    if (homeCnt < homeWant && armyCnt > 3) {
        int bestU = -1;
        int bestD = INF;
        for (int i = 0; i < g_nMu; ++i) {
            const MyUInfo& u = g_mu[i];
            if (u.id < 0 || u.id >= 32768) continue;
            if (g_role[u.id] != ROLE_ARMY) continue;
            int d = distance(u.pos, myBase);
            if (d < bestD) { bestD = d; bestU = i; }
        }
        if (bestU >= 0) {
            int id = g_mu[bestU].id;
            g_role[id] = ROLE_HOME;
            homeCnt++;
            armyCnt--;
        }
    }
    int sitePosts[8];
    for (int si = 0; si < 8; ++si) sitePosts[si] = myBase;
    for (int si = 0; si < ns; ++si) sitePosts[si] = sitePost(o, si, myBase);

    int targetTeam = -1;
    int targetBase = -1;
    int bestTD = INF;
    for (int i = 0; i < (int)o.bases.size() && i < (int)o.alive.size(); ++i) {
        if (i == me || !o.alive[i]) continue;
        int d = distance(myBase, o.bases[i]);
        if (d < bestTD) {
            bestTD = d;
            targetTeam = i;
            targetBase = o.bases[i];
        }
    }
    int baseThreat = 0;
    for (int i = 0; i < g_nEu; ++i) {
        if (distance(g_eu[i].pos, myBase) <= 12) baseThreat++;
    }
    bool recallArmy = false;
    if (baseThreat >= 2) recallArmy = true;
    if (baseThreat >= 1 && ownBaseHp * 4 < maxBaseHp * 3) recallArmy = true;
    int attackThresh;
    if (o.age == 1) {
        attackThresh = 999;
    } else if (aliveTeams >= 3) {
        attackThresh = (o.age == 2) ? 24 : 26;
        if (o.round > 450) attackThresh = 20;
        if (o.round > 650) attackThresh = 16;
        if (o.round > 800) attackThresh = 12;
        if (o.round > 900) attackThresh = 9;
    } else {
        attackThresh = 18;
        if (o.round > 420) attackThresh = 15;
        if (o.round > 600) attackThresh = 12;
        if (o.round > 760) attackThresh = 9;
        if (o.round > 900) attackThresh = 6;
    }
    int mySites = 0;
    int maxOtherSites = 0;
    int otherSiteCnt[8];
    for (int i = 0; i < 8; ++i) otherSiteCnt[i] = 0;
    for (int si = 0; si < ns; ++si) {
        int own = o.sites[si].owner;
        if (own == me) mySites++;
        else if (own >= 0 && own < 8) otherSiteCnt[own]++;
    }
    for (int i = 0; i < 8; ++i) {
        if (i != me && otherSiteCnt[i] > maxOtherSites) maxOtherSites = otherSiteCnt[i];
    }
    bool shrineBehind = (o.round >= 500 && mySites < maxOtherSites);
    bool armyAttacking = (armyCnt >= attackThresh && !recallArmy && !shrineBehind && targetTeam >= 0);

    int rallyPos = nearestFreeCell(myBase);
    bool rallyIsSite = false;
    if (ns > 0 && !armyAttacking && !recallArmy) {
        int bestSite = -1;
        int bestSc = INF;
        for (int si = 0; si < ns; ++si) {
            int sc = 0;
            int own = o.sites[si].owner;
            if (own == me && enemyNearSite[si]) sc = 0;
            else if (own < 0) sc = 20;
            else if (own >= 0 && own != me) sc = 30;
            else if (enemyNearSite[si]) sc = 15;
            else sc = 100;
            sc += distance(o.sites[si].pos, myBase);
            if (sc < bestSc) { bestSc = sc; bestSite = si; }
        }
        if (bestSite >= 0) {
            rallyPos = sitePosts[bestSite];
            rallyIsSite = true;
        }
    } else {
        int bestSc = INF;
        for (int p = 0; p < 2500; ++p) {
            if (g_blk[p]) continue;
            int d = distance(p, myBase);
            if (d < 2 || d > 4) continue;
            int sc = d * 20 + ((targetBase >= 0) ? distance(p, targetBase) : 0) + terrainCost(o.tiles[p]) * 2;
            if (sc < bestSc) { bestSc = sc; rallyPos = p; }
        }
    }
    int homePost = nearestFreeCell(myBase);
    int armyGoalPos = -1;
    if (armyAttacking && targetBase >= 0) armyGoalPos = targetBase;
    else if (rallyIsSite && !recallArmy) armyGoalPos = rallyPos;
    int armyRefDist = -1;
    if (armyGoalPos >= 0) {
        int dl[700];
        int dn = 0;
        for (int i = 0; i < g_nMu && dn < 700; ++i) {
            if (roleOf(g_mu[i].id) != ROLE_ARMY) continue;
            dl[dn++] = distance(g_mu[i].pos, armyGoalPos);
        }
        if (dn > 0) {
            std::sort(dl, dl + dn);
            armyRefDist = dl[dn / 3];
        }
    }

    std::vector<PendingBuild> pend;
    pend.reserve(8);
    int money = o.money;
    bool upgrading = (o.upgrade != 0 || o.left != 0);
    int majorKind = 0, majorCost = 0, majorTech = -1;
    if (!upgrading) {
        if (o.age == 1) {
            majorKind = 1; majorCost = 280;
        } else if (o.age == 2) {
            if (nCastle == 0) { majorKind = 2; majorCost = 260; }
            else if (nCastleDone >= 1) { majorKind = 3; majorCost = 520; }
        } else if (o.age >= 3) {
            if (nAcademy == 0) { majorKind = 4; majorCost = 180; }
            else if (nAcademyDone >= 1 && o.research < 0) {
                majorTech = chooseNextTech(o, nCollector);
                if (majorTech >= 0) { majorKind = 5; majorCost = tech_price(majorTech); }
            }
        }
    }
    bool majorActive = false;
    int armyPotential = o.pop;
    if (majorKind == 1) {
        majorActive = (nBarracks >= 1 && (nCollector >= 2 || o.round >= 60) &&
                       (armyPotential >= 5 || o.round >= 70) && o.round >= 12);
    } else if (majorKind == 2) {
        majorActive = (nBarracks >= 2 && (nCollector >= 3 || o.round >= 140) &&
                       (armyPotential >= 8 || (armyPotential >= 6 && o.round >= 150)));
    } else if (majorKind == 3) {
        majorActive = ((nCollector >= 3 || o.round >= 200) &&
                       (armyPotential >= 8 || o.round >= 240));
    } else if (majorKind == 4 || majorKind == 5) {
        majorActive = true;
    }
    if (majorActive && money >= majorCost) {
        if (majorKind == 1 || majorKind == 3) {
            c.upgrade();
            money -= majorCost;
            upgrading = true;
            majorActive = false;
        } else if (majorKind == 2) {
            int pos = findBuildSpot(o, Castle, myBase, -1, pend);
            if (pos >= 0) {
                c.build(Castle, pos);
                pend.push_back({Castle, pos, -1});
                money -= prices[Castle];
                nCastle++;
                majorActive = false;
            }
        } else if (majorKind == 4) {
            int pos = findBuildSpot(o, Academy, myBase, -1, pend);
            if (pos >= 0) {
                c.build(Academy, pos);
                pend.push_back({Academy, pos, -1});
                money -= prices[Academy];
                nAcademy++;
                majorActive = false;
            }
        } else if (majorKind == 5 && majorTech >= 0 && o.research < 0) {
            if (o.can_research(majorTech)) {
                c.research(majorTech);
                money -= majorCost;
                majorActive = false;
            }
        }
    }

    if (!majorActive) {
        if (nBarracks == 0 && money >= prices[Barracks]) {
            int pos = findBuildSpot(o, Barracks, myBase, -1, pend);
            if (pos >= 0) {
                c.build(Barracks, pos);
                pend.push_back({Barracks, pos, -1});
                money -= prices[Barracks];
                nBarracks++;
                nBarracksDone++;
            }
        }
        int colTarget = (o.age == 1) ? ((upgrading || o.round > 70) ? 3 : 2) : ((o.age == 2) ? 5 : 8);
        if (o.round > 350) colTarget += 2;
        bool noColSpot = false;
        if (o.round >= g_colFailUntil) {
            while (nCollector < colTarget && money >= prices[Collector]) {
                int ore = -1;
                int spot = findCollectorSpot(o, myBase, pend, &ore);
                if (spot < 0) {
                    noColSpot = true;
                    break;
                }
                c.build(Collector, spot, ore);
                pend.push_back({Collector, spot, ore});
                money -= prices[Collector];
                nCollector++;
            }
        }
        if (noColSpot && nBeaconBuilding == 0 && nBeacon < 4 && nCollector >= 2 &&
            o.round >= 35 && money >= 120 && o.round >= g_buildFailUntil[Beacon]) {
            int targetOre = -1;
            int bestOreSc = INF;
            for (const Ore& m : o.ores) {
                if (m.left == 0 || m.owner >= 0 || !valid(m.pos)) continue;
                if (g_oreUsed[m.pos]) continue;
                if (distance(m.pos, myBase) > 24) continue;
                bool hasLand = false;
                for (int q : neighbors(m.pos)) {
                    if (valid(q) && (o.tiles[q] == '.' || o.tiles[q] == '^')) { hasLand = true; break; }
                }
                if (!hasLand) continue;
                int sc = distance(m.pos, myBase) * 10;
                if (o.tiles[m.pos] == '*') sc -= 100;
                if (sc < bestOreSc) { bestOreSc = sc; targetOre = m.pos; }
            }
            if (targetOre >= 0) {
                int pos = findBuildSpot(o, Beacon, myBase, targetOre, pend);
                if (pos >= 0) {
                    c.build(Beacon, pos);
                    pend.push_back({Beacon, pos, -1});
                    money -= prices[Beacon];
                    nBeacon++;
                    nBeaconBuilding++;
                    g_colFailUntil = o.round + 5;
                } else {
                    g_buildFailUntil[Beacon] = o.round + 25;
                    g_colFailUntil = o.round + 15;
                }
            } else {
                g_colFailUntil = o.round + 25;
            }
        } else if (noColSpot) {
            g_colFailUntil = o.round + 12;
        }
        int desiredBarracks;
        if (o.age == 1) desiredBarracks = (nCollector >= 2 || o.round > 12) ? 2 : 1;
        else if (o.age == 2) desiredBarracks = 3;
        else desiredBarracks = 5;
        if (o.age >= 3 && o.pop >= o.cap - 4 && nBarracks < 9) desiredBarracks = std::max(desiredBarracks, nBarracks + 1);
        if (o.round > 350 && o.age >= 3) desiredBarracks = std::max(desiredBarracks, 7);
        if (o.round >= g_buildFailUntil[Barracks] || nBarracks < 2) {
            while (nBarracks < desiredBarracks && money >= prices[Barracks]) {
                int pos = findBuildSpot(o, Barracks, myBase, -1, pend);
                if (pos < 0) {
                    g_buildFailUntil[Barracks] = o.round + 15;
                    break;
                }
                c.build(Barracks, pos);
                pend.push_back({Barracks, pos, -1});
                money -= prices[Barracks];
                nBarracks++;
                nBarracksDone++;
            }
        }
        if (nWorkshop == 0 && nBarracks >= 2 && (o.age >= 2 || o.round > 55) &&
            money >= prices[Workshop] && o.round >= g_buildFailUntil[Workshop]) {
            int pos = findBuildSpot(o, Workshop, myBase, -1, pend);
            if (pos >= 0) {
                c.build(Workshop, pos);
                pend.push_back({Workshop, pos, -1});
                money -= prices[Workshop];
                nWorkshop++;
            } else {
                g_buildFailUntil[Workshop] = o.round + 20;
            }
        }
        int desiredTowers = 0;
        if (o.age >= 2) desiredTowers = 1;
        if (aliveTeams >= 3 && o.age >= 2) desiredTowers = 2;
        if (o.age >= 3) desiredTowers = std::max(desiredTowers, 2);
        if (o.round > 350) desiredTowers = std::max(desiredTowers, 3);
        if (baseThreat > 0 && nTower < 3) desiredTowers = std::max(desiredTowers, nTower + 1);
        if (desiredTowers > 3) desiredTowers = 3;
        if (nTower < desiredTowers && money >= prices[Tower] && o.round >= g_buildFailUntil[Tower]) {
            int pos = findBuildSpot(o, Tower, myBase, -1, pend);
            if (pos >= 0) {
                c.build(Tower, pos);
                pend.push_back({Tower, pos, -1});
                money -= prices[Tower];
                nTower++;
            } else {
                g_buildFailUntil[Tower] = o.round + 20;
            }
        }
        if (o.age >= 3 && (o.mask & (1 << Powder)) && nCannon < 1 &&
            money >= prices[Cannon] + 150 && o.round >= 380 && o.round >= g_buildFailUntil[Cannon]) {
            int pos = findBuildSpot(o, Cannon, myBase, -1, pend);
            if (pos >= 0) {
                c.build(Cannon, pos);
                pend.push_back({Cannon, pos, -1});
                money -= prices[Cannon];
                nCannon++;
            } else {
                g_buildFailUntil[Cannon] = o.round + 25;
            }
        }
        int desiredArmy = 7;
        if (o.age == 1) {
            desiredArmy = (o.round > 60) ? 8 : 7;
        } else if (o.age == 2) {
            if (nCastle >= 1) desiredArmy = (aliveTeams >= 3) ? 24 : 18;
            else desiredArmy = 12;
        } else {
            desiredArmy = (aliveTeams >= 3) ? 32 : 26;
        }
        if (o.round > 300) desiredArmy += 4;
        if (aliveTeams >= 3 && o.round > 500) desiredArmy = std::max(desiredArmy, 34);
        if (o.age >= 3 && majorKind == 0 && (o.mask & 7) == 7) desiredArmy = o.cap - 1;
        if (o.age >= 3 && majorKind == 0 && nAcademyDone >= 1 && money > 300) desiredArmy = o.cap - 1;
        if (desiredArmy > o.cap) desiredArmy = o.cap;
        if (desiredArmy < 1) desiredArmy = 1;
        int potential = o.pop;
        if (potential < desiredArmy) {
            int kcTemp[21];
            for (int i = 0; i < 21; ++i) kcTemp[i] = kc[i];
            int nQueued = 0;
            for (const Building& b : o.buildings) {
                if (b.team != me || b.left != 0 || b.hp <= 0) continue;
                if (b.kind != Barracks && b.kind != Castle) continue;
                if (potential >= desiredArmy) break;
                int qlim = 2;
                if (o.age >= 3 && desiredArmy >= o.cap - 1) qlim = 5;
                int qcur = b.queue;
                if (qcur >= qlim) continue;
                while (qcur < qlim && potential < desiredArmy && money >= prices[Spear]) {
                    int kind = chooseUnitKind(o, kcTemp, g_nMu + nQueued, nQueued);
                    int trebWant = (o.round > 400) ? 2 : 1;
                    if (o.age >= 3 && o.unlocked(Trebuchet) && kcTemp[Trebuchet] < trebWant &&
                        money >= prices[Trebuchet] + 150 && o.round > 120 && desiredArmy >= 10) {
                        kind = Trebuchet;
                    }
                    int price = prices[kind];
                    if (money < price) break;
                    int wt = weight(kind);
                    if (potential + wt > o.cap) break;
                    c.train(b.id, kind);
                    money -= price;
                    potential += wt;
                    qcur++;
                    nQueued++;
                    kcTemp[kind]++;
                }
            }
        }
    }

    for (int i = 0; i < g_nMu; ++i) g_claim[g_mu[i].pos] = 1;

    auto issueMove = [&](const MyUInfo& uu, int p1, int p2, int n) {
        if (n >= 2 && p2 >= 0) {
            c.step(uu.id, p1, p2);
            g_claim[p1] = 1;
            g_claim[p2] = 1;
        } else if (n >= 1 && p1 >= 0) {
            c.step(uu.id, p1);
            g_claim[p1] = 1;
        }
    };
    auto adjustCohesion = [&](const MyUInfo& uu, int role, int n) {
        if (armyGoalPos < 0 || role != ROLE_ARMY || n <= 0) return n;
        if (!fast(uu.kind)) return n;
        int dme = distance(uu.pos, armyGoalPos);
        if (armyRefDist >= 0 && dme < armyRefDist - 4) return 0;
        if (n == 2 && armyRefDist >= 0 && dme < armyRefDist) return 1;
        return n;
    };

    for (int mi = 0; mi < g_nMu; ++mi) {
        MyUInfo u = g_mu[mi];
        if (!valid(u.pos)) continue;
        int role = roleOf(u.id);
        int roleSite = siteOf(u.id);
        int siteA = myBase;
        if (role == ROLE_SITE && roleSite >= 0 && roleSite < ns) siteA = o.sites[roleSite].pos;

        if (u.kind == Medic) {
            bool healHere = false;
            int nearAlly = -1;
            int bestD = INF;
            for (int j = 0; j < g_nMu; ++j) {
                if (j == mi) continue;
                const MyUInfo& a = g_mu[j];
                int mh = veteranStat(a.kind, health[a.kind], o.mask);
                int d = distance(u.pos, a.pos);
                if (a.hp < mh) {
                    if (d <= 2) healHere = true;
                    if (d < bestD) { bestD = d; nearAlly = j; }
                }
            }
            if (healHere) continue;
            int dest = -1;
            if (nearAlly >= 0) dest = g_mu[nearAlly].pos;
            else if (role == ROLE_ARMY && armyAttacking && targetBase >= 0) dest = targetBase;
            else dest = rallyPos;
            if (dest >= 0 && distance(u.pos, dest) > ((nearAlly >= 0) ? 2 : 4)) {
                const int* f = getField(o, dest);
                int p1 = -1, p2 = -1;
                int n = checkPathSteps(o, u.pos, u.kind, dest, f, &p1, &p2);
                issueMove(u, p1, p2, n);
            }
            continue;
        }

        if (isSiege(u.kind)) {
            int maxR = effRange(u.kind, o.mask);
            int req = (u.kind == Trebuchet) ? 2 : 1;
            int targetId = -1;
            int bestSc = -INF;
            for (int k = 0; k < g_nEu; ++k) {
                int d = distance(u.pos, g_eu[k].pos);
                if (d > maxR) continue;
                if (u.kind == Trebuchet && d < 4) continue;
                int sc = (u.kind == Ballista ? 80 : 20) + estimateHit(u.kind, o.mask, g_eu[k].kind, g_eu[k].hp) * 10 - d;
                if (sc > bestSc) { bestSc = sc; targetId = g_eu[k].id; }
            }
            for (int k = 0; k < g_nEb; ++k) {
                int d = distance(u.pos, g_eb[k].pos);
                if (u.kind == Trebuchet) {
                    if (d < 4 || d > maxR) continue;
                } else {
                    if (d - radius(g_eb[k].kind) > maxR) continue;
                }
                int sc = (u.kind == Trebuchet ? 120 : 70) - d;
                if (g_eb[k].kind == Base) sc += 40;
                if (sc > bestSc) { bestSc = sc; targetId = g_eb[k].id; }
            }
            if (targetId >= 0) {
                if (u.stationary >= req && u.ready <= 0) c.attack(u.id, targetId);
                continue;
            }
            int goal = (targetBase >= 0) ? targetBase : myBase;
            if (role == ROLE_HOME) goal = myBase;
            else if (role == ROLE_SITE && roleSite >= 0 && roleSite < ns) goal = o.sites[roleSite].pos;
            else if (armyAttacking && targetBase >= 0) goal = targetBase;
            int gd = distance(u.pos, goal);
            if (armyAttacking && targetBase >= 0 && gd <= maxR - 1) continue;
            if (role == ROLE_HOME && distance(u.pos, myBase) <= 4) continue;
            if (role == ROLE_SITE && distance(u.pos, siteA) <= 2) continue;
            const int* f = getField(o, goal);
            int p1 = -1, p2 = -1;
            int n = checkPathSteps(o, u.pos, u.kind, goal, f, &p1, &p2);
            issueMove(u, p1, p2, n);
            continue;
        }

        int effR = effRange(u.kind, o.mask);
        int anchor = myBase;
        if (role == ROLE_SITE && roleSite >= 0 && roleSite < ns) anchor = o.sites[roleSite].pos;
        else if (role == ROLE_ARMY) anchor = (armyAttacking && targetBase >= 0) ? targetBase : rallyPos;

        int ei = chooseEnemyUnitTarget(o, u, anchor, role, armyAttacking, siteA);
        if (ei >= 0) {
            const EnUInfo& e = g_eu[ei];
            int d = distance(u.pos, e.pos);
            if (d <= effR) {
                continue;
            }
            if (u.kind == Knight) {
                int p1 = pickGreedy(o, u.pos, u.pos, e.pos);
                if (p1 >= 0) {
                    if (distance(p1, e.pos) == 1) {
                        if (u.ready <= 0) {
                            c.step_attack(u.id, p1, e.id);
                            g_claim[p1] = 1;
                        } else {
                            c.step(u.id, p1);
                            g_claim[p1] = 1;
                        }
                        continue;
                    }
                    int p2 = pickGreedy(o, p1, u.pos, e.pos);
                    if (p2 >= 0 && distance(p2, e.pos) == 1) {
                        if (u.ready <= 0) {
                            c.step_attack(u.id, p1, e.id, p2);
                            g_claim[p1] = 1;
                            g_claim[p2] = 1;
                        } else {
                            c.step(u.id, p1, p2);
                            g_claim[p1] = 1;
                            g_claim[p2] = 1;
                        }
                        continue;
                    }
                }
            } else if (u.kind == Rider) {
                int p1 = pickGreedy(o, u.pos, u.pos, e.pos);
                if (p1 >= 0 && distance(p1, e.pos) <= effR) {
                    if (u.ready <= 0) {
                        c.step_attack(u.id, p1, e.id);
                        g_claim[p1] = 1;
                        continue;
                    }
                }
            }
            int p1 = -1, p2 = -1;
            int n = checkGreedySteps(o, u.pos, u.kind, u.pos, e.pos, &p1, &p2);
            if (n == 0) {
                const int* f = getField(o, e.pos);
                n = checkPathSteps(o, u.pos, u.kind, e.pos, f, &p1, &p2);
            }
            issueMove(u, p1, p2, n);
            continue;
        }

        int ebIdx = -1;
        int bestSc = INF;
        for (int k = 0; k < g_nEb; ++k) {
            bool rel = false;
            int sc = INF;
            if (role == ROLE_ARMY && armyAttacking && targetBase >= 0) {
                int dGoal = distance(g_eb[k].pos, targetBase);
                if (g_eb[k].team == targetTeam && g_eb[k].kind == Base) {
                    rel = true;
                    sc = dGoal;
                } else if (dGoal <= 9) {
                    rel = true;
                    sc = 100 + dGoal;
                }
            } else if (role == ROLE_HOME) {
                int dBase = distance(g_eb[k].pos, myBase);
                if (dBase <= 10) { rel = true; sc = dBase; }
            } else if (role == ROLE_SITE && roleSite >= 0 && roleSite < ns) {
                int dSite = distance(g_eb[k].pos, o.sites[roleSite].pos);
                if (dSite <= 7) { rel = true; sc = dSite; }
            }
            if (rel && sc < bestSc) { bestSc = sc; ebIdx = k; }
        }
        if (ebIdx >= 0) {
            const EnBInfo& b = g_eb[ebIdx];
            int d = distance(u.pos, b.pos);
            int br = radius(b.kind);
            if (d <= effR + br) {
                if (u.ready <= 0) c.attack(u.id, b.id);
                continue;
            }
            const int* f = getField(o, b.pos);
            int p1 = -1, p2 = -1;
            int n = checkPathSteps(o, u.pos, u.kind, b.pos, f, &p1, &p2);
            n = adjustCohesion(u, role, n);
            issueMove(u, p1, p2, n);
            continue;
        }

        int dest = -1;
        if (role == ROLE_HOME) {
            if (distance(u.pos, myBase) > 4) dest = homePost;
        } else if (role == ROLE_SITE && roleSite >= 0 && roleSite < ns) {
            int d = distance(u.pos, o.sites[roleSite].pos);
            if (o.sites[roleSite].second >= 0) d = std::min(d, distance(u.pos, o.sites[roleSite].second));
            if (d > 2) dest = sitePosts[roleSite];
        } else if (role == ROLE_ARMY) {
            if (armyAttacking && targetBase >= 0) dest = targetBase;
            else if (distance(u.pos, rallyPos) > (rallyIsSite ? 2 : 4)) dest = rallyPos;
        }
        if (dest >= 0) {
            const int* f = getField(o, dest);
            int p1 = -1, p2 = -1;
            int n = checkPathSteps(o, u.pos, u.kind, dest, f, &p1, &p2);
            n = adjustCohesion(u, role, n);
            issueMove(u, p1, p2, n);
        }
    }

    c.think("m" + std::to_string(o.money) + "u" + std::to_string(g_nMu) +
            "a" + std::to_string(armyCnt) + "e" + std::to_string(g_nEu));
}
