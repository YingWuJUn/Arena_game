#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <vector>
#include <string>
#include <cstdint>
#include <cmath>

using namespace arena;

struct Brain {
    int round = -1;
    int myBase = 2500;
    int badPos[2500];
    int badOre[2500];
    int lastBuildIdx = -1;
    int lastBuildPos = -1;
    int lastBuildOre = -1;
    int lastBuildRound = -1;
    int siteOrder[3] = {0,1,2};
    int nSites = 0;
    int targetBaseTeam = -1;
    int targetBasePos = -1;
    int block[2500];
    int fDef[2500];
    int fDefArt[2500];
    int fDefTreb[2500];
    int fSite[3][2500];
    int fSiteThreat[3][2500];
    int fSiteArt[3][2500];
    int fSiteTreb[3][2500];
    int fOff[2500];
    int fOffArt[2500];
    int fOffTreb[2500];
    int fOffUnit[2500];
    int fOffUnitArt[2500];
    int fOffUnitTreb[2500];
    int fMedic[2500];
    int fHome[2500];
    int attackMode = 0;
    int trainCredit = 0;
};
static Brain B;

static inline bool isLand(char t) { return t == '.' || t == '^'; }
static inline int maxHpOf(int kind, int mask) {
    return veteranStat(kind, health[kind], mask);
}
static inline int effRangeOf(int kind, int mask) {
    if (kind == Trebuchet) return ranges[Trebuchet];
    if (kind == Ballista) return ranges[Ballista];
    int r = ranges[kind];
    if ((mask & (1 << Powder)) && (kind == Archer || kind == Rider || kind == Gunner)) r += 1;
    return r;
}
static inline int effPower(int kind, int mask) { return combatPower(kind, mask); }
static inline bool isCombat(int kind) { return kind >= Spear && kind <= Trebuchet && kind != Medic; }

static void resetBrain() {
    B.round = -1;
    B.myBase = 2500;
    for (int i = 0; i < 2500; i++) {
        B.badPos[i] = -1000;
        B.badOre[i] = -1000;
        B.block[i] = 0;
    }
    B.lastBuildIdx = -1;
    B.lastBuildPos = -1;
    B.lastBuildOre = -1;
    B.lastBuildRound = -1;
    B.targetBaseTeam = -1;
    B.targetBasePos = -1;
    B.attackMode = 0;
    B.trainCredit = 0;
}

static void buildBlock(const Obs& o) {
    for (int p = 0; p < 2500; p++) {
        bool ok = walkableTerrain(o.tiles[p]);
        if (ok) {
            for (int i = 0; i < (int)o.bases.size(); i++) {
                if (i < (int)o.alive.size() && o.alive[i] && distance(o.bases[i], p) <= 1) { ok = false; break; }
            }
        }
        if (ok) {
            for (const auto& b : o.buildings) {
                if (distance(b.pos, p) <= radius(b.kind)) { ok = false; break; }
            }
        }
        B.block[p] = ok ? 0 : 1;
    }
}

static void bfsSeedsRaw(int* dist, const int* seeds, int ns) {
    for (int i = 0; i < 2500; i++) dist[i] = -1;
    int q[2500];
    int qh = 0, qt = 0;
    for (int i = 0; i < ns; i++) {
        int s = seeds[i];
        if (!valid(s) || B.block[s]) continue;
        if (dist[s] == -1) { dist[s] = 0; q[qt++] = s; }
    }
    while (qh < qt) {
        int u = q[qh++];
        int nd = dist[u] + 1;
        for (int v : neighbors(u)) {
            if (dist[v] == -1 && !B.block[v]) {
                dist[v] = nd;
                q[qt++] = v;
            }
        }
    }
}

static void bfsRadius(int* dist, int center, int rmin, int rmax) {
    int seeds[2500];
    int ns = 0;
    int r = rmax + 2;
    int cx = center % 50, cy = center / 50;
    int y0 = std::max(0, cy - r), y1 = std::min(49, cy + r);
    int x0 = std::max(0, cx - r - 5), x1 = std::min(49, cx + r + 5);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            int p = y * 50 + x;
            int d = distance(center, p);
            if (d >= rmin && d <= rmax && !B.block[p]) seeds[ns++] = p;
        }
    }
    bfsSeedsRaw(dist, seeds, ns);
}

static bool bfsApproach(int* dist, int center, int nearR, int farR) {
    for (int R = nearR; R <= farR; R++) {
        int seeds[2500];
        int ns = 0;
        int cx = center % 50, cy = center / 50;
        int y0 = std::max(0, cy - R), y1 = std::min(49, cy + R);
        int x0 = std::max(0, cx - R - 5), x1 = std::min(49, cx + R + 5);
        for (int y = y0; y <= y1; y++) {
            for (int x = x0; x <= x1; x++) {
                int p = y * 50 + x;
                int d = distance(center, p);
                if (d <= R && !B.block[p]) seeds[ns++] = p;
            }
        }
        if (ns > 0) { bfsSeedsRaw(dist, seeds, ns); return true; }
    }
    bfsSeedsRaw(dist, nullptr, 0);
    return false;
}

static bool siteInZone(const Site& s, int p) {
    if (distance(s.pos, p) <= 2) return true;
    if (s.second >= 0 && distance(s.second, p) <= 2) return true;
    return false;
}

static void bfsSite(int* dist, const Site& s) {
    int seeds[2500];
    int ns = 0;
    int cx = s.pos % 50, cy = s.pos / 50;
    int y0 = std::max(0, cy - 4), y1 = std::min(49, cy + 4);
    int x0 = std::max(0, cx - 6), x1 = std::min(49, cx + 6);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            int p = y * 50 + x;
            if (siteInZone(s, p) && !B.block[p]) seeds[ns++] = p;
        }
    }
    if (s.second >= 0) {
        int sx = s.second % 50, sy = s.second / 50;
        int ya = std::max(0, sy - 4), yb = std::min(49, sy + 4);
        int xa = std::max(0, sx - 6), xb = std::min(49, sx + 6);
        for (int y = ya; y <= yb; y++) {
            for (int x = xa; x <= xb; x++) {
                int p = y * 50 + x;
                if (siteInZone(s, p) && !B.block[p]) seeds[ns++] = p;
            }
        }
    }
    bfsSeedsRaw(dist, seeds, ns);
}

static bool canBuildLoose(const Obs& o, int k, int p, int ore) {
    if (k <= Base || !o.unlocked(k) || !valid(p) || o.money < prices[k]) return false;
    const int r = radius(k);
    auto land = [&](int i) { return isLand(o.tiles[i]); };
    if (!land(p)) return false;
    if (r) {
        const auto& ns = neighbors(p);
        if (ns.size() != 6) return false;
        for (int v : ns) if (!land(v)) return false;
    }
    for (const auto& s : o.sites) {
        if (distance(p, s.pos) <= 1 + r) return false;
        if (s.second >= 0 && distance(p, s.second) <= 1 + r) return false;
    }
    if (k == Collector) {
        if (!valid(ore) || distance(p, ore) != 1) return false;
        bool freeOre = false;
        for (const auto& m : o.ores) if (m.pos == ore && m.left != 0 && m.owner < 0) freeOre = true;
        if (!freeOre) return false;
    } else if (ore != -1) return false;
    for (const auto& u : o.units) {
        if (u.team != o.me && distance(p, u.pos) <= r) return false;
    }
    bool inRange = false;
    for (const auto& b : o.buildings) {
        const int gap = distance(p, b.pos) - r - radius(b.kind);
        if (gap <= int(r || radius(b.kind)) || (k == Collector && ore == b.ore)) return false;
        if (b.team != o.me) {
            if (gap <= (b.kind == Wall ? 3 : 9)) return false;
        } else if (!b.left && extends(b.kind) && gap <= 5) {
            inRange = true;
        }
    }
    return inRange;
}

static bool findGenericSite(const Obs& o, int kind, int& outPos, int basePos) {
    int best = -1;
    int bestLoose = -1;
    int bestScore = 1000000000;
    int bestLooseScore = 1000000000;
    int r = radius(kind);
    for (int p = 0; p < 2500; p++) {
        if (B.badPos[p] > B.round) continue;
        if (!isLand(o.tiles[p])) continue;
        if (r) {
            const auto& ns = neighbors(p);
            if (ns.size() != 6) continue;
            bool allLand = true;
            for (int v : ns) if (!isLand(o.tiles[v])) { allLand = false; break; }
            if (!allLand) continue;
        }
        int d = distance(basePos, p);
        if (d > 16) continue;
        int score = 0;
        if (kind == Barracks) {
            score = std::abs(d - 5) * 6 + d;
        } else if (kind == Castle) {
            score = std::abs(d - 6) * 6 + d;
        } else if (kind == Academy) {
            score = std::abs(d - 7) * 6 + d;
        } else if (kind == Workshop) {
            int nearB = 100;
            for (const auto& b : o.buildings) {
                if (b.team == o.me && (b.kind == Barracks || b.kind == Castle)) {
                    nearB = std::min(nearB, distance(p, b.pos));
                }
            }
            score = std::abs(d - 4) * 8 + d + std::max(0, nearB - 4) * 12;
        } else if (kind == Tower || kind == Cannon) {
            score = std::abs(d - 4) * 8 + d;
        } else {
            score = d;
        }
        if (score < bestScore) {
            if (o.can_build(kind, p)) {
                bestScore = score;
                best = p;
            }
        }
        if (score < bestLooseScore) {
            if (canBuildLoose(o, kind, p, -1)) {
                bestLooseScore = score;
                bestLoose = p;
            }
        }
    }
    int res = (best >= 0) ? best : bestLoose;
    if (res < 0) return false;
    outPos = res;
    return true;
}

static bool canPlaceCollectorFast(const Obs& o, int p, int ore) {
    if (!valid(p) || !o.unlocked(Collector) || o.money < prices[Collector]) return false;
    if (!isLand(o.tiles[p])) return false;
    if (distance(p, ore) != 1) return false;
    for (const auto& s : o.sites) {
        if (distance(p, s.pos) <= 1) return false;
        if (s.second >= 0 && distance(p, s.second) <= 1) return false;
    }
    for (const auto& u : o.units) {
        if (u.team != o.me && u.pos == p) return false;
    }
    bool inRange = false;
    for (const auto& b : o.buildings) {
        const int gap = distance(p, b.pos) - radius(b.kind);
        if (gap <= int(radius(b.kind)) || ore == b.ore) return false;
        if (b.team != o.me) {
            if (gap <= (b.kind == Wall ? 3 : 9)) return false;
        } else if (!b.left && extends(b.kind) && gap <= 5) {
            inRange = true;
        }
    }
    return inRange;
}

static bool findCollectorSite(const Obs& o, int& outPos, int& outOre, int basePos, int wantCount) {
    int bestPos = -1, bestOre = -1;
    int bestScore = 1000000000;
    for (const auto& ore : o.ores) {
        if (ore.left == 0) continue;
        if (ore.owner >= 0) continue;
        if (B.badOre[ore.pos] > B.round) continue;
        bool already = false;
        for (const auto& b : o.buildings) {
            if (b.team == o.me && b.kind == Collector && b.ore == ore.pos) { already = true; break; }
        }
        if (already) continue;
        int od = distance(basePos, ore.pos);
        for (int p : neighbors(ore.pos)) {
            if (B.badPos[p] > B.round) continue;
            if (!isLand(o.tiles[p])) continue;
            int ownerPen = (ore.owner == -1) ? 0 : 30;
            int pd = distance(basePos, p);
            int score = od * 20 + pd * 3 + ownerPen;
            if (score < bestScore && canPlaceCollectorFast(o, p, ore.pos)) {
                bestScore = score;
                bestPos = p;
                bestOre = ore.pos;
            }
        }
    }
    if (bestPos < 0) return false;
    outPos = bestPos;
    outOre = bestOre;
    return true;
}

static bool findBuildSite(const Obs& o, int kind, int basePos, int& outPos, int& outOre) {
    outOre = -1;
    if (kind == Collector) return findCollectorSite(o, outPos, outOre, basePos, 0);
    return findGenericSite(o, kind, outPos, basePos);
}

static int gOcc[2500];
static int gRes[2500];

static int nearestEnemyUnitId(const Obs& o, int pos, int maxDist) {
    int best = -1;
    int bd = maxDist + 1;
    for (const auto& e : o.units) {
        if (e.team == o.me) continue;
        int d = distance(pos, e.pos);
        if (d < bd) { bd = d; best = e.id; }
    }
    return best;
}

static int nearestEnemyUnitToSite(const Obs& o, const Site& s, int maxDist) {
    int best = -1;
    int bd = maxDist + 1;
    for (const auto& e : o.units) {
        if (e.team == o.me) continue;
        int d = distance(s.pos, e.pos);
        if (s.second >= 0) d = std::min(d, distance(s.second, e.pos));
        if (d < bd) { bd = d; best = e.id; }
    }
    return best;
}

static const Unit* unitById(const Obs& o, int id) {
    for (const auto& u : o.units) if (u.id == id) return &u;
    return nullptr;
}

static const Building* buildingById(const Obs& o, int id) {
    for (const auto& b : o.buildings) if (b.id == id) return &b;
    return nullptr;
}

static int visibleBaseId(const Obs& o, int team, int pos) {
    int best = -1;
    for (const auto& b : o.buildings) {
        if (b.team == team && b.kind == Base && b.pos == pos) { best = b.id; break; }
    }
    if (best < 0) {
        for (const auto& b : o.buildings) {
            if (b.team == team && b.kind == Base) { best = b.id; break; }
        }
    }
    return best;
}

static int pickUnitTarget(const Obs& o, const Unit& u, int mask, int focusId) {
    int range = effRangeOf(u.kind, mask);
    if (range <= 0) return -1;
    int best = -1;
    int bestScore = 1000000000;
    int power = effPower(u.kind, mask);
    for (const auto& e : o.units) {
        if (e.team == o.me) continue;
        int d = distance(u.pos, e.pos);
        if (d > range) continue;
        if (u.kind == Trebuchet && d < 4) continue;
        int score = e.hp * 10 + d;
        if (e.id == focusId) score -= 100000;
        if (counterDamage(u.kind, e.kind, power) > power) score -= 320;
        if (e.kind == Medic) score -= 180;
        if (e.kind == Trebuchet || e.kind == Ballista) score -= 70;
        if (score < bestScore) { bestScore = score; best = e.id; }
    }
    return best;
}

static int pickBuildingTarget(const Obs& o, const Unit& u, int mask, int focusBuildingId) {
    int range = effRangeOf(u.kind, mask);
    if (range <= 0) return -1;
    int best = -1;
    long long bestScore = 1000000000000LL;
    for (const auto& b : o.buildings) {
        if (b.team == o.me || b.hp <= 0) continue;
        int d = distance(u.pos, b.pos);
        int maxd = range + radius(b.kind);
        if (d > maxd) continue;
        if (u.kind == Trebuchet && d < 5) continue;
        int pri = 20;
        if (b.kind == Tower || b.kind == Cannon) pri = 100;
        else if (b.kind == Castle) pri = 80;
        else if (b.kind == Barracks) pri = 55;
        else if (b.kind == Academy) pri = 50;
        else if (b.kind == Collector) pri = 40;
        else if (b.kind == Base) pri = 30;
        else if (b.kind == Wall) pri = 10;
        if (b.id == focusBuildingId) pri += 35;
        long long score = -(long long)pri * 100000LL + d * 100LL + b.hp / 20;
        if (score < bestScore) { bestScore = score; best = b.id; }
    }
    return best;
}

static int chooseNextStep(const Unit& u, const int* field, int cur, int goalPos) {
    int best = -1;
    int bf = 1000000000;
    int bd = 1000000000;
    for (int v : neighbors(cur)) {
        if (B.block[v]) continue;
        if (gOcc[v] > 0 || gRes[v] > 0) continue;
        if (field[v] < 0) continue;
        int f = field[v];
        int d = (goalPos >= 0) ? distance(v, goalPos) : 0;
        if (f < bf || (f == bf && d < bd) || (f == bf && d == bd && (best < 0 || v < best))) {
            bf = f; bd = d; best = v;
        }
    }
    if (best < 0) return -1;
    if (field[cur] == 0) return -1;
    if (field[cur] > 0 && bf > field[cur] + 1) return -1;
    return best;
}

static int planPath(const Unit& u, const int* field, int goalPos, bool fast2, int& p1, int& p2) {
    p1 = -1; p2 = -1;
    if (field == nullptr) return 0;
    if (field[u.pos] == 0) return 0;
    int a = chooseNextStep(u, field, u.pos, goalPos);
    if (a < 0) return 0;
    p1 = a;
    gRes[p1]++;
    if (fast2 && field[a] > 0) {
        int b = chooseNextStep(u, field, a, goalPos);
        if (b >= 0 && b != a && b != u.pos) {
            p2 = b;
            gRes[p2]++;
        }
    }
    return (p2 >= 0) ? 2 : 1;
}

static bool chargeTerrainOk(const Obs& o, int p) {
    char t = o.tiles[p];
    return t != '~' && t != 'T';
}

static bool siteHasOwnGuardGoal(const Obs& o, int siteIdx, int uPos) {
    const Site& s = o.sites[siteIdx];
    return siteInZone(s, uPos);
}

static int anchorDist(const Site& s, int p) {
    int d = distance(s.pos, p);
    if (s.second >= 0) d = std::min(d, distance(s.second, p));
    return d;
}

void act(const Obs& o, Commands& c) {
    if (o.round <= 1 || B.round < 0 || o.round < B.round) resetBrain();
    B.round = o.round;

    if (B.lastBuildIdx >= 0) {
        bool bad = false;
        for (int idx : o.failed) if (idx == B.lastBuildIdx) bad = true;
        for (const auto& iss : o.issues) {
            if (iss.index == B.lastBuildIdx && iss.reason != Problem::Superseded && iss.reason != Problem::Stopped) bad = true;
        }
        if (bad) {
            if (B.lastBuildPos >= 0) B.badPos[B.lastBuildPos] = o.round + 5;
            if (B.lastBuildOre >= 0) B.badOre[B.lastBuildOre] = o.round + 4;
        }
        B.lastBuildIdx = -1;
    }

    int basePos = B.myBase;
    for (int i = 0; i < (int)o.bases.size() && i < (int)o.alive.size(); i++) {
        if (i == o.me && o.alive[i]) { basePos = o.bases[i]; break; }
    }
    if (o.me < (int)o.bases.size()) basePos = o.bases[o.me];
    B.myBase = basePos;

    std::vector<int> ownIdx;
    ownIdx.reserve(o.units.size());
    int currentPop = 0;
    for (int i = 0; i < (int)o.units.size(); i++) {
        if (o.units[i].team == o.me) {
            ownIdx.push_back(i);
            currentPop += weight(o.units[i].kind);
        }
    }
    std::sort(ownIdx.begin(), ownIdx.end(), [&](int a, int b) { return o.units[a].id < o.units[b].id; });

    int nBarracks = 0, nBarracksDone = 0, nCollectors = 0, nCollectorsDone = 0;
    int nWorkshop = 0, nWorkshopDone = 0, nCastle = 0, nCastleDone = 0;
    int nAcademy = 0, nAcademyDone = 0, nTower = 0, nCannon = 0;
    for (const auto& b : o.buildings) {
        if (b.team != o.me) continue;
        bool done = (b.left == 0);
        if (b.kind == Barracks) { nBarracks++; if (done) nBarracksDone++; }
        else if (b.kind == Collector) { nCollectors++; if (done) nCollectorsDone++; }
        else if (b.kind == Workshop) { nWorkshop++; if (done) nWorkshopDone++; }
        else if (b.kind == Castle) { nCastle++; if (done) nCastleDone++; }
        else if (b.kind == Academy) { nAcademy++; if (done) nAcademyDone++; }
        else if (b.kind == Tower) nTower++;
        else if (b.kind == Cannon) nCannon++;
    }

    B.nSites = std::min(3, (int)o.sites.size());
    for (int i = 0; i < 3; i++) B.siteOrder[i] = i;
    std::sort(B.siteOrder, B.siteOrder + B.nSites, [&](int a, int b) {
        return anchorDist(o.sites[a], basePos) < anchorDist(o.sites[b], basePos);
    });

    int ownerCnt[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (const auto& st : o.sites) if (st.owner >= 0 && st.owner < 8) ownerCnt[st.owner]++;
    int ownSites = ownerCnt[o.me];
    int maxEnemySites = 0;
    for (int i = 0; i < 8; i++) if (i != o.me) maxEnemySites = std::max(maxEnemySites, ownerCnt[i]);
    bool siteLead = (B.nSites > 0 && ownSites >= 2 && ownSites > maxEnemySites);

    int tbTeam = -1, tbPos = -1, tbDist = 1000000000;
    for (int i = 0; i < (int)o.bases.size() && i < (int)o.alive.size(); i++) {
        if (i == o.me || !o.alive[i]) continue;
        int d = distance(o.bases[i], basePos);
        if (d < tbDist) { tbDist = d; tbTeam = i; tbPos = o.bases[i]; }
    }
    B.targetBaseTeam = tbTeam;
    B.targetBasePos = tbPos;
    int focusBaseId = (tbTeam >= 0) ? visibleBaseId(o, tbTeam, tbPos) : -1;

    int money = o.money;

    std::vector<int> wishes;
    if (o.age == 1) {
        if (nBarracks == 0) wishes.push_back(Barracks);
        if (nBarracks >= 1 && nCollectors >= 2 && o.upgrade == 0) wishes.push_back(-1);
        if (nCollectors < 3) wishes.push_back(Collector);
    } else if (o.age == 2) {
        if (nCastleDone >= 1 && o.upgrade == 0) wishes.push_back(-1);
        if (nCastle == 0) {
            if (nCollectors < 4) wishes.push_back(Collector);
            if (nBarracks < 2) wishes.push_back(Barracks);
            wishes.push_back(Castle);
        }
    } else {
        if (nAcademy == 0) {
            wishes.push_back(Academy);
        } else {
            if (nBarracks < 3 && (o.pop >= o.cap - 2 || money >= 200)) wishes.push_back(Barracks);
            if (nCannon < 2 && (o.mask & (1 << Powder)) && (o.pop >= o.cap - 3 || money >= 260)) wishes.push_back(Cannon);
            if (nCastle < 3 && (o.pop >= o.cap - 4 || money >= 240)) wishes.push_back(Castle);
            if (nTower < 3 && (o.pop >= o.cap - 3 || money >= 300)) wishes.push_back(Tower);
            if (!siteLead) {
                if (nCollectors < 8) wishes.push_back(Collector);
                if (nWorkshop < 2 && money >= 300) wishes.push_back(Workshop);
            }
        }
    }

    int triedMask = 0;
    for (int wish : wishes) {
        if (wish == -1) {
            if (o.upgrade != 0) continue;
            int cost = (o.age == 1) ? 280 : 520;
            bool allowed = (o.age == 1) ? (nBarracks >= 1 && nCollectors >= 2 && money >= cost)
                                        : (o.age == 2 && nCastleDone >= 1 && money >= cost);
            if (allowed) {
                c.upgrade();
                money -= cost;
                break;
            }
            continue;
        }
        if (wish < 0 || wish > Cannon) continue;
        if (triedMask & (1 << wish)) continue;
        triedMask |= (1 << wish);
        if (!o.unlocked(wish)) continue;
        if (money < prices[wish]) continue;
        int p = -1, ore = -1;
        if (findBuildSite(o, wish, basePos, p, ore)) {
            B.lastBuildIdx = (int)c.orders.size();
            B.lastBuildPos = p;
            B.lastBuildOre = ore;
            B.lastBuildRound = o.round;
            c.build(wish, p, ore);
            money -= prices[wish];
            break;
        }
    }

    int techReserve = 0;
    if (o.age == 3 && o.research < 0 && nAcademyDone > 0) {
        int techs[3] = {Mining, Veterans, Powder};
        for (int tech : techs) {
            if (o.mask & (1 << tech)) continue;
            int tp = tech_price(tech);
            if (tp < 0) break;
            techReserve = tp + 20;
            if (money >= tp + 20) {
                c.research(tech);
                money -= tp;
                techReserve = 0;
            }
            break;
        }
    }

    int reserveKeep = 0;
    if (o.age == 1 && o.upgrade == 0) reserveKeep = 280;
    else if (o.age == 2 && o.upgrade == 0) {
        if (nCastleDone == 0) reserveKeep = 260;
        else reserveKeep = 520;
    } else if (o.age == 3) {
        int buildReserve = 0;
        if (nAcademy == 0) buildReserve = 180;
        else if (siteLead) {
            if (nBarracks < 3 && o.pop >= 18) buildReserve = 65;
            else if (nCastle < 3 && o.pop >= 22) buildReserve = 260;
        } else if (nCollectors < 8) buildReserve = 70;
        reserveKeep = buildReserve;
        if (o.research < 0 && nAcademyDone > 0) reserveKeep = std::max(reserveKeep, techReserve);
    }
    int minPop = 3;
    if (o.age == 1) {
        minPop = 3;
    } else if (o.age == 2) {
        if (ownSites < maxEnemySites) minPop = 10;
        else if (ownSites == maxEnemySites) minPop = 10;
        else minPop = 8;
    } else if (o.age >= 3) {
        if (nAcademyDone == 0) minPop = 8;
        else minPop = 22;
    }
    int plannedPop = o.pop;
    int queuedPop = std::max(0, o.pop - currentPop);
    int addedUnits = 0;

    std::vector<int> producers;
    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.left == 0 && (b.kind == Barracks || b.kind == Castle)) {
            if (b.queue < 5) producers.push_back(b.id);
        }
    }
    std::sort(producers.begin(), producers.end(), [&](int a, int b) {
        const Building* ba = buildingById(o, a);
        const Building* bb = buildingById(o, b);
        int ka = (ba && ba->kind == Castle) ? 0 : 1;
        int kb = (bb && bb->kind == Castle) ? 0 : 1;
        if (ka != kb) return ka < kb;
        return a < b;
    });

    int eCnt[21] = {0};
    int eTot = 0;
    for (const auto& eu : o.units) {
        if (eu.team != o.me && eu.kind >= 0 && eu.kind <= Trebuchet) { eCnt[eu.kind]++; eTot++; }
    }
    int trainCyc[12] = {Archer, Spear, Shield, Archer, Shield, Spear, Archer, Shield, Spear, Medic, Archer, Shield};
    if (o.age == 1) {
        if (eTot >= 5 && eCnt[Archer] * 100 >= 40 * eTot) {
            int c[12] = {Shield, Spear, Shield, Archer, Shield, Spear, Archer, Shield, Spear, Shield, Archer, Shield};
            for (int i = 0; i < 12; i++) trainCyc[i] = c[i];
        } else if (eTot >= 5 && eCnt[Spear] * 100 >= 40 * eTot) {
            int c[12] = {Archer, Shield, Archer, Spear, Archer, Shield, Archer, Spear, Shield, Archer, Spear, Medic};
            for (int i = 0; i < 12; i++) trainCyc[i] = c[i];
        }
    } else if (o.age == 2) {
        int c[12] = {Knight, Shield, Spear, Archer, Knight, Shield, Spear, Knight, Shield, Archer, Spear, Shield};
        if (eTot >= 4) {
            bool archDom = eCnt[Archer] * 100 >= 30 * eTot && eCnt[Archer] >= eCnt[Knight];
            bool knDom = eCnt[Knight] * 100 >= 30 * eTot && eCnt[Knight] > eCnt[Archer];
            if (knDom) {
                int a[12] = {Spear, Knight, Spear, Spear, Knight, Spear, Shield, Spear, Knight, Spear, Spear, Knight};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            } else if (archDom) {
                int a[12] = {Shield, Knight, Shield, Archer, Knight, Shield, Spear, Shield, Knight, Shield, Archer, Shield};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            } else if (eCnt[Spear] * 100 >= 40 * eTot) {
                int a[12] = {Archer, Knight, Archer, Shield, Archer, Spear, Knight, Archer, Shield, Archer, Knight, Spear};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            }
        }
        for (int i = 0; i < 12; i++) trainCyc[i] = c[i];
    } else if (o.mask & (1 << Powder)) {
        int c[12] = {Gunner, Shield, Gunner, Knight, Shield, Spear, Gunner, Shield, Knight, Spear, Gunner, Shield};
        if (eTot >= 4) {
            bool archDom = eCnt[Archer] * 100 >= 28 * eTot && eCnt[Archer] >= eCnt[Knight];
            bool knDom = eCnt[Knight] * 100 >= 30 * eTot && eCnt[Knight] > eCnt[Archer];
            bool gunDom = eCnt[Gunner] * 100 >= 30 * eTot && eCnt[Gunner] > eCnt[Archer] && eCnt[Gunner] > eCnt[Knight];
            if (knDom) {
                int a[12] = {Spear, Knight, Spear, Spear, Knight, Shield, Spear, Knight, Spear, Shield, Spear, Knight};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            } else if (archDom) {
                int a[12] = {Gunner, Shield, Gunner, Knight, Shield, Gunner, Shield, Knight, Gunner, Spear, Shield, Gunner};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            } else if (gunDom) {
                int a[12] = {Knight, Shield, Spear, Knight, Gunner, Shield, Spear, Knight, Shield, Spear, Knight, Shield};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            }
        }
        for (int i = 0; i < 12; i++) trainCyc[i] = c[i];
    } else {
        int c[12] = {Knight, Shield, Spear, Archer, Knight, Shield, Spear, Archer, Knight, Shield, Spear, Shield};
        if (eTot >= 4) {
            bool archDom = eCnt[Archer] * 100 >= 30 * eTot && eCnt[Archer] >= eCnt[Knight];
            bool knDom = eCnt[Knight] * 100 >= 30 * eTot && eCnt[Knight] > eCnt[Archer];
            if (knDom) {
                int a[12] = {Spear, Knight, Spear, Spear, Knight, Shield, Spear, Knight, Spear, Shield, Spear, Knight};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            } else if (archDom) {
                int a[12] = {Shield, Knight, Shield, Archer, Knight, Shield, Spear, Shield, Knight, Shield, Archer, Shield};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            } else if (eCnt[Spear] * 100 >= 40 * eTot) {
                int a[12] = {Knight, Shield, Archer, Shield, Spear, Knight, Archer, Shield, Spear, Knight, Shield, Archer};
                for (int i = 0; i < 12; i++) c[i] = a[i];
            }
        }
        for (int i = 0; i < 12; i++) trainCyc[i] = c[i];
    }

    int creditRate = 0;
    if (o.age >= 3) creditRate = 50;
    else if (o.age == 2 && ownSites < maxEnemySites) creditRate = 30;
    B.trainCredit = std::min(300, B.trainCredit + std::max(0, o.income) * creditRate / 100);
    for (int pid : producers) {
        const Building* pb = buildingById(o, pid);
        if (!pb) continue;
        int slots = 5 - pb->queue;
        if (slots > 8) slots = 8;
        for (int s = 0; s < slots; s++) {
            int seq = (int)ownIdx.size() + addedUnits + queuedPop;
            int preferred = trainCyc[seq % 12];
            int chosen = -1;
            bool chosenByCredit = false;
            for (int off = 0; off < 12; off++) {
                int kind = trainCyc[(seq + off) % 12];
                if (kind < Spear || kind > Trebuchet) continue;
                if (!o.unlocked(kind)) continue;
                int cost = prices[kind];
                if (money < cost) continue;
                if (plannedPop + weight(kind) > o.cap) continue;
                int effReserve = reserveKeep;
                if (plannedPop < minPop && minPop > 0) {
                    if (o.age >= 3 && nAcademyDone > 0) {
                        effReserve = (int)((long long)reserveKeep * plannedPop / minPop);
                    } else {
                        effReserve = 0;
                    }
                }
                bool normalOk = (money - cost >= effReserve);
                bool creditOk = (!normalOk && reserveKeep > 0 && B.trainCredit >= cost &&
                    (o.age >= 3 || (o.age == 2 && ownSites < maxEnemySites)));
                if (!normalOk && !creditOk) continue;
                chosen = kind;
                chosenByCredit = creditOk;
                break;
            }
            if (chosen < 0) break;
            int cost = prices[chosen];
            c.train(pid, chosen);
            money -= cost;
            if (chosenByCredit) B.trainCredit -= cost;
            plannedPop += weight(chosen);
            addedUnits++;
        }
    }

    buildBlock(o);
    for (int p = 0; p < 2500; p++) { gOcc[p] = 0; gRes[p] = 0; }
    for (const auto& u : o.units) if (valid(u.pos)) gOcc[u.pos]++;

    int baseMaxHp = (o.age == 1) ? 1800 : ((o.age == 2) ? 2400 : 3200);
    int baseHpCur = baseMaxHp;
    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.kind == Base && b.pos == basePos) { baseHpCur = b.hp; break; }
    }
    int defRange = (baseHpCur < baseMaxHp - 50) ? 12 : 8;
    int defUnitId = nearestEnemyUnitId(o, basePos, defRange);
    int defBuildingId = -1;
    int defTargetPos = -1;
    if (defUnitId >= 0) {
        const Unit* t = unitById(o, defUnitId);
        if (t) defTargetPos = t->pos;
    }
    if (defUnitId < 0) {
        int bd = defRange;
        for (const auto& b : o.buildings) {
            if (b.team == o.me || b.hp <= 0) continue;
            int d = distance(b.pos, basePos);
            if (d < bd) { bd = d; defBuildingId = b.id; defTargetPos = b.pos; }
        }
    }

    std::vector<int> combat;
    std::vector<int> medics;
    combat.reserve(ownIdx.size());
    for (int ci : ownIdx) {
        int kind = o.units[ci].kind;
        if (kind == Medic) medics.push_back(ci);
        else if (isCombat(kind)) combat.push_back(ci);
    }
    bool hasBallista = false, hasTreb = false;
    for (int ci : ownIdx) {
        int k = o.units[ci].kind;
        if (k == Ballista) hasBallista = true;
        else if (k == Trebuchet) hasTreb = true;
    }

    int army = (int)combat.size();
    int guardTotal = 0;
    if (army <= 3) guardTotal = army;
    else if (army < 10) guardTotal = std::min(6, 3 + (army - 4) / 2);
    else if (army < 30) guardTotal = 6;
    else guardTotal = 9;
    if (B.nSites <= 0) guardTotal = 0;
    guardTotal = std::min(guardTotal, army);

    int gc[3] = {0, 0, 0};
    if (B.nSites > 0) {
        int targetOrd = -1;
        for (int ord = 0; ord < B.nSites; ord++) {
            if (o.sites[B.siteOrder[ord]].owner < 0) { targetOrd = ord; break; }
        }
        if (targetOrd < 0) {
            for (int ord = 0; ord < B.nSites; ord++) {
                if (o.sites[B.siteOrder[ord]].owner != o.me) { targetOrd = ord; break; }
            }
        }
        if (targetOrd >= 0) {
            int reserve = 0;
            if (guardTotal > 3) {
                for (int ord = 0; ord < targetOrd; ord++) {
                    if (o.sites[B.siteOrder[ord]].owner == o.me) { gc[ord] = 1; reserve++; }
                }
            }
            int remG = guardTotal - reserve;
            if (remG < 0) {
                for (int i = 0; i < 3; i++) gc[i] = 0;
                gc[targetOrd] = guardTotal;
            } else {
                gc[targetOrd] += remG;
            }
        } else {
            if (B.nSites == 1) gc[0] = guardTotal;
            else {
                int baseCnt = guardTotal / B.nSites;
                int rem = guardTotal % B.nSites;
                for (int i = 0; i < B.nSites; i++) gc[i] = baseCnt + (i < rem ? 1 : 0);
            }
        }
    }
    std::vector<int> siteAssign;
    for (int ord = 0; ord < B.nSites; ord++) {
        int sidx = B.siteOrder[ord];
        for (int c = 0; c < gc[ord]; c++) siteAssign.push_back(sidx);
    }
    std::vector<std::pair<int,int>> guards;
    std::vector<int> offenses;
    for (int r = 0; r < army; r++) {
        if (r < guardTotal) {
            guards.push_back({combat[r], siteAssign[r]});
        } else {
            offenses.push_back(combat[r]);
        }
    }

    int launchThreshold = (o.age >= 3) ? 12 : 8;
    int retreatThreshold = (o.age >= 3) ? 4 : 3;
    if (!B.attackMode) {
        if ((int)offenses.size() >= launchThreshold) B.attackMode = 1;
    } else {
        if ((int)offenses.size() <= retreatThreshold) B.attackMode = 0;
    }

    int siteThreatId[3] = {-1, -1, -1};
    for (int s = 0; s < B.nSites; s++) {
        siteThreatId[s] = nearestEnemyUnitToSite(o, o.sites[s], 8);
        bfsSite(B.fSite[s], o.sites[s]);
        if (hasBallista) bfsRadius(B.fSiteArt[s], o.sites[s].pos, 1, 6);
        if (hasTreb) bfsRadius(B.fSiteTreb[s], o.sites[s].pos, 5, 8);
        if (siteThreatId[s] >= 0) {
            const Unit* t = unitById(o, siteThreatId[s]);
            if (t) bfsApproach(B.fSiteThreat[s], t->pos, 1, 7);
        }
    }

    std::vector<int> ownedSites;
    for (int ord = 0; ord < B.nSites; ord++) {
        int s = B.siteOrder[ord];
        if (o.sites[s].owner == o.me) ownedSites.push_back(s);
    }
    int rallySite = -1;
    if (!ownedSites.empty()) rallySite = ownedSites[0];
    else if (B.nSites > 0) rallySite = B.siteOrder[0];
    int defendRally = rallySite;
    if (!ownedSites.empty()) {
        int bestSum = 1000000000;
        for (int s : ownedSites) {
            int sum = 0;
            for (int t = 0; t < B.nSites; t++) sum += distance(o.sites[s].pos, o.sites[t].pos);
            if (sum < bestSum) { bestSum = sum; defendRally = s; }
        }
    }
    int offThreatSite = -1;
    int bestThreatD = 1000000000;
    for (int s : ownedSites) {
        if (siteThreatId[s] < 0) continue;
        const Unit* t = unitById(o, siteThreatId[s]);
        if (!t) continue;
        int d = anchorDist(o.sites[s], t->pos);
        if (d < bestThreatD) { bestThreatD = d; offThreatSite = s; }
    }

    int offSiteIdx = -1;
    if (B.nSites > 0) {
        int bestD = 1000000000;
        for (int s = 0; s < B.nSites; s++) {
            if (o.sites[s].owner >= 0) continue;
            int d = anchorDist(o.sites[s], basePos);
            if (d < bestD) { bestD = d; offSiteIdx = s; }
        }
        if (offSiteIdx < 0) {
            for (int s = 0; s < B.nSites; s++) {
                if (o.sites[s].owner == o.me) continue;
                int d = anchorDist(o.sites[s], basePos);
                if (d < bestD) { bestD = d; offSiteIdx = s; }
            }
        }
        if (offSiteIdx < 0) {
            int bestThreat = 1000000000;
            for (int s = 0; s < B.nSites; s++) {
                if (siteThreatId[s] < 0) continue;
                const Unit* t = unitById(o, siteThreatId[s]);
                if (!t) continue;
                int d = anchorDist(o.sites[s], t->pos);
                if (d <= 5 && d < bestThreat) { bestThreat = d; offSiteIdx = s; }
            }
        }
    }

    if (defTargetPos >= 0) {
        int rr = 1;
        if (defUnitId < 0 && defBuildingId >= 0) {
            const Building* db = buildingById(o, defBuildingId);
            if (db) rr = radius(db->kind) + 1;
        }
        bfsApproach(B.fDef, defTargetPos, rr, 7);
        if (hasBallista) bfsRadius(B.fDefArt, defTargetPos, 1, (defUnitId >= 0 ? 6 : 7));
        if (hasTreb) bfsRadius(B.fDefTreb, defTargetPos, 5, 8);
    }

    int offUnitId = -1;
    if (!B.attackMode && !offenses.empty()) {
        bfsApproach(B.fHome, basePos, 2, 6);
    }
    if (B.attackMode && !offenses.empty()) {
        long long sx = 0, sy = 0;
        for (int ci : offenses) {
            int p = o.units[ci].pos;
            sx += p % 50; sy += p / 50;
        }
        int cx = (int)(sx / (long long)offenses.size());
        int cy = (int)(sy / (long long)offenses.size());
        int centroid = cy * 50 + cx;
        int bestD = 10;
        for (const auto& e : o.units) {
            if (e.team == o.me) continue;
            int d = distance(centroid, e.pos);
            if (d < bestD) { bestD = d; offUnitId = e.id; }
        }
        if (offUnitId >= 0) {
            const Unit* t = unitById(o, offUnitId);
            if (t) {
                bfsApproach(B.fOffUnit, t->pos, 1, 7);
                if (hasBallista) bfsRadius(B.fOffUnitArt, t->pos, 1, 6);
                if (hasTreb) bfsRadius(B.fOffUnitTreb, t->pos, 5, 8);
            }
        } else if (B.targetBasePos >= 0) {
            bfsApproach(B.fOff, B.targetBasePos, 2, 7);
            if (hasBallista) bfsRadius(B.fOffArt, B.targetBasePos, 2, 7);
            if (hasTreb) bfsRadius(B.fOffTreb, B.targetBasePos, 5, 8);
        }
    }

    auto tryKnightStrike = [&](const Unit& u, const Unit* t, const int* field, int goalPos) -> bool {
        if (u.kind != Knight || t == nullptr || field == nullptr) return false;
        if (distance(u.pos, t->pos) <= 1) return false;
        if (field[u.pos] < 0 || field[u.pos] > 2) return false;
        int p1 = -1, p2 = -1;
        int ns = planPath(u, field, goalPos, true, p1, p2);
        if (ns <= 0) return false;
        int finalPos = (p2 >= 0) ? p2 : p1;
        bool ok = (distance(finalPos, t->pos) <= 1);
        if (ok && !chargeTerrainOk(o, p1)) ok = false;
        if (ok && p2 >= 0 && !chargeTerrainOk(o, p2)) ok = false;
        if (!ok) {
            if (p1 >= 0) gRes[p1]--;
            if (p2 >= 0) gRes[p2]--;
            return false;
        }
        c.step_attack(u.id, p1, t->id, p2);
        if (gOcc[u.pos] > 0) gOcc[u.pos]--;
        return true;
    };

    auto tryRiderStrike = [&](const Unit& u, const Unit* t, const int* field, int goalPos) -> bool {
        if (u.kind != Rider || t == nullptr || field == nullptr) return false;
        int rng = effRangeOf(Rider, o.mask);
        int d = distance(u.pos, t->pos);
        if (d <= rng || d > rng + 1) return false;
        if (field[u.pos] < 0) return false;
        int p1 = chooseNextStep(u, field, u.pos, goalPos);
        if (p1 < 0) return false;
        if (distance(p1, t->pos) > rng) return false;
        gRes[p1]++;
        c.step_attack(u.id, p1, t->id);
        if (gOcc[u.pos] > 0) gOcc[u.pos]--;
        return true;
    };

    auto tryGreedyKnight = [&](const Unit& u, const Unit* t) -> bool {
        if (u.kind != Knight || t == nullptr) return false;
        int d = distance(u.pos, t->pos);
        if (d <= 1 || d > 2) return false;
        int best = -1, bestD = 100;
        for (int v : neighbors(u.pos)) {
            if (B.block[v] || gOcc[v] > 0 || gRes[v] > 0) continue;
            if (!chargeTerrainOk(o, v)) continue;
            int dd = distance(v, t->pos);
            if (dd <= 1 && dd < bestD) { bestD = dd; best = v; }
        }
        if (best < 0) return false;
        gRes[best]++;
        c.step_attack(u.id, best, t->id);
        if (gOcc[u.pos] > 0) gOcc[u.pos]--;
        return true;
    };

    auto tryGreedyRider = [&](const Unit& u, const Unit* t) -> bool {
        if (u.kind != Rider || t == nullptr) return false;
        int rng = effRangeOf(Rider, o.mask);
        int d = distance(u.pos, t->pos);
        if (d <= rng || d > rng + 1) return false;
        int best = -1, bestD = 100;
        for (int v : neighbors(u.pos)) {
            if (B.block[v] || gOcc[v] > 0 || gRes[v] > 0) continue;
            int dd = distance(v, t->pos);
            if (dd <= rng && dd < bestD) { bestD = dd; best = v; }
        }
        if (best < 0) return false;
        gRes[best]++;
        c.step_attack(u.id, best, t->id);
        if (gOcc[u.pos] > 0) gOcc[u.pos]--;
        return true;
    };

    auto moveCombat = [&](const Unit& u, const int* field, int goalPos) -> bool {
        if (field == nullptr) return false;
        bool fast2 = fast(u.kind) && goalPos >= 0 && distance(u.pos, goalPos) <= 7;
        int p1 = -1, p2 = -1;
        int ns = planPath(u, field, goalPos, fast2, p1, p2);
        if (ns > 0) {
            c.step(u.id, p1, p2);
            if (gOcc[u.pos] > 0) gOcc[u.pos]--;
            return true;
        }
        return false;
    };

    auto processCombat = [&](int ci, int mode, int siteIdx) {
        const Unit& u = o.units[ci];
        int mask = o.mask;

        if (mode == 1 && defTargetPos >= 0) {
            int focusU = (defUnitId >= 0) ? defUnitId : -1;
            int focusB = (defBuildingId >= 0) ? defBuildingId : -1;
            int tid = pickUnitTarget(o, u, mask, focusU);
            if (tid < 0) tid = pickBuildingTarget(o, u, mask, focusB);
            if (tid >= 0) { c.attack(u.id, tid); return; }
            const Unit* tu = (defUnitId >= 0) ? unitById(o, defUnitId) : nullptr;
            const int* field = (u.kind == Trebuchet) ? B.fDefTreb : ((u.kind == Ballista) ? B.fDefArt : B.fDef);
            if (tu && tryKnightStrike(u, tu, B.fDef, tu->pos)) return;
            if (tu && tryRiderStrike(u, tu, B.fDef, tu->pos)) return;
            if (tu && tryGreedyKnight(u, tu)) return;
            if (tu && tryGreedyRider(u, tu)) return;
            moveCombat(u, field, defTargetPos);
            return;
        }

        if (mode == 2) {
            const Site& s = o.sites[siteIdx];
            int threatId = siteThreatId[siteIdx];
            const Unit* threat = (threatId >= 0) ? unitById(o, threatId) : nullptr;
            int focusU = (threat != nullptr) ? threatId : -1;
            int tid = pickUnitTarget(o, u, mask, focusU);
            if (tid >= 0) { c.attack(u.id, tid); return; }
            int bid = pickBuildingTarget(o, u, mask, -1);
            if (bid >= 0) { c.attack(u.id, bid); return; }
            if (threat != nullptr) {
                if (tryKnightStrike(u, threat, B.fSiteThreat[siteIdx], threat->pos)) return;
                if (tryRiderStrike(u, threat, B.fSiteThreat[siteIdx], threat->pos)) return;
                if (tryGreedyKnight(u, threat)) return;
                if (tryGreedyRider(u, threat)) return;
                const int* field = (u.kind == Trebuchet) ? B.fOffTreb : ((u.kind == Ballista) ? B.fOffArt : B.fSiteThreat[siteIdx]);
                if (u.kind == Trebuchet || u.kind == Ballista) {
                    bool fast2 = false;
                    int p1 = -1, p2 = -1;
                    // artillery guards stay near site; only chase if close
                    if (distance(u.pos, threat->pos) <= effRangeOf(u.kind, mask) + 2) {
                        int ns = planPath(u, field, threat->pos, fast2, p1, p2);
                        if (ns > 0) {
                            c.step(u.id, p1, p2);
                            if (gOcc[u.pos] > 0) gOcc[u.pos]--;
                        }
                    }
                } else {
                    moveCombat(u, field, threat->pos);
                }
                return;
            }
            if (siteInZone(s, u.pos)) return;
            moveCombat(u, B.fSite[siteIdx], s.pos);
            return;
        }

        // offense
        if (siteLead && offSiteIdx < 0) {
            int tidD = pickUnitTarget(o, u, mask, -1);
            if (tidD >= 0) { c.attack(u.id, tidD); return; }
            int bidD = pickBuildingTarget(o, u, mask, -1);
            if (bidD >= 0) { c.attack(u.id, bidD); return; }
            int nearIdD = nearestEnemyUnitId(o, u.pos, 8);
            const Unit* ntD = (nearIdD >= 0) ? unitById(o, nearIdD) : nullptr;
            if (ntD) {
                if (tryGreedyKnight(u, ntD)) return;
                if (tryGreedyRider(u, ntD)) return;
            }
            int rsD = (offThreatSite >= 0) ? offThreatSite : defendRally;
            if (rsD >= 0 && !siteInZone(o.sites[rsD], u.pos)) {
                const int* fd = B.fSite[rsD];
                if (u.kind == Trebuchet) fd = B.fSiteTreb[rsD];
                else if (u.kind == Ballista) fd = B.fSiteArt[rsD];
                moveCombat(u, fd, o.sites[rsD].pos);
            }
            return;
        }
        if (B.attackMode && offSiteIdx >= 0) {
            const Site& ts = o.sites[offSiteIdx];
            bool siegeFirst1 = (u.kind == Ballista || u.kind == Trebuchet || u.kind == Sapper);
            int tid1 = -1, bid1 = -1;
            if (siegeFirst1) {
                bid1 = pickBuildingTarget(o, u, mask, -1);
                if (bid1 < 0) tid1 = pickUnitTarget(o, u, mask, -1);
            } else {
                tid1 = pickUnitTarget(o, u, mask, -1);
                if (tid1 < 0) bid1 = pickBuildingTarget(o, u, mask, -1);
            }
            if (tid1 >= 0) { c.attack(u.id, tid1); return; }
            if (bid1 >= 0) { c.attack(u.id, bid1); return; }
            int nearId1 = nearestEnemyUnitId(o, u.pos, 8);
            const Unit* nt1 = (nearId1 >= 0) ? unitById(o, nearId1) : nullptr;
            if (nt1) {
                if (tryGreedyKnight(u, nt1)) return;
                if (tryGreedyRider(u, nt1)) return;
            }
            if (!siteInZone(ts, u.pos)) {
                const int* f1 = B.fSite[offSiteIdx];
                if (u.kind == Trebuchet) f1 = B.fSiteTreb[offSiteIdx];
                else if (u.kind == Ballista) f1 = B.fSiteArt[offSiteIdx];
                moveCombat(u, f1, ts.pos);
            }
            return;
        }
        if (!B.attackMode) {
            int tid0 = pickUnitTarget(o, u, mask, -1);
            if (tid0 >= 0) { c.attack(u.id, tid0); return; }
            int nearId0 = nearestEnemyUnitId(o, u.pos, 8);
            const Unit* nt0 = (nearId0 >= 0) ? unitById(o, nearId0) : nullptr;
            if (nt0) {
                if (tryGreedyKnight(u, nt0)) return;
                if (tryGreedyRider(u, nt0)) return;
            }
            if (B.nSites > 0 && rallySite >= 0) {
                int rs = rallySite;
                if (!siteInZone(o.sites[rs], u.pos)) {
                    const int* f0 = B.fSite[rs];
                    if (u.kind == Trebuchet) f0 = B.fSiteTreb[rs];
                    else if (u.kind == Ballista) f0 = B.fSiteArt[rs];
                    moveCombat(u, f0, o.sites[rs].pos);
                }
            } else if (distance(u.pos, basePos) > 7) {
                moveCombat(u, B.fHome, basePos);
            }
            return;
        }
        const Unit* ut = (offUnitId >= 0) ? unitById(o, offUnitId) : nullptr;
        int goalPos = ut ? ut->pos : B.targetBasePos;
        int focusU = ut ? offUnitId : -1;
        bool siegeFirst = (u.kind == Ballista || u.kind == Trebuchet || u.kind == Sapper);
        int tid = -1, bid = -1;
        if (siegeFirst) {
            bid = pickBuildingTarget(o, u, mask, focusBaseId);
            if (bid < 0) tid = pickUnitTarget(o, u, mask, focusU);
        } else {
            tid = pickUnitTarget(o, u, mask, focusU);
            if (tid < 0) bid = pickBuildingTarget(o, u, mask, focusBaseId);
        }
        if (tid >= 0) { c.attack(u.id, tid); return; }
        if (bid >= 0) { c.attack(u.id, bid); return; }
        const int* regField = ut ? B.fOffUnit : B.fOff;
        const int* artField = ut ? B.fOffUnitArt : B.fOffArt;
        const int* trebField = ut ? B.fOffUnitTreb : B.fOffTreb;
        if (ut && tryKnightStrike(u, ut, regField, ut->pos)) return;
        if (ut && tryRiderStrike(u, ut, regField, ut->pos)) return;
        const int* field = regField;
        if (u.kind == Trebuchet) field = trebField;
        else if (u.kind == Ballista) field = artField;
        if (goalPos >= 0) moveCombat(u, field, goalPos);
    };

    if (defTargetPos >= 0) {
        for (int ci : combat) processCombat(ci, 1, 0);
    } else {
        for (const auto& g : guards) processCombat(g.first, 2, g.second);
        for (int ci : offenses) processCombat(ci, 3, 0);
    }

    for (int mi : medics) {
        const Unit& u = o.units[mi];
        int mm = maxHpOf(u.kind, o.mask);
        int healTargetId = -1;
        int healTargetDist = 3;
        for (const auto& a : o.units) {
            if (a.team != o.me) continue;
            int mh = maxHpOf(a.kind, o.mask);
            if (a.hp >= mh) continue;
            int d = distance(u.pos, a.pos);
            if (d < healTargetDist) { healTargetDist = d; healTargetId = a.id; }
        }
        if (healTargetId >= 0) continue; // stay and heal automatically

        int dmgId = -1, dmgDist = 1000000000;
        for (const auto& a : o.units) {
            if (a.team != o.me) continue;
            int mh = maxHpOf(a.kind, o.mask);
            if (a.hp >= mh) continue;
            int d = distance(u.pos, a.pos);
            if (d < dmgDist) { dmgDist = d; dmgId = a.id; }
        }
        if (dmgId >= 0) {
            const Unit* t = unitById(o, dmgId);
            if (t) {
                bfsApproach(B.fMedic, t->pos, 1, 7);
                int p1 = -1, p2 = -1;
                int ns = planPath(u, B.fMedic, t->pos, false, p1, p2);
                if (ns > 0) c.step(u.id, p1, p2);
            }
            continue;
        }

        // no one damaged: follow nearest friendly combat unit if far away
        int followPos = -1;
        int fd = 5;
        for (const auto& a : o.units) {
            if (a.team != o.me || a.id == u.id || a.kind == Medic) continue;
            int d = distance(u.pos, a.pos);
            if (d < fd) { fd = d; followPos = a.pos; }
        }
        if (followPos >= 0) {
            bfsRadius(B.fMedic, followPos, 1, 2);
            int p1 = -1, p2 = -1;
            int ns = planPath(u, B.fMedic, followPos, false, p1, p2);
            if (ns > 0) c.step(u.id, p1, p2);
        }
    }

    if (o.round <= 3) {
        c.think("v1 base=" + std::to_string(basePos) + " units=" + std::to_string(ownIdx.size()));
    }
}
