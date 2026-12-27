#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>
using namespace arena;

namespace {

constexpr int N = 2500;
constexpr int INF = 1000000000;
constexpr int MAX_FIELDS = 10;

struct BuildReserve {
    bool used[N];
    BuildReserve() { std::fill(used, used + N, false); }
};

struct FirstSeen {
    int id;
    int team;
    int pos;
    int kind;
    int hp;
    int round;
};

struct Memo {
    int round = -1;
    int me = -1;
    int prevBuildCount = 0;
    int prevBuildIdx[512];
    int prevBuildPos[512];
    int blockedUntil[N];
    bool oreVisited[N];
    std::vector<FirstSeen> seen;
    Memo() {
        std::fill(blockedUntil, blockedUntil + N, -1);
        std::fill(oreVisited, oreVisited + N, false);
    }
};

static Memo memo;
static std::array<int, N> fields[MAX_FIELDS];
static std::array<unsigned char, N> baseBlocked;

int chebLike(int a, int b) {
    return distance(a, b);
}

bool isOreTile(char t) {
    return t == '$' || t == '*';
}

bool isLandTile(char t) {
    return t == '.' || t == '^';
}

bool stopsMovement(const Obs& o, int p) {
    if (!valid(p)) return true;
    char t = o.tiles[p];
    return t == '~' || t == 'T';
}

bool isUnitCombat(int k) {
    return k >= Spear && k <= Trebuchet;
}

bool isSiege(int k) {
    return k == Ballista || k == Trebuchet;
}

bool isRanged(int k) {
    return k == Archer || k == Ballista || k == Rider || k == Gunner || k == Trebuchet;
}

int unitRange(int k, const Obs& o) {
    int r = ranges[k];
    if ((o.mask & (1 << Powder)) && (k == Archer || k == Rider || k == Gunner))
        ++r;
    return r;
}

int unitAttack(int k, const Obs& o) {
    return combatPower(k, o.mask);
}

bool unitFast(int k) {
    return k == Scout || k == Knight || k == Rider;
}

bool ownBuildingCompleted(const Building& b, int k, int me) {
    return b.team == me && b.kind == k && b.left == 0 && b.hp > 0;
}

int countBuilding(const Obs& o, int team, int kind, bool completedOnly) {
    int n = 0;
    for (const auto& b : o.buildings) {
        if (b.team == team && b.kind == kind && (!completedOnly || (b.left == 0 && b.hp > 0)))
            ++n;
    }
    return n;
}

int completedBuildingNear(const Obs& o, int team, int kind, int pos, int maxDist) {
    int n = 0;
    for (const auto& b : o.buildings) {
        if (b.team == team && b.kind == kind && b.left == 0 && b.hp > 0 &&
            distance(b.pos, pos) <= maxDist)
            ++n;
    }
    return n;
}

const Building* nearestOwnBuilding(const Obs& o, int me, int kind, int pos, bool completedOnly) {
    const Building* best = nullptr;
    int bd = INF;
    for (const auto& b : o.buildings) {
        if (b.team != me || b.kind != kind) continue;
        if (completedOnly && (b.left != 0 || b.hp <= 0)) continue;
        int d = distance(b.pos, pos);
        if (d < bd) {
            bd = d;
            best = &b;
        }
    }
    return best;
}

const Building* buildingAtBase(const Obs& o, int team, int pos) {
    const Building* best = nullptr;
    int bd = INF;
    for (const auto& b : o.buildings) {
        if (b.team == team && b.kind == Base && distance(b.pos, pos) < bd) {
            bd = distance(b.pos, pos);
            best = &b;
        }
    }
    return best;
}

int countEnemiesNear(const Obs& o, int me, int pos, int radius) {
    int n = 0;
    for (const auto& u : o.units)
        if (u.team != me && distance(u.pos, pos) <= radius)
            ++n;
    return n;
}

void makeBaseBlocked(const Obs& o) {
    baseBlocked.fill(0);
    for (int p = 0; p < N; ++p)
        if (!walkableTerrain(o.tiles[p])) baseBlocked[p] = 1;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (!o.alive[i]) continue;
        int p = o.bases[i];
        if (valid(p)) baseBlocked[p] = 1;
        for (int q : neighbors(p)) baseBlocked[q] = 1;
    }
    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.kind == Wall && b.left == 0 && b.hp > 0)
            continue;
        if (valid(b.pos)) baseBlocked[b.pos] = 1;
        if (radius(b.kind)) {
            for (int q : neighbors(b.pos)) baseBlocked[q] = 1;
        }
    }
}

int bfsFromSeeds(std::array<int, N>& dist, const std::vector<int>& seeds) {
    dist.fill(-1);
    int queue[N];
    int head = 0, tail = 0;
    for (int s : seeds) {
        if (s < 0 || s >= N || baseBlocked[s] || dist[s] >= 0) continue;
        dist[s] = 0;
        queue[tail++] = s;
    }
    while (head < tail) {
        int p = queue[head++];
        int nd = dist[p] + 1;
        for (int q : neighbors(p)) {
            if (!baseBlocked[q] && dist[q] < 0) {
                dist[q] = nd;
                queue[tail++] = q;
            }
        }
    }
    return tail;
}

void computeCellField(std::array<int, N>& dist, int goal, int stopRadius) {
    std::vector<int> seeds;
    if (!valid(goal)) {
        dist.fill(INF);
        return;
    }
    for (int p = 0; p < N; ++p) {
        if (baseBlocked[p]) continue;
        if (distance(p, goal) <= stopRadius) seeds.push_back(p);
    }
    if (seeds.empty()) {
        int bestd = INF;
        for (int p = 0; p < N; ++p) {
            if (baseBlocked[p]) continue;
            int d = distance(p, goal);
            if (d < bestd) {
                bestd = d;
                seeds.clear();
                seeds.push_back(p);
            } else if (d == bestd) {
                seeds.push_back(p);
            }
        }
    }
    bfsFromSeeds(dist, seeds);
    for (int p = 0; p < N; ++p)
        if (dist[p] < 0) dist[p] = INF;
}

void computeSiteField(std::array<int, N>& dist, const Site& s) {
    std::vector<int> seeds;
    for (int p = 0; p < N; ++p) {
        if (baseBlocked[p]) continue;
        if (distance(p, s.pos) <= 2 || (s.second >= 0 && distance(p, s.second) <= 2))
            seeds.push_back(p);
    }
    if (seeds.empty()) {
        computeCellField(dist, s.pos, 2);
        return;
    }
    bfsFromSeeds(dist, seeds);
    for (int p = 0; p < N; ++p)
        if (dist[p] < 0) dist[p] = INF;
}

bool nearSite(const Site& s, int p, int r) {
    return distance(s.pos, p) <= r || (s.second >= 0 && distance(s.second, p) <= r);
}

int ownUnitsNearSite(const Obs& o, int me, const Site& s, int r) {
    int n = 0;
    for (const auto& u : o.units)
        if (u.team == me && nearSite(s, u.pos, r)) ++n;
    return n;
}

int enemyUnitsNearSite(const Obs& o, int me, const Site& s, int r) {
    int n = 0;
    for (const auto& u : o.units)
        if (u.team != me && nearSite(s, u.pos, r)) ++n;
    return n;
}

bool siteOwned(const Site& s, int me) {
    return s.owner == me;
}

bool siteContested(const Obs& o, int me, const Site& s) {
    return enemyUnitsNearSite(o, me, s, 3) > 0;
}

int chooseBuildSite(const Obs& o, int kind, int ore, const BuildReserve& reserved, int anchor) {
    int best = -1;
    int bestScore = INF;
    int ownCollectors = countBuilding(o, o.me, Collector, true);
    for (int p = 0; p < N; ++p) {
        if (reserved.used[p] || memo.blockedUntil[p] > o.round) continue;
        if (kind == Collector) {
            if (distance(p, ore) != 1) continue;
        }
        if (!o.can_build(kind, p, kind == Collector ? ore : -1)) continue;
        int score = 0;
        int dBase = distance(p, o.bases[o.me]);
        int dAnchor = anchor >= 0 ? distance(p, anchor) : dBase;
        if (kind == Collector) {
            score = dBase * 3 + dAnchor;
            if (o.tiles[ore] == '*') score -= 15;
            if (o.tiles[p] == '^') score += 2;
        } else if (kind == Tower || kind == Cannon) {
            score = dBase * 5 + dAnchor;
            if (dBase < 4) score -= 25;
            if (o.tiles[p] == '^') score -= 20;
        } else {
            score = dAnchor * 4 + dBase;
            if (kind == Barracks || kind == Castle || kind == Academy) {
                int nearWorkshop = completedBuildingNear(o, o.me, Workshop, p, 5);
                if (nearWorkshop > 0) score -= 35;
                if (o.tiles[p] == '^') score -= 2;
            }
            if (kind == Workshop) {
                int nearBarracks = completedBuildingNear(o, o.me, Barracks, p, 5);
                score -= nearBarracks * 18;
            }
            if (dAnchor < 4 || dAnchor > 9) score += 25;
        }
        int oreNear = INF;
        for (int m = 0; m < N; ++m) {
            if (!isOreTile(o.tiles[m])) continue;
            int dm = distance(p, m);
            oreNear = std::min(oreNear, dm);
            if (kind != Collector && dm <= 2) score += (3 - dm) * 18;
            else if (kind == Collector && dm <= 3) score += 4;
        }
        if ((kind == Barracks || kind == Workshop) && ownCollectors < 6 && oreNear < INF) {
            if (oreNear <= 5) score -= 30;
            else score += std::min(80, (oreNear - 5) * 4);
        }
        for (int e = 0; e < static_cast<int>(o.bases.size()); ++e) {
            if (e == o.me || e >= static_cast<int>(o.alive.size()) || !o.alive[e]) continue;
            int de = distance(p, o.bases[e]);
            if (de < 12) score += (12 - de) * 10;
        }
        for (const auto& s : o.sites)
            if (nearSite(s, p, 3)) score += 20;
        if (score < bestScore) {
            bestScore = score;
            best = p;
        }
    }
    return best;
}

bool issueBuild(const Obs& o, Commands& c, int kind, int pos, int ore, int& budget,
                BuildReserve& reserved, int& orderCount, Memo& nextMemoOut, int& nextBuildCount) {
    if (pos < 0 || budget < prices[kind]) return false;
    if (orderCount >= 510) return false;
    c.build(kind, pos, ore == -1 ? -1 : ore);
    nextMemoOut.prevBuildIdx[nextBuildCount] = orderCount;
    nextMemoOut.prevBuildPos[nextBuildCount] = pos;
    ++nextBuildCount;
    ++orderCount;
    budget -= prices[kind];
    reserved.used[pos] = true;
    if (radius(kind))
        for (int q : neighbors(pos)) reserved.used[q] = true;
    return true;
}

int freeOreCount(const Obs& o, int me) {
    int n = 0;
    for (const auto& m : o.ores)
        if (m.left > 0 && m.owner < 0 && valid(m.pos)) ++n;
    return n;
}

const Ore* chooseOre(const Obs& o, const BuildReserve& reserved, int& outSite, int size, int mode) {
    const Ore* best = nullptr;
    int bestScore = INF;
    int site = -1;
    for (const auto& m : o.ores) {
        if (m.left <= 0 || m.owner >= 0 || !valid(m.pos)) continue;
        bool already = false;
        for (const auto& b : o.buildings)
            if (b.kind == Collector && b.ore == m.pos) { already = true; break; }
        if (already) continue;
        int bs = INF, bp = -1;
        for (int q : neighbors(m.pos)) {
            if (reserved.used[q] || memo.blockedUntil[q] > o.round) continue;
            if (!o.can_build(Collector, q, m.pos)) continue;
            int sc = distance(q, o.bases[o.me]);
            if (o.tiles[m.pos] == '*') sc -= 12;
            if (sc < bs) { bs = sc; bp = q; }
        }
        if (bp < 0) continue;
        int distBase = distance(m.pos, o.bases[o.me]);
        int score = (mode == 0 ? distBase * 2 : bs * 2);
        if (o.tiles[m.pos] == '*') score -= 8;
        if (score < bestScore) {
            bestScore = score;
            best = &m;
            site = bp;
        }
    }
    outSite = site;
    return best;
}

int countOwnUnits(const Obs& o, int me, int kind) {
    int n = 0;
    for (const auto& u : o.units)
        if (u.team == me && u.kind == kind) ++n;
    return n;
}

int countOwnArmy(const Obs& o, int me) {
    int n = 0;
    for (const auto& u : o.units)
        if (u.team == me && u.kind >= Spear && u.kind <= Trebuchet && u.kind != Scout)
            ++n;
    return n;
}

int countEnemyNearBase(const Obs& o, int me) {
    if (o.bases.empty() || o.me >= static_cast<int>(o.bases.size())) return 0;
    int base = o.bases[o.me];
    int n = 0;
    for (const auto& u : o.units)
        if (u.team != me && distance(u.pos, base) <= 7) ++n;
    return n;
}

int chooseResearch(const Obs& o, int me) {
    int collectors = countBuilding(o, me, Collector, true);
    int aliveTeams = 0;
    for (int i = 0; i < static_cast<int>(o.alive.size()); ++i) if (o.alive[i]) ++aliveTeams;
    bool enemyPowder = false;
    for (const auto& u : o.units)
        if (u.team != me && (u.kind == Gunner || u.kind == Trebuchet)) enemyPowder = true;
    for (const auto& m : o.last_seen)
        if (m.team != me && (m.kind == Gunner || m.kind == Trebuchet)) enemyPowder = true;
    int enemySites = 0, ownSites = 0;
    for (const auto& s : o.sites) {
        if (s.owner == me) ++ownSites;
        else if (s.owner >= 0) ++enemySites;
    }
    bool behindSites = enemySites >= 2 && ownSites == 0;
    if (aliveTeams <= 2 && !(o.mask & (1 << Powder)) && (enemyPowder || behindSites))
        return Powder;
    if (aliveTeams > 2 && collectors >= 3 && !(o.mask & (1 << Mining))) return Mining;
    if (!(o.mask & (1 << Veterans))) return Veterans;
    if (!(o.mask & (1 << Powder))) return Powder;
    if (!(o.mask & (1 << Mining))) return Mining;
    return -1;
}

int countRecentEnemy(const Obs& o, int me, int* outKindCounts, int& total) {
    std::array<int, 11> cnt{};
    int recent = 0;
    for (const auto& m : o.last_seen) {
        if (m.team == me) continue;
        if (m.kind >= Spear && m.kind <= Trebuchet) cnt[m.kind] += 3;
        ++recent;
    }
    for (const auto& u : o.units) {
        if (u.team == me) continue;
        if (u.kind >= Spear && u.kind <= Trebuchet) cnt[u.kind] += 5;
        ++recent;
    }
    if (outKindCounts) {
        for (int i = 0; i < 11; ++i) outKindCounts[i] = cnt[i];
    }
    total = recent;
    return recent;
}

int chooseTrainKind(const Obs& o, int me, int slot) {
    int enemyKinds[11] = {};
    int enemyTotal = 0;
    countRecentEnemy(o, me, enemyKinds, enemyTotal);
    int army = countOwnArmy(o, me);
    int medics = countOwnUnits(o, me, Medic);
    int scouts = countOwnUnits(o, me, Scout);

    int knownOres = 0;
    for (const auto& m : o.ores) if (m.left > 0 && m.owner < 0) ++knownOres;
    int wantedScouts = o.round < 450 ? 1 : 2;
    if (scouts < wantedScouts && o.round < 520 &&
        (knownOres == 0 || scouts == 0 && (army >= 4 || o.round > 100)))
        return Scout;
    int desiredMedics = std::max(1, army / 6);
    if (medics < desiredMedics && army >= 3)
        return Medic;

    int spear = countOwnUnits(o, me, Spear);
    int shield = countOwnUnits(o, me, Shield);
    int archer = countOwnUnits(o, me, Archer);
    int knight = countOwnUnits(o, me, Knight);
    int rider = countOwnUnits(o, me, Rider);
    int gunner = countOwnUnits(o, me, Gunner);
    int ballista = countOwnUnits(o, me, Ballista);
    int trebuchet = countOwnUnits(o, me, Trebuchet);
    int sapper = countOwnUnits(o, me, Sapper);

    int wSpear = (o.age == 1 ? 30 : 20) + enemyKinds[Knight] * 6 + enemyKinds[Rider] * 3 + enemyKinds[Scout] * 2;
    int wShield = (o.age == 1 ? 28 : 22) + enemyKinds[Archer] * 5 + enemyKinds[Rider] * 3 + enemyKinds[Gunner] * 4;
    int wArcher = (o.age == 1 ? 22 : 11) + enemyKinds[Spear] * 4 + enemyKinds[Sapper] * 2;
    int wKnight = o.age >= 2 ? std::max(15, 55 + enemyKinds[Archer] * 3 + enemyKinds[Shield] * 2 +
                               enemyKinds[Medic] * 2 + enemyKinds[Ballista] * 4 +
                               enemyKinds[Gunner] * 3 + enemyKinds[Trebuchet] * 3 -
                               enemyKinds[Spear] * 4) : 0;
    int wRider = o.age >= 2 ? 3 : 0;
    int wGunner = (o.age >= 3 && (o.mask & (1 << Powder))) ?
                  std::max(20, 55 + enemyKinds[Spear] * 4 + enemyKinds[Shield] * 3 + enemyKinds[Sapper] * 2) : 0;
    int wBallista = o.age >= 2 && army >= 8 ? (12 + enemyKinds[Ballista] * 2) : 0;
    int wTrebuchet = o.age >= 3 && army >= 15 ? (10 + enemyKinds[Trebuchet] * 2) : 0;
    int wSapper = o.age == 1 && army >= 8 ? 2 : 0;

    struct Pick { int kind; int w; int have; };
    Pick picks[] = {
        {Spear, wSpear, spear},
        {Shield, wShield, shield},
        {Archer, wArcher, archer},
        {Knight, wKnight, knight},
        {Rider, wRider, rider},
        {Gunner, wGunner, gunner},
        {Ballista, wBallista, ballista},
        {Trebuchet, wTrebuchet, trebuchet},
        {Sapper, wSapper, sapper},
    };
    double bestVal = -1e9;
    int bestKind = Spear;
    int targetTotal = std::max(1, army + 1);
    for (int i = 0; i < 9; ++i) {
        const auto& q = picks[i];
        if (q.w <= 0 || !o.unlocked(q.kind)) continue;
        int totalW = 0;
        for (int j = 0; j < 9; ++j) if (picks[j].w > 0 && o.unlocked(picks[j].kind)) totalW += picks[j].w;
        double desired = totalW > 0 ? double(targetTotal) * q.w / totalW : 0.0;
        double deficit = desired - q.have;
        double val = deficit + ((slot % 3 == i % 3) ? 0.35 : 0.0) - prices[q.kind] * 0.002;
        if (val > bestVal) {
            bestVal = val;
            bestKind = q.kind;
        }
    }
    return bestKind;
}

void addGoalNumber(int* a, int n) {
    for (int i = 0; i < n; ++i) {}
}

} // namespace

bool canStandPath(int p, const std::array<unsigned char, N>& occ, int ignore1, int ignore2) {
    if (p < 0 || p >= N || baseBlocked[p]) return false;
    if (occ[p] && p != ignore1 && p != ignore2) return false;
    return true;
}

int oneStepAlong(const std::array<int, N>& field, int pos, int goal, int occ[],
                 bool allowNearGoal, int rangeGoal) {
    int cur = field[pos];
    if (cur >= INF && goal < 0) return -1;
    int best = -1;
    int bestScore = INF;
    for (int q : neighbors(pos)) {
        if (baseBlocked[q] || occ[q]) continue;
        int sc = field[q];
        if (sc >= INF) sc = 100000 + distance(q, goal >= 0 ? goal : pos);
        if (goal >= 0) sc = sc * 4 + distance(q, goal);
        if (allowNearGoal && goal >= 0 && distance(q, goal) <= rangeGoal) sc -= 20;
        if (cur < INF && field[q] >= cur) sc += 8;
        if (sc < bestScore) {
            bestScore = sc;
            best = q;
        }
    }
    if (best >= 0 && cur < INF && field[best] >= cur) {
        int alt = -1, altScore = INF;
        for (int q : neighbors(pos)) {
            if (baseBlocked[q] || occ[q]) continue;
            int sc = field[q];
            if (sc < altScore) { altScore = sc; alt = q; }
        }
        if (alt >= 0 && altScore < cur) best = alt;
    }
    return best;
}

int computeLocalField(int goal, int round) {
    static int cachedGoal = -1;
    static int cachedRound = -2;
    if (cachedGoal != goal || cachedRound != round) {
        computeCellField(fields[9], goal, 0);
        cachedGoal = goal;
        cachedRound = round;
    }
    return 9;
}

bool moveAlongField(const Obs& o, Commands& c, int unitId, int unitKind, int pos,
                    const std::array<int, N>& field, int steps, int occ[],
                    int& orderCount) {
    if (orderCount + 1 >= 512) return false;
    int curPos = pos;
    int p1 = oneStepAlong(field, curPos, -1, occ, false, 0);
    if (p1 < 0) return false;
    int p2 = -1;
    if (steps >= 2 && !stopsMovement(o, p1)) {
        occ[p1] = 1;
        p2 = oneStepAlong(field, p1, -1, occ, false, 0);
        occ[p1] = 0;
        if (p2 == pos) p2 = -1;
    }
    if (p2 >= 0) {
        if (orderCount >= 511) return false;
        c.step(unitId, p1, p2);
        orderCount += 1;
        occ[pos] = 0;
        occ[p2] = 1;
    } else {
        c.step(unitId, p1);
        ++orderCount;
        occ[pos] = 0;
        occ[p1] = 1;
    }
    return true;
}

int chooseMoveToward(const Obs& o, int pos, int goal, int maxSteps, int occ[],
                     bool stopWithin, int stopRadius, int& first, int& second) {
    first = second = -1;
    if (!valid(goal)) return 0;
    if (stopWithin && distance(pos, goal) <= stopRadius) return 0;
    std::array<int, N>* fieldPtr = &fields[9];
    bool useField = false;
    int p1 = -1;
    int bestD = distance(pos, goal);
    int bestScore = INF;
    for (int q : neighbors(pos)) {
        if (baseBlocked[q] || occ[q]) continue;
        int d = distance(q, goal);
        int sc = d * 8 + (baseBlocked[q] ? 100 : 0);
        if (stopWithin && d <= stopRadius) sc -= 20;
        if (sc < bestScore) {
            bestScore = sc;
            p1 = q;
        }
        if (d < bestD) bestD = d;
    }
    if (p1 < 0) return 0;
    if (distance(p1, goal) >= distance(pos, goal) && !(stopWithin && distance(p1, goal) <= stopRadius)) {
        computeCellField(*fieldPtr, goal, 0);
        useField = true;
        p1 = oneStepAlong(*fieldPtr, pos, goal, occ, stopWithin, stopRadius);
        if (p1 < 0) return 0;
    }
    first = p1;
    second = -1;
    if (maxSteps >= 2 && !stopsMovement(o, p1)) {
        int p2 = -1;
        if (useField) {
            occ[p1] = 1;
            p2 = oneStepAlong(*fieldPtr, p1, goal, occ, stopWithin, stopRadius);
            occ[p1] = 0;
        } else {
            int bd = distance(p1, goal);
            int bs = INF;
            for (int q : neighbors(p1)) {
                if (baseBlocked[q] || occ[q] || q == pos) continue;
                int d = distance(q, goal);
                int sc = d * 8;
                if (stopWithin && d <= stopRadius) sc -= 15;
                if (d <= bd) sc -= 6;
                if (sc < bs) { bs = sc; p2 = q; }
            }
        }
        if (p2 == pos) p2 = -1;
        if (p2 >= 0 && (stopWithin ? distance(p2, goal) <= distance(pos, goal) : distance(p2, goal) <= distance(pos, goal)))
            second = p2;
    }
    return p1 >= 0 ? 1 : 0;
}

int chooseRetreatStep(const Obs& o, int pos, int threat, int occ[], int maxSteps,
                      int& first, int& second) {
    first = second = -1;
    int best = -1, bestScore = -INF;
    int d0 = distance(pos, threat);
    for (int q : neighbors(pos)) {
        if (baseBlocked[q] || occ[q]) continue;
        int d = distance(q, threat);
        int score = d * 10;
        if (d > d0) score += 15;
        if (baseBlocked[q]) score -= 1000;
        if (score > bestScore) { bestScore = score; best = q; }
    }
    if (best < 0 || distance(best, threat) <= d0) return 0;
    first = best;
    if (maxSteps >= 2 && !stopsMovement(o, best)) {
        occ[best] = 1;
        int p2 = -1, ps = -INF;
        for (int q : neighbors(best)) {
            if (baseBlocked[q] || occ[q] || q == pos) continue;
            int score = distance(q, threat) * 10;
            if (score > ps) { ps = score; p2 = q; }
        }
        occ[best] = 0;
        if (p2 >= 0 && distance(p2, threat) > distance(best, threat))
            second = p2;
    }
    return 1;
}

bool trainOne(const Obs& o, Commands& c, const Building& trainer, int kind,
              int& budget, int& localPop, int& orderCount) {
    if (orderCount >= 511) return false;
    if (kind < Spear || kind > Trebuchet || !o.unlocked(kind)) return false;
    int price = prices[kind];
    if (budget < price) return false;
    if (localPop + weight(kind) > o.cap) return false;
    c.train(trainer.id, kind);
    ++orderCount;
    budget -= price;
    localPop += weight(kind);
    return true;
}

void doEconomy(const Obs& o, Commands& c, int& budget, int& orderCount,
               int& localPop, BuildReserve& reserved, int& reserveCost) {
    const int me = o.me;
    int base = (me < static_cast<int>(o.bases.size())) ? o.bases[me] : -1;
    int barracksTotal = countBuilding(o, me, Barracks, false);
    int barracksDone = countBuilding(o, me, Barracks, true);
    int collectorsTotal = countBuilding(o, me, Collector, false);
    int collectorsDone = countBuilding(o, me, Collector, true);
    int workshopsTotal = countBuilding(o, me, Workshop, false);
    int castlesTotal = countBuilding(o, me, Castle, false);
    int castlesDone = countBuilding(o, me, Castle, true);
    int academiesTotal = countBuilding(o, me, Academy, false);
    int academiesDone = countBuilding(o, me, Academy, true);
    int freeOres = freeOreCount(o, me);
    int knownOres = 0;
    for (const auto& m : o.ores) if (m.left > 0 && m.owner < 0) ++knownOres;
    int freeOreCandidates = 0;
    for (const auto& m : o.ores) {
        if (!valid(m.pos) || m.left == 0 || m.owner >= 0) continue;
        bool used = false;
        for (const auto& b : o.buildings)
            if (b.team == me && b.kind == Collector && b.ore == m.pos) { used = true; break; }
        if (!used) ++freeOreCandidates;
    }
    int aliveTeams = 0;
    for (int i = 0; i < static_cast<int>(o.alive.size()); ++i) if (o.alive[i]) ++aliveTeams;
    int baseThreat = countEnemyNearBase(o, me);
    int seenEnemy = 0;
    countRecentEnemy(o, me, nullptr, seenEnemy);
    int enemySites = 0, ownSites = 0;
    for (const auto& s : o.sites) {
        if (s.owner == me) ++ownSites;
        else if (s.owner >= 0) ++enemySites;
    }
    int ownArmyNow = countOwnArmy(o, me);
    int ownAllNow = 0;
    for (const auto& u : o.units) if (u.team == me) ++ownAllNow;
    int effNow = ownArmyNow + std::max(0, o.pop - ownAllNow);
    bool alarmed = (aliveTeams <= 2 && (baseThreat > 0 || seenEnemy >= 6 || enemySites >= 2)) ||
                   baseThreat > 0;
    int musterTarget = o.age >= 3 ? 20 : 16;
    bool muster = false;

    auto buildCollector = [&]() -> bool {
        int site = -1;
        const Ore* ore = chooseOre(o, reserved, site, me, 0);
        if (!ore || site < 0) return false;
        if (budget < prices[Collector]) return false;
        return issueBuild(o, c, Collector, site, ore->pos, budget, reserved, orderCount, memo, memo.prevBuildCount);
    };
    auto buildKind = [&](int kind, int anchor) -> bool {
        if (budget < prices[kind]) return false;
        int site = chooseBuildSite(o, kind, -1, reserved, anchor);
        if (site < 0) return false;
        return issueBuild(o, c, kind, site, -1, budget, reserved, orderCount, memo, memo.prevBuildCount);
    };

    reserveCost = 0;
    bool blockedSaving = false;

    if (o.age == 1) {
        if (o.upgrade == 0) {
            bool pending = false;
            if (barracksTotal == 0) {
                if (budget < prices[Barracks]) { reserveCost = prices[Barracks]; pending = true; }
                else if (buildKind(Barracks, base)) { reserveCost = 0; pending = true; }
            }
            if (!pending && collectorsTotal == 0 && freeOreCandidates > 0) {
                if (budget < prices[Collector]) { reserveCost = prices[Collector]; pending = true; }
                else if (buildCollector()) { reserveCost = 0; pending = true; }
            }
            if (!pending) {
                if (budget >= 280) {
                    c.upgrade(); ++orderCount; budget -= 280;
                    reserveCost = 0;
                } else {
                    reserveCost = 280;
                }
            }
        } else {
            bool pending = false;
            if (barracksTotal == 0) {
                if (budget < prices[Barracks]) { reserveCost = prices[Barracks]; pending = true; }
                else if (buildKind(Barracks, base)) { reserveCost = 0; pending = true; }
            }
            if (!pending && collectorsTotal == 0 && freeOreCandidates > 0) {
                if (budget < prices[Collector]) { reserveCost = prices[Collector]; pending = true; }
                else if (buildCollector()) { reserveCost = 0; pending = true; }
            }
            if (!pending) reserveCost = prices[Castle];
        }
    } else if (o.age == 2) {
        if (castlesTotal == 0) {
            if (budget >= prices[Castle]) {
                if (!buildKind(Castle, base)) reserveCost = prices[Castle];
            } else {
                reserveCost = prices[Castle];
            }
        } else if (o.upgrade == 0) {
            bool pending = false;
            if (barracksTotal == 0) {
                if (budget < prices[Barracks]) { reserveCost = prices[Barracks]; pending = true; }
                else if (buildKind(Barracks, base)) { reserveCost = 0; pending = true; }
            }
            if (!pending && collectorsTotal < 3 && freeOreCandidates > 0) {
                if (budget < prices[Collector]) { reserveCost = prices[Collector]; pending = true; }
                else if (buildCollector()) { reserveCost = 0; pending = true; }
            }
            if (!pending && countBuilding(o, me, Tower, false) < 1) {
                if (budget < prices[Tower]) { reserveCost = prices[Tower]; pending = true; }
                else if (buildKind(Tower, base)) { reserveCost = 0; pending = true; }
            }
            if (!pending && alarmed && barracksTotal < 2) {
                if (budget < prices[Barracks]) { reserveCost = prices[Barracks]; pending = true; }
                else if (buildKind(Barracks, base)) { reserveCost = 0; pending = true; }
            }
            if (!pending && alarmed && countBuilding(o, me, Tower, false) < 2) {
                if (budget < prices[Tower]) { reserveCost = prices[Tower]; pending = true; }
                else if (buildKind(Tower, base)) { reserveCost = 0; pending = true; }
            }
            if (!pending && muster) { reserveCost = 0; pending = true; }
            if (!pending) {
                if (budget >= 520 && castlesDone > 0) {
                    c.upgrade(); ++orderCount; budget -= 520;
                    reserveCost = 0;
                } else {
                    reserveCost = 520;
                }
            }
        } else {
            int threat = countEnemyNearBase(o, me);
            if (barracksTotal < 2) {
                int anchor = base;
                if (const Building* w = nearestOwnBuilding(o, me, Workshop, base, false)) anchor = w->pos;
                if (budget >= prices[Barracks]) buildKind(Barracks, anchor);
                reserveCost = prices[Barracks];
            } else if (countBuilding(o, me, Tower, false) < (alarmed ? 2 : 1) &&
                       (threat > 0 || o.round > 180)) {
                if (budget >= prices[Tower]) buildKind(Tower, base);
                reserveCost = prices[Tower];
            } else if (barracksTotal < 3) {
                int anchor = base;
                if (const Building* w = nearestOwnBuilding(o, me, Workshop, base, false)) anchor = w->pos;
                if (budget >= prices[Barracks]) buildKind(Barracks, anchor);
                reserveCost = prices[Barracks];
            } else if (workshopsTotal == 0) {
                int anchor = base;
                if (const Building* b = nearestOwnBuilding(o, me, Barracks, base, false)) anchor = b->pos;
                if (budget >= prices[Workshop]) buildKind(Workshop, anchor);
                reserveCost = prices[Workshop];
            } else if (collectorsTotal < 4 && freeOreCandidates > 0) {
                if (budget >= prices[Collector]) buildCollector();
                reserveCost = prices[Collector];
            } else {
                reserveCost = 0;
            }
        }
    } else {
        int threat = countEnemyNearBase(o, me);
        auto barracksAnchor = [&]() {
            if (const Building* w = nearestOwnBuilding(o, me, Workshop, base, false)) return w->pos;
            return base;
        };
        auto maintainArmyBase = [&](bool broad) {
            if (barracksTotal < 2 && budget >= prices[Barracks])
                return buildKind(Barracks, barracksAnchor());
            if (!broad) return false;
            if (countBuilding(o, me, Tower, false) < ((threat > 0 || o.age >= 3) ? 2 : 1) &&
                budget >= prices[Tower])
                return buildKind(Tower, base);
            if (o.age >= 3 && (o.mask & (1 << Powder))) {
                int cannonTarget = (threat > 0 || o.round >= 550) ? 2 : 1;
                if (countBuilding(o, me, Cannon, false) < cannonTarget &&
                    budget >= prices[Cannon])
                    return buildKind(Cannon, base);
            }
            if (barracksTotal < 4 && budget >= prices[Barracks])
                return buildKind(Barracks, barracksAnchor());
            if (workshopsTotal == 0 && budget >= prices[Workshop]) {
                int anchor = base;
                if (const Building* b = nearestOwnBuilding(o, me, Barracks, base, false)) anchor = b->pos;
                return buildKind(Workshop, anchor);
            }
            if (collectorsTotal < 8 && freeOreCandidates > 0 &&
                budget >= prices[Collector])
                return buildCollector();
            return false;
        };

        if (castlesTotal == 0) {
            if (budget >= prices[Castle]) {
                if (buildKind(Castle, base)) reserveCost = 0;
                else reserveCost = prices[Castle];
            } else {
                reserveCost = prices[Castle];
            }
        } else if (o.age >= 3 && (o.mask & (1 << Powder)) && baseThreat > 0 &&
                   countBuilding(o, me, Cannon, false) == 0) {
            if (budget < prices[Cannon]) {
                reserveCost = prices[Cannon];
            } else if (buildKind(Cannon, base)) {
                reserveCost = 0;
            } else {
                reserveCost = 0;
            }
        } else if (muster) {
            maintainArmyBase(true);
            reserveCost = 0;
        } else if (academiesTotal == 0) {
            if (!maintainArmyBase(false)) {
                bool made = false;
                if (budget >= prices[Academy]) made = buildKind(Academy, base);
                reserveCost = made ? 0 : prices[Academy];
            }
        } else if (o.research < 0) {
            int tech = chooseResearch(o, me);
            if (tech >= 0) {
                int cost = tech_price(tech);
                if (maintainArmyBase(false)) {
                    reserveCost = cost;
                } else if (academiesDone > 0 && budget >= cost && o.can_research(tech)) {
                    c.research(tech); ++orderCount; budget -= cost; reserveCost = 0;
                } else {
                    reserveCost = cost;
                }
            } else {
                maintainArmyBase(true);
                if (castlesTotal < 2 && budget >= prices[Castle] + 180)
                    buildKind(Castle, base);
                reserveCost = 0;
            }
        } else {
            maintainArmyBase(true);
            if (castlesTotal < 2 && budget >= prices[Castle] + 220)
                buildKind(Castle, base);
            reserveCost = 0;
        }
    }

    int enemyThreat = countEnemyNearBase(o, me);
    int army = countOwnArmy(o, me);
    int ownAll = 0;
    for (const auto& u : o.units) if (u.team == me) ++ownAll;
    int queued = std::max(0, o.pop - ownAll);
    int effectiveArmy = army + queued;

    for (const auto& b : o.buildings) {
        if (b.team != me || b.left != 0 || b.hp <= 0) continue;
        if (b.kind != Barracks && b.kind != Castle) continue;
        int freeSlots = 5 - std::max(0, b.queue);
        if (freeSlots <= 0) continue;
        int maxAdd = std::min(freeSlots, reserveCost > 0 ? 1 : 2);
        for (int s = 0; s < maxAdd; ++s) {
            if (muster && effectiveArmy >= musterTarget) break;
            int kind = chooseTrainKind(o, me, orderCount + s + b.id);
            int price = prices[kind];
            if (reserveCost > 0) {
                int phaseFloor = 4;
                if (o.age == 1) phaseFloor = 5;
                else if (o.age == 2) {
                    if (castlesTotal == 0) phaseFloor = 4;
                    else if (reserveCost >= 500) phaseFloor = 8;
                    else phaseFloor = 7;
                } else if (o.age >= 3) {
                    phaseFloor = 10;
                }
                if (enemyThreat > 0) {
                    if (o.age >= 3) phaseFloor += std::min(8, enemyThreat * 3);
                    else if (reserveCost >= 500) phaseFloor += std::min(4, enemyThreat * 2);
                    else phaseFloor += std::min(6, enemyThreat * 2);
                }
                int emergencyFloor = o.age == 1 ? 4 :
                    (aliveTeams > 2 ? 6 : (o.age == 2 ? 6 : 7));
                bool emergency = enemyThreat > 0 || effectiveArmy < emergencyFloor;
                bool canSpendSurplus = budget >= reserveCost + price;
                bool needArmy = effectiveArmy < phaseFloor;
                if (!canSpendSurplus && !(needArmy && emergency)) break;
            }
            if (localPop + weight(kind) > o.cap) break;
            if (!trainOne(o, c, b, kind, budget, localPop, orderCount)) break;
            effectiveArmy += weight(kind);
        }
    }
}

int maxUnitHealth(const Obs& o, int kind) {
    int base = health[kind];
    if ((o.mask & (1 << Veterans)) && kind >= Spear && kind <= Rider)
        return base * 5 / 4;
    return base;
}

int targetPriority(int kind) {
    if (kind == Trebuchet) return 16;
    if (kind == Ballista) return 15;
    if (kind == Medic) return 13;
    if (kind == Gunner) return 10;
    if (kind == Archer || kind == Rider) return 8;
    if (kind == Knight) return 6;
    if (kind == Sapper) return 5;
    if (kind == Spear) return 4;
    if (kind == Shield) return 3;
    if (kind == Scout) return 2;
    return 0;
}

double scoreUnitTarget(const Obs& o, const Unit& actor, const Unit& enemy, int role,
                       int goalPos, const Site* site) {
    int d = distance(actor.pos, enemy.pos);
    int r = unitRange(actor.kind, o);
    int leash = (role == 2) ? 20 : (role == 1 ? std::max(r + 5, 9) : std::max(r + 4, 8));
    if (d > leash) return -1e9;
    if (role == 2) {
        int base = o.bases[o.me];
        if (distance(enemy.pos, base) > 20 && d > r + 3) return -1e9;
    }
    if (site && distance(enemy.pos, site->pos) > 11 &&
        (site->second < 0 || distance(enemy.pos, site->second) > 11) && d > r + 2)
        return -1e9;
    double sc = 28.0 - d * 2.1 + targetPriority(enemy.kind) * 1.4;
    int mine = unitAttack(actor.kind, o);
    int dealt = counterDamage(actor.kind, enemy.kind, mine);
    int taken = counterDamage(enemy.kind, actor.kind, unitAttack(enemy.kind, o));
    sc += (dealt - mine) * 0.20;
    sc -= (taken - unitAttack(enemy.kind, o)) * 0.10;
    sc -= enemy.hp * 0.035;
    if ((actor.kind == Knight || actor.kind == Rider) &&
        (enemy.kind == Ballista || enemy.kind == Trebuchet || enemy.kind == Medic))
        sc += 7.0;
    if (enemy.hp <= std::max(1, dealt)) sc += 12.0;
    else if (enemy.hp <= std::max(1, dealt * 2)) sc += 6.0;
    if (enemy.hp * 4 <= maxUnitHealth(o, enemy.kind)) sc += 5.0;
    if (enemy.ready == 0 && isRanged(enemy.kind)) sc += 1.5;
    if (goalPos >= 0 && distance(enemy.pos, goalPos) + d < distance(actor.pos, goalPos) * 2)
        sc += 1.5;
    return sc;
}

double buildingScore(const Obs& o, const Building& b, int actorPos) {
    double sc = 30.0 - distance(actorPos, b.pos) * 1.4;
    if (b.kind == Base) sc += 15;
    if (b.kind == Tower || b.kind == Cannon) sc += 10;
    if (b.kind == Barracks) sc += 7;
    if (b.kind == Castle) sc += 9;
    if (b.kind == Collector) sc += 2;
    if (b.kind == Academy) sc += 6;
    if (b.kind == Workshop) sc += 5;
    if (b.left > 0) sc += 3;
    if (b.hp <= 60) sc += 4;
    return sc;
}

int pickNearestIndex(const std::vector<const Unit*>& pool, const std::vector<char>& assigned,
                     int pos1, int pos2, int maxDist) {
    int best = -1, bd = INF;
    for (int i = 0; i < static_cast<int>(pool.size()); ++i) {
        if (assigned[i]) continue;
        int d = distance(pool[i]->pos, pos1);
        if (pos2 >= 0) d = std::min(d, distance(pool[i]->pos, pos2));
        if (d < bd) { bd = d; best = i; }
    }
    if (maxDist >= 0 && bd > maxDist) return -1;
    return best;
}

int chooseScoutGoal(const Obs& o, int me, int pos, bool claimed[N]) {
    int best = -1, bd = INF;
    for (int p = 0; p < N; ++p) {
        if (!isOreTile(o.tiles[p]) || memo.oreVisited[p] || claimed[p]) continue;
        if (baseBlocked[p]) continue;
        int d = distance(pos, p);
        if (d < bd) { bd = d; best = p; }
    }
    if (best >= 0) {
        claimed[best] = true;
        return best;
    }
    for (int i = 0; i < static_cast<int>(o.sites.size()); ++i) {
        int sp = o.sites[i].pos;
        if (claimed[sp]) continue;
        int d = distance(pos, sp);
        if (d < bd) { bd = d; best = sp; }
    }
    if (best >= 0) {
        claimed[best] = true;
        return best;
    }
    for (int i = 0; i < static_cast<int>(o.bases.size()); ++i) {
        if (i == me || i >= static_cast<int>(o.alive.size()) || !o.alive[i]) continue;
        int d = distance(pos, o.bases[i]);
        if (d < bd) { bd = d; best = o.bases[i]; }
    }
    return best;
}

void act(const arena::Obs& o, arena::Commands& c) {
    const int me = o.me;
    if (o.round <= 1 || memo.me != me || memo.round > o.round + 20) {
        memo.seen.clear();
        std::fill(memo.blockedUntil, memo.blockedUntil + N, -1);
        std::fill(memo.oreVisited, memo.oreVisited + N, false);
        memo.prevBuildCount = 0;
    }
    memo.me = me;
    memo.round = o.round;

    for (int idx : o.failed) {
        for (int j = 0; j < memo.prevBuildCount; ++j) {
            if (memo.prevBuildIdx[j] == idx && valid(memo.prevBuildPos[j]))
                memo.blockedUntil[memo.prevBuildPos[j]] = o.round + 45;
        }
    }
    for (const auto& issue : o.issues) {
        if (issue.reason == Problem::Superseded || issue.reason == Problem::Stopped) continue;
        for (int j = 0; j < memo.prevBuildCount; ++j) {
            if (memo.prevBuildIdx[j] == issue.index && valid(memo.prevBuildPos[j]))
                memo.blockedUntil[memo.prevBuildPos[j]] = o.round + 45;
        }
    }
    memo.prevBuildCount = 0;

    for (const auto& m : o.ores) {
        if (valid(m.pos) && m.left != -1 && m.owner != -2)
            memo.oreVisited[m.pos] = true;
    }

    makeBaseBlocked(o);

    for (int i = 0; i < static_cast<int>(o.bases.size()) && i < 4; ++i) {
        if (i < static_cast<int>(o.alive.size()) && o.alive[i])
            computeCellField(fields[i], o.bases[i], 2);
        else
            fields[i].fill(INF);
    }
    for (int i = 0; i < static_cast<int>(o.sites.size()) && i < 3; ++i)
        computeSiteField(fields[4 + i], o.sites[i]);
    for (int i = static_cast<int>(o.sites.size()); i < 3; ++i) fields[4 + i].fill(INF);
    int ownBase = (me < static_cast<int>(o.bases.size())) ? o.bases[me] : -1;
    if (valid(ownBase)) computeCellField(fields[7], ownBase, 2);
    else fields[7].fill(INF);

    int orderCount = 0;
    int budget = o.money;
    int localPop = o.pop;
    int reserveCost = 0;
    BuildReserve reserved;
    doEconomy(o, c, budget, orderCount, localPop, reserved, reserveCost);

    std::vector<const Unit*> own;
    std::vector<const Unit*> enemies;
    std::vector<const Building*> enemyBuildings;
    int occ[N];
    std::fill(occ, occ + N, 0);
    for (const auto& u : o.units) {
        if (valid(u.pos)) occ[u.pos] = 1;
        if (u.team == me) own.push_back(&u);
        else enemies.push_back(&u);
    }
    for (const auto& b : o.buildings)
        if (b.team != me && b.hp > 0 && valid(b.pos)) enemyBuildings.push_back(&b);

    int aliveTeams = 0;
    for (int i = 0; i < static_cast<int>(o.alive.size()); ++i) if (o.alive[i]) ++aliveTeams;
    bool ffa = aliveTeams > 2;

    int focusTeam = -1, focusDist = INF;
    for (int i = 0; i < static_cast<int>(o.bases.size()); ++i) {
        if (i == me || i >= static_cast<int>(o.alive.size()) || !o.alive[i]) continue;
        int d = valid(ownBase) ? distance(ownBase, o.bases[i]) : 0;
        if (d < focusDist) { focusDist = d; focusTeam = i; }
    }
    int focusPos = focusTeam >= 0 ? o.bases[focusTeam] : -1;

    int nOwn = static_cast<int>(own.size());
    std::vector<int> aimRole(nOwn, -1);
    std::vector<int> aimField(nOwn, -1);
    std::vector<int> aimGoal(nOwn, -1);
    std::vector<int> aimSite(nOwn, -1);
    std::vector<int> pool;
    for (int i = 0; i < nOwn; ++i) {
        int k = own[i]->kind;
        if (k == Scout) aimRole[i] = 3;
        else if (k == Medic) aimRole[i] = 4;
        else pool.push_back(i);
    }

    auto takeNearest = [&](int pos1, int pos2) -> int {
        int best = -1, bd = INF;
        for (int idx : pool) {
            if (aimRole[idx] != -1) continue;
            int d = distance(own[idx]->pos, pos1);
            if (pos2 >= 0) d = std::min(d, distance(own[idx]->pos, pos2));
            if (d < bd) { bd = d; best = idx; }
        }
        return best;
    };
    auto assign = [&](int idx, int role, int field, int goal, int site) {
        if (idx < 0) return false;
        aimRole[idx] = role;
        aimField[idx] = field;
        aimGoal[idx] = goal;
        aimSite[idx] = site;
        return true;
    };

    int threatCount = countEnemyNearBase(o, me);
    int ownBaseHp = -1, ownBaseMax = 1800;
    for (const auto& b : o.buildings) {
        if (b.team != me || b.kind != Base) continue;
        ownBaseMax = o.age == 1 ? 1800 : (o.age == 2 ? 2400 : 3200);
        if (valid(ownBase) && distance(b.pos, ownBase) <= 1) ownBaseHp = b.hp;
    }
    auto remainingCount = [&]() {
        int n = 0;
        for (int idx : pool) if (aimRole[idx] == -1) ++n;
        return n;
    };
    if (threatCount > 0 || (ownBaseHp >= 0 && ownBaseHp * 2 < ownBaseMax)) {
        int desired = std::min(remainingCount(), threatCount + 2);
        if (ownBaseHp >= 0 && ownBaseHp * 2 < ownBaseMax)
            desired = remainingCount();
        else if (ownBaseHp >= 0 && ownBaseHp * 3 < ownBaseMax * 2)
            desired = std::min(remainingCount(), threatCount * 2 + 2);
        if (threatCount >= 8) desired = remainingCount();
        for (int t = 0; t < desired; ++t) {
            int idx = takeNearest(ownBase, -1);
            if (!assign(idx, 2, 7, ownBase, -1)) break;
        }
    }

    for (int si = 0; si < static_cast<int>(o.sites.size()); ++si) {
        const Site& s = o.sites[si];
        if (s.owner != me) continue;
        int en = enemyUnitsNearSite(o, me, s, 4);
        if (en > 0) {
            int desired = 0;
            int poolN = static_cast<int>(pool.size());
            bool baseSafe = ownBaseHp < 0 || ownBaseHp * 2 > ownBaseMax;
            if (baseSafe) {
                if (en <= 2 && poolN >= en + 1)
                    desired = std::min(remainingCount(), en + 2);
                else if (en > 2 && poolN >= en + 4)
                    desired = std::min(remainingCount(), en + 3);
            }
            if (desired > 0) {
                for (int t = 0; t < desired; ++t) {
                    int idx = takeNearest(s.pos, s.second);
                    if (!assign(idx, 1, 4 + si, s.pos, si)) break;
                }
            }
        }
    }

    for (int si = 0; si < static_cast<int>(o.sites.size()); ++si) {
        const Site& s = o.sites[si];
        if (s.owner != me || enemyUnitsNearSite(o, me, s, 4) > 0) continue;
        int desired = (o.round >= 550 || (ffa && o.round >= 420)) ? 2 : 1;
        int already = 0;
        for (int j = 0; j < nOwn; ++j)
            if (aimRole[j] == 1 && aimSite[j] == si) ++already;
        desired = std::max(0, desired - already);
        int idx = takeNearest(s.pos, s.second);
        int d = idx >= 0 ? std::min(distance(own[idx]->pos, s.pos),
                                   s.second >= 0 ? distance(own[idx]->pos, s.second) : INF) : INF;
        if (idx >= 0 && (d <= 6 || (remainingCount() > 8 && d <= 12))) {
            assign(idx, 1, 4 + si, s.pos, si);
            if (desired > 1) {
                int idx2 = takeNearest(s.pos, s.second);
                if (idx2 >= 0 && distance(own[idx2]->pos, s.pos) <= 10)
                    assign(idx2, 1, 4 + si, s.pos, si);
            }
        }
    }

    int focusSite = -1;
    double bestSiteScore = -1e9;
    for (int si = 0; si < static_cast<int>(o.sites.size()); ++si) {
        const Site& s = o.sites[si];
        if (s.owner == me) continue;
        int en = enemyUnitsNearSite(o, me, s, 4);
        int d = valid(ownBase) ? distance(ownBase, s.pos) : 0;
        double sc = -d - en * 16.0;
        if (s.claim == me && s.progress > 0) sc += 35.0 + s.progress;
        if (s.owner < 0) sc += 55.0;
        if (sc > bestSiteScore) { bestSiteScore = sc; focusSite = si; }
    }

    if (focusSite >= 0) {
        const Site& s = o.sites[focusSite];
        int rem = remainingCount();
        int enNear = enemyUnitsNearSite(o, me, s, 5);
        int ownNear = ownUnitsNearSite(o, me, s, 5);
        int ownedSites = 0;
        int enemyOwned = 0;
        for (const auto& site : o.sites) {
            if (site.owner == me) ++ownedSites;
            else if (site.owner >= 0) ++enemyOwned;
        }
        int assaultThreshold = o.age == 1 ? 7 : (o.age == 2 ? 12 : 20);
        if (ffa) {
            if (o.round < 180) assaultThreshold = 3;
            else if (ownedSites > 0) assaultThreshold = ((o.mask & 7) == 7) ? 10 : 12;
            else assaultThreshold = (enemyOwned >= 2) ? 5 : 8;
            if (o.round >= 480) assaultThreshold = ownedSites > 0 ? 8 : 10;
            if (o.round >= 650) assaultThreshold = 8;
            assaultThreshold += o.round < 180 ? 1 : 3;
            if (assaultThreshold < 6) assaultThreshold = 6;
        } else {
            if (o.round < 180) assaultThreshold = 6;
            else if (ownedSites > 0) assaultThreshold = 8;
            else assaultThreshold = o.age == 2 ? 8 : 10;
            if ((o.mask & 7) == 7) assaultThreshold = 8;
            if (o.round >= 650) assaultThreshold = 6;
            if (assaultThreshold < 6) assaultThreshold = 6;
        }
        bool localAdvantage = ownNear > 0 && ownNear >= enNear + 2;
        bool invested = s.claim == me && s.progress >= 4;
        bool defendedSite = s.owner >= 0 || enNear > 0;
        int defenderPenalty = std::min(o.age >= 3 ? 12 : 6, enNear * 2);
        if (ffa && ownedSites == 0 && enemyOwned >= 2)
            defenderPenalty = std::min(6, enNear);
        bool numbersAdvantage = rem >= assaultThreshold + defenderPenalty;
        bool readyToPush = !defendedSite || localAdvantage || invested || numbersAdvantage;
        bool techDone = (o.mask & 7) == 7;
        bool switchToBase = techDone && !ffa && focusTeam >= 0 && defendedSite &&
                            static_cast<int>(pool.size()) >= 24 && o.round >= 450 &&
                            (ownBaseHp < 0 || ownBaseHp * 4 > ownBaseMax * 3);
        if (switchToBase) {
            int cap = o.age >= 3 ? 32 : 20;
            if (ffa) cap += 8;
            int send = std::min(rem, cap);
            for (int t = 0; t < send; ++t) {
                int idx = takeNearest(focusPos, -1);
                if (!assign(idx, 0, focusTeam, focusPos, -1)) break;
            }
            for (int t = send; t < rem; ++t) {
                int idx = takeNearest(ownBase, -1);
                if (!assign(idx, 2, 7, ownBase, -1)) break;
            }
        } else if (readyToPush) {
            int cap = o.age == 1 ? 10 : (o.age == 2 ? 20 : 32);
            if (ffa) cap += 8;
            int send = std::min(rem, cap);
            for (int t = 0; t < send; ++t) {
                int idx = takeNearest(s.pos, s.second);
                if (!assign(idx, 1, 4 + focusSite, s.pos, focusSite)) break;
            }
            for (int t = send; t < rem; ++t) {
                int idx = takeNearest(ownBase, -1);
                if (!assign(idx, 2, 7, ownBase, -1)) break;
            }
        } else {
            for (int t = 0; t < rem; ++t) {
                int idx = takeNearest(ownBase, -1);
                if (!assign(idx, 2, 7, ownBase, -1)) break;
            }
        }
    } else {
        for (int t = 0; t < 2; ++t) {
            int idx = takeNearest(ownBase, -1);
            if (idx < 0) break;
            if (distance(own[idx]->pos, ownBase) > 18) break;
            assign(idx, 2, 7, ownBase, -1);
        }
        int attackThreshold = o.age == 1 ? 16 : (o.age == 2 ? 24 : 36);
        if (ffa) attackThreshold += 10;
        if ((o.mask & 7) != 7) attackThreshold += 20;
        int rem = remainingCount();
        bool basePushSafe = ownBaseHp < 0 || ownBaseHp * 2 > ownBaseMax;
        if (focusTeam >= 0 && rem >= attackThreshold && basePushSafe) {
            int cap = o.age == 1 ? 10 : (o.age == 2 ? 18 : 34);
            if (ffa) cap += 8;
            int send = std::min(rem, cap);
            for (int t = 0; t < send; ++t) {
                int idx = takeNearest(focusPos, -1);
                if (!assign(idx, 0, focusTeam, focusPos, -1)) break;
            }
            for (int t = send; t < rem; ++t) {
                int idx = takeNearest(ownBase, -1);
                if (!assign(idx, 2, 7, ownBase, -1)) break;
            }
        } else {
            int anchorSi = 0;
            for (int si = 0; si < static_cast<int>(o.sites.size()); ++si)
                if (o.sites[si].owner == me) { anchorSi = si; break; }
            const Site& s = o.sites.empty() ? Site{} : o.sites[anchorSi];
            for (int t = 0; t < rem; ++t) {
                int idx = takeNearest(s.pos, s.second);
                if (s.pos >= 0) assign(idx, 1, 4 + anchorSi, s.pos, anchorSi);
                else assign(idx, 2, 7, ownBase, -1);
            }
        }
    }

    // UNIT_LOOP
    bool claimed[N];
    std::fill(claimed, claimed + N, false);
    auto commitStep = [&](int unitIdx, int p1, int p2) {
        if (p1 < 0 || orderCount >= 512) return;
        const Unit& u = *own[unitIdx];
        if (p2 >= 0) {
            c.step(u.id, p1, p2);
            occ[u.pos] = 0;
            occ[p2] = 1;
        } else {
            c.step(u.id, p1);
            occ[u.pos] = 0;
            occ[p1] = 1;
        }
        ++orderCount;
    };
    auto commitAttack = [&](const Unit& u, int targetId) -> bool {
        if (targetId < 0 || orderCount >= 512) return false;
        c.attack(u.id, targetId);
        ++orderCount;
        return true;
    };
    auto commitStepAttack = [&](int unitIdx, int p1, int p2, int targetId) -> bool {
        if (p1 < 0 || targetId < 0 || orderCount + 2 > 512) return false;
        const Unit& u = *own[unitIdx];
        c.step_attack(u.id, p1, targetId, p2);
        orderCount += 2;
        occ[u.pos] = 0;
        occ[p2 >= 0 ? p2 : p1] = 1;
        return true;
    };
    auto buildingEdges = [&](const Unit& u, const Building& b) {
        return std::max(0, distance(u.pos, b.pos) - (radius(b.kind) ? 1 : 0));
    };
    auto bestBuilding = [&](const Unit& u, int range) -> int {
        int best = -1;
        double bs = -1e9;
        for (int j = 0; j < static_cast<int>(enemyBuildings.size()); ++j) {
            const Building& b = *enemyBuildings[j];
            int ed = buildingEdges(u, b);
            if (ed > range) continue;
            if (u.kind == Trebuchet && distance(u.pos, b.pos) < 4) continue;
            double sc = buildingScore(o, b, u.pos);
            if (sc > bs) { bs = sc; best = j; }
        }
        return best;
    };

    for (int ui = 0; ui < nOwn; ++ui) {
        const Unit& u = *own[ui];
        if (u.hp <= 0 || aimRole[ui] < 0) continue;
        int role = aimRole[ui];
        int maxHp = maxUnitHealth(o, u.kind);

        if (role == 3) {
            int flee = -1, fleeD = 6;
            for (int j = 0; j < static_cast<int>(enemies.size()); ++j) {
                int d = distance(u.pos, enemies[j]->pos);
                if (d < fleeD) { fleeD = d; flee = j; }
            }
            if (flee >= 0) {
                int p1, p2;
                if (chooseRetreatStep(o, u.pos, enemies[flee]->pos, occ, 2, p1, p2))
                    commitStep(ui, p1, p2);
                continue;
            }
            int goal = chooseScoutGoal(o, me, u.pos, claimed);
            if (valid(goal) && distance(u.pos, goal) > 2) {
                int p1, p2;
                if (chooseMoveToward(o, u.pos, goal, 2, occ, true, 2, p1, p2))
                    commitStep(ui, p1, p2);
            }
            continue;
        }

        if (role == 4) {
            bool healNow = false;
            int hurt = -1, hurtScore = INF;
            int follow = -1, followDist = INF;
            for (int j = 0; j < nOwn; ++j) {
                const Unit& a = *own[j];
                if (a.id == u.id) continue;
                int d = distance(u.pos, a.pos);
                int mh = maxUnitHealth(o, a.kind);
                if (a.hp < mh && d <= 2) healNow = true;
                if (a.hp < mh && a.kind != Scout) {
                    int sc = d * 10 - (mh - a.hp);
                    if (sc < hurtScore) { hurtScore = sc; hurt = j; }
                }
                if (a.kind != Medic && a.kind != Scout && d < followDist) {
                    followDist = d;
                    follow = j;
                }
            }
            if (healNow) continue;
            int closeEnemy = -1, cd = 4;
            for (int j = 0; j < static_cast<int>(enemies.size()); ++j) {
                int d = distance(u.pos, enemies[j]->pos);
                if (d < cd) { cd = d; closeEnemy = j; }
            }
            if (closeEnemy >= 0 && cd <= 2) {
                int p1, p2;
                if (chooseRetreatStep(o, u.pos, enemies[closeEnemy]->pos, occ, 1, p1, p2))
                    commitStep(ui, p1, -1);
                continue;
            }
            int target = hurt >= 0 ? own[hurt]->pos : (follow >= 0 ? own[follow]->pos : -1);
            int stopR = hurt >= 0 ? 2 : 2;
            if (valid(target) && distance(u.pos, target) > stopR) {
                int p1, p2;
                if (chooseMoveToward(o, u.pos, target, 1, occ, true, stopR, p1, p2))
                    commitStep(ui, p1, -1);
            } else if (!valid(target) && valid(ownBase) && distance(u.pos, ownBase) > 7 && aimField[ui] >= 0) {
                if (fields[aimField[ui]][u.pos] > 0)
                    moveAlongField(o, c, u.id, u.kind, u.pos, fields[aimField[ui]], 1, occ, orderCount);
            }
            continue;
        }

        // COMBAT_UNIT
        int range = unitRange(u.kind, o);
        const Site* site = aimSite[ui] >= 0 ? &o.sites[aimSite[ui]] : nullptr;
        int bestT = -1;
        double bestTS = -1e8;
        for (int j = 0; j < static_cast<int>(enemies.size()); ++j) {
            int sc = 0;
            double val = scoreUnitTarget(o, u, *enemies[j], role, aimGoal[ui], site);
            if (val > bestTS) { bestTS = val; bestT = j; }
            (void)sc;
        }

        if (isSiege(u.kind)) {
            int immediate = -1;
            if (bestT >= 0) {
                int d = distance(u.pos, enemies[bestT]->pos);
                if (d <= range && (u.kind != Trebuchet || d >= 4)) immediate = bestT;
            }
            int bb = bestBuilding(u, range);
            if (u.ready == 0) {
                if (immediate >= 0) { commitAttack(u, enemies[immediate]->id); continue; }
                if (bb >= 0) { commitAttack(u, enemyBuildings[bb]->id); continue; }
            }
            bool enemyClose = false;
            for (const auto* e : enemies)
                if (distance(u.pos, e->pos) <= range + 2) { enemyClose = true; break; }
            for (const auto* b : enemyBuildings)
                if (distance(u.pos, b->pos) <= range + 2) { enemyClose = true; break; }
            if (u.ready > 0 && enemyClose) continue;

            int fld = aimField[ui];
            int goal = aimGoal[ui];
            if (role == 0 && valid(focusPos)) {
                int stopD = u.kind == Trebuchet ? 8 : 5;
                int dGoal = distance(u.pos, focusPos);
                bool seesTarget = !enemyBuildings.empty() || bestT >= 0;
                if (!seesTarget) stopD = std::min(stopD, 4);
                if (dGoal <= 3 && u.kind == Trebuchet) {
                    int p1, p2;
                    if (aimField[ui] >= 0 && chooseRetreatStep(o, u.pos, focusPos, occ, 1, p1, p2))
                        commitStep(ui, p1, -1);
                    continue;
                }
                if (dGoal <= stopD) continue;
            }
            if (fld >= 0 && fld < MAX_FIELDS && fields[fld][u.pos] > 0 && fields[fld][u.pos] < INF) {
                int p1, p2;
                if (role == 0 && valid(focusPos) &&
                    distance(u.pos, focusPos) <= (u.kind == Trebuchet ? 8 : 5) &&
                    (!enemyBuildings.empty() || bestT >= 0))
                    continue;
                if (bestT >= 0 && role != 1 && distance(u.pos, enemies[bestT]->pos) <= range + 5 &&
                    distance(u.pos, enemies[bestT]->pos) > range) {
                    if (chooseMoveToward(o, u.pos, enemies[bestT]->pos, 1, occ, true, range, p1, p2))
                        commitStep(ui, p1, -1);
                    else
                        moveAlongField(o, c, u.id, u.kind, u.pos, fields[fld], 1, occ, orderCount);
                } else {
                    moveAlongField(o, c, u.id, u.kind, u.pos, fields[fld], 1, occ, orderCount);
                }
            }
            continue;
        }

        if ((u.kind == Archer || u.kind == Gunner) && u.hp * 2 < maxHp && bestT >= 0) {
            int close = -1, closeD = 3;
            for (int j = 0; j < static_cast<int>(enemies.size()); ++j) {
                int d = distance(u.pos, enemies[j]->pos);
                if (d < closeD) { closeD = d; close = j; }
            }
            if (close >= 0 && closeD <= 2) {
                int p1, p2;
                if (chooseRetreatStep(o, u.pos, enemies[close]->pos, occ, 1, p1, p2)) {
                    commitStep(ui, p1, -1);
                    continue;
                }
            }
        }

        if (u.kind == Gunner && u.ready > 0) {
            int p1, p2;
            int closest = -1, cd = 5;
            for (int j = 0; j < static_cast<int>(enemies.size()); ++j) {
                int d = distance(u.pos, enemies[j]->pos);
                if (d < cd) { cd = d; closest = j; }
            }
            if (closest >= 0 && cd <= 2) {
                if (chooseRetreatStep(o, u.pos, enemies[closest]->pos, occ, 1, p1, p2))
                    commitStep(ui, p1, -1);
            } else if (aimField[ui] >= 0 && fields[aimField[ui]][u.pos] > 0 &&
                       fields[aimField[ui]][u.pos] < INF) {
                moveAlongField(o, c, u.id, u.kind, u.pos, fields[aimField[ui]], 1, occ, orderCount);
            }
            continue;
        }

        int bb = bestBuilding(u, range);
        bool preferBuilding = (u.kind == Sapper && bb >= 0);
        if (bestT >= 0) {
            const Unit& target = *enemies[bestT];
            int d = distance(u.pos, target.pos);
            if (d <= range && !preferBuilding) {
                if (u.kind == Rider && d <= 2 && u.hp * 2 < maxHp && role != 2) {
                    int p1, p2;
                    if (chooseRetreatStep(o, u.pos, target.pos, occ, 1, p1, p2)) {
                        if (distance(p1, target.pos) <= range) {
                            if (commitStepAttack(ui, p1, -1, target.id)) continue;
                        } else {
                            commitStep(ui, p1, -1);
                            continue;
                        }
                    }
                }
                commitAttack(u, target.id);
                continue;
            }
            if (d > range) {
                int p1 = -1, p2 = -1;
                int steps = unitFast(u.kind) ? 2 : 1;
                if (u.kind == Knight) {
                    chooseMoveToward(o, u.pos, target.pos, 2, occ, true, range, p1, p2);
                    if (p1 >= 0) {
                        int finalPos = p2 >= 0 ? p2 : p1;
                        if (distance(finalPos, target.pos) <= range)
                            commitStepAttack(ui, p1, p2, target.id);
                        else
                            commitStep(ui, p1, p2);
                    }
                    continue;
                }
                if (u.kind == Rider) {
                    if (d <= range + 1) {
                        chooseMoveToward(o, u.pos, target.pos, 1, occ, true, range, p1, p2);
                        if (p1 >= 0) {
                            if (distance(p1, target.pos) <= range)
                                commitStepAttack(ui, p1, -1, target.id);
                            else
                                commitStep(ui, p1, -1);
                        }
                        continue;
                    }
                    chooseMoveToward(o, u.pos, target.pos, 2, occ, true, range, p1, p2);
                    if (p1 >= 0) commitStep(ui, p1, p2);
                    continue;
                }
                chooseMoveToward(o, u.pos, target.pos, 1, occ, true, range, p1, p2);
                if (p1 >= 0) commitStep(ui, p1, -1);
                continue;
            }
        }

        if (bb >= 0) {
            commitAttack(u, enemyBuildings[bb]->id);
            continue;
        }

        int fld = aimField[ui];
        if (fld >= 0 && fld < MAX_FIELDS) {
            if (fields[fld][u.pos] > 0 && fields[fld][u.pos] < INF) {
                int steps = unitFast(u.kind) ? 2 : 1;
                moveAlongField(o, c, u.id, u.kind, u.pos, fields[fld], steps, occ, orderCount);
            }
        }
    }

    for (const auto& b : o.buildings) {
        if (b.team != me || b.left != 0 || b.hp <= 0) continue;
        int br = -1;
        if (b.kind == Tower) br = ranges[Tower];
        else if (b.kind == Castle) br = ranges[Castle];
        else if (b.kind == Cannon) br = ranges[Cannon];
        else if (b.kind == Base && o.age >= 2) br = 5;
        if (br < 0) continue;
        if ((o.mask & (1 << Powder)) && (b.kind == Tower || b.kind == Castle)) ++br;
        int best = -1;
        double bs = -1e9;
        for (int j = 0; j < static_cast<int>(enemies.size()); ++j) {
            int d = distance(b.pos, enemies[j]->pos);
            if (d > br) continue;
            double sc = 20.0 - d * 1.5 + targetPriority(enemies[j]->kind) * 1.8;
            if (enemies[j]->hp * 3 <= maxUnitHealth(o, enemies[j]->kind)) sc += 4.0;
            if (sc > bs) { bs = sc; best = j; }
        }
        if (best >= 0 && orderCount < 512) {
            c.attack(b.id, enemies[best]->id);
            ++orderCount;
        }
    }

    std::string note = "r" + std::to_string(o.round) + " a" + std::to_string(o.age) +
                       " m" + std::to_string(o.money) + " u" + std::to_string(nOwn) +
                       " e" + std::to_string(enemies.size()) + " c" +
                       std::to_string(countBuilding(o, me, Collector, true)) + " b" +
                       std::to_string(countBuilding(o, me, Barracks, true));
    c.think(note);
}
