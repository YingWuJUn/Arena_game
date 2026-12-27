#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

using namespace arena;

namespace {

constexpr int N = 2500;
constexpr int INF = 1000000000;
constexpr int MAX_FIELDS = 32;

struct BotState {
    bool inited = false;
    int lastAge = 0;
    int upgradeIssuedAge = 0;
    int researchTech = -1;
    int researchStart = -1;
    int scoutVisited = 0;
    int scoutEnemyIdx = 0;
    int patrolTick = 0;
    int oreRetry[2500] = {};
    int oreFailedOnce[2500] = {};
    int spendCredit = 0;
    int openingGrantAge = 0;
    bool startedAge2 = false;
};

BotState G;
char mapTiles[N];
unsigned char blockedCell[N];
unsigned char occFriend[N];
unsigned char occEnemy[N];

struct Field {
    int pos = -1;
    int extra = -1;
    int radius = 0;
    int mode = 0;
    int dist[N];
};
Field fields[MAX_FIELDS];
int fieldCount = 0;

struct Proposed {
    int kind;
    int pos;
    int ore;
};

void initMap(const Obs& o) {
    for (int i = 0; i < N; ++i) mapTiles[i] = o.tiles[i];
    for (int i = 0; i < N; ++i) {
        G.oreRetry[i] = 0;
        G.oreFailedOnce[i] = 0;
    }
    G.inited = true;
    G.startedAge2 = (o.age >= 2);
}

bool landTile(int p) {
    return mapTiles[p] == '.' || mapTiles[p] == '^';
}

bool terrainWalkable(int p) {
    return walkableTerrain(mapTiles[p]);
}

int footprintRadius(int kind) {
    return radius(kind);
}

int unitMaxHp(int kind, int mask) {
    if (kind >= Spear && kind <= Trebuchet) return veteranStat(kind, health[kind], mask);
    return health[kind];
}

int unitAttackRange(int kind, int mask) {
    int r = ranges[kind];
    if (mask & (1 << Powder)) {
        if (kind == Gunner || kind == Archer || kind == Rider) r += 1;
    }
    return r;
}

bool ownBuilding(const Building& b, int me) { return b.team == me; }

bool isCombatKind(int k) {
    return k >= Spear && k <= Trebuchet && k != Medic;
}

bool isSiegeKind(int k) {
    return k == Sapper || k == Ballista || k == Trebuchet;
}

bool standableStatic(int p) {
    return valid(p) && terrainWalkable(p) && !blockedCell[p];
}

void rebuildBlocked(const Obs& o) {
    for (int i = 0; i < N; ++i) blockedCell[i] = 0;
    for (const Building& b : o.buildings) {
        if (b.team == o.me && b.kind == Wall && b.left == 0) continue;
        int r = footprintRadius(b.kind);
        for (int p = 0; p < N; ++p) {
            if (distance(b.pos, p) <= r) blockedCell[p] = 1;
        }
    }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (o.alive[i]) {
            for (int p = 0; p < N; ++p) {
                if (distance(o.bases[i], p) <= 1) blockedCell[p] = 1;
            }
        }
    }
}

int addAttackField(const Obs& o, int pos, int rad, int targetId) {
    for (int i = 0; i < fieldCount; ++i) {
        if (fields[i].mode == 0 && fields[i].pos == pos && fields[i].radius == rad) return i;
    }
    if (fieldCount >= MAX_FIELDS) return -1;
    Field& f = fields[fieldCount];
    f.pos = pos;
    f.extra = targetId;
    f.radius = rad;
    f.mode = 0;
    for (int i = 0; i < N; ++i) f.dist[i] = INF;
    int queue[N];
    int qh = 0, qt = 0;
    for (int p = 0; p < N; ++p) {
        if (!standableStatic(p)) continue;
        int gap = distance(p, pos) - rad;
        if (gap == 1) {
            f.dist[p] = 0;
            queue[qt++] = p;
        }
    }
    while (qh < qt) {
        int u = queue[qh++];
        int nd = f.dist[u] + 1;
        const auto& nb = neighbors(u);
        for (int v : nb) {
            if (standableStatic(v) && f.dist[v] > nd) {
                f.dist[v] = nd;
                queue[qt++] = v;
            }
        }
    }
    return fieldCount++;
}

int addAreaField(const Obs& o, int pos, int extra, int areaRadius, int modeTag) {
    for (int i = 0; i < fieldCount; ++i) {
        if (fields[i].mode == modeTag && fields[i].pos == pos && fields[i].extra == extra && fields[i].radius == areaRadius) return i;
    }
    if (fieldCount >= MAX_FIELDS) return -1;
    Field& f = fields[fieldCount];
    f.pos = pos;
    f.extra = extra;
    f.radius = areaRadius;
    f.mode = modeTag;
    for (int i = 0; i < N; ++i) f.dist[i] = INF;
    int queue[N];
    int qh = 0, qt = 0;
    for (int p = 0; p < N; ++p) {
        if (!standableStatic(p)) continue;
        bool inArea = distance(p, pos) <= areaRadius;
        if (extra >= 0 && distance(p, extra) <= areaRadius) inArea = true;
        if (inArea) {
            f.dist[p] = 0;
            queue[qt++] = p;
        }
    }
    while (qh < qt) {
        int u = queue[qh++];
        int nd = f.dist[u] + 1;
        const auto& nb = neighbors(u);
        for (int v : nb) {
            if (standableStatic(v) && f.dist[v] > nd) {
                f.dist[v] = nd;
                queue[qt++] = v;
            }
        }
    }
    return fieldCount++;
}

int addPointField(const Obs& o, int pos) {
    for (int i = 0; i < fieldCount; ++i) {
        if (fields[i].mode == 2 && fields[i].pos == pos) return i;
    }
    if (fieldCount >= MAX_FIELDS) return -1;
    Field& f = fields[fieldCount];
    f.pos = pos;
    f.extra = -1;
    f.radius = 0;
    f.mode = 2;
    for (int i = 0; i < N; ++i) f.dist[i] = INF;
    int queue[N];
    int qh = 0, qt = 0;
    if (standableStatic(pos)) {
        f.dist[pos] = 0;
        queue[qt++] = pos;
    } else {
        for (int v : neighbors(pos)) {
            if (standableStatic(v)) {
                f.dist[v] = 0;
                queue[qt++] = v;
            }
        }
    }
    while (qh < qt) {
        int u = queue[qh++];
        int nd = f.dist[u] + 1;
        const auto& nb = neighbors(u);
        for (int v : nb) {
            if (standableStatic(v) && f.dist[v] > nd) {
                f.dist[v] = nd;
                queue[qt++] = v;
            }
        }
    }
    return fieldCount++;
}

bool sameProposedConflict(const Obs& o, int kind, int pos, int ore, const std::vector<Proposed>& props) {
    if (!o.can_build(kind, pos, ore)) return false;
    int r = footprintRadius(kind);
    for (const Proposed& b : props) {
        int rb = footprintRadius(b.kind);
        int gap = distance(pos, b.pos) - r - rb;
        int need = (r > 0 || rb > 0) ? 1 : 0;
        if (gap <= need) return false;
        if (kind == Collector && b.kind == Collector && ore == b.ore) return false;
    }
    return true;
}

bool placeCan(const Obs& o, int kind, int pos, int ore, const std::vector<Proposed>& props) {
    return sameProposedConflict(o, kind, pos, ore, props);
}

int nearestEnemyBaseDist(const Obs& o, int pos) {
    int best = 1000;
    for (size_t i = 0; i < o.bases.size(); ++i) {
        if (i == (size_t)o.me || (i < o.alive.size() && !o.alive[i])) continue;
        best = std::min(best, distance(pos, o.bases[i]));
    }
    return best;
}

int myBasePos(const Obs& o) {
    for (const Building& b : o.buildings) {
        if (b.team == o.me && b.kind == Base) return b.pos;
    }
    if (o.me >= 0 && o.me < (int)o.bases.size()) return o.bases[o.me];
    return 0;
}

int myBaseHp(const Obs& o) {
    for (const Building& b : o.buildings) {
        if (b.team == o.me && b.kind == Base) return b.hp;
    }
    return 0;
}

} // namespace

namespace {

struct Pending {
    int type = 0; // 4=build, 5=train, 7=upgrade, 8=research
    int a = 0;
    int b = 0;
    int c = 0;
};

Pending prevOrders[512];
Pending nowOrders[512];
int prevOrderCount = 0;
int nowOrderCount = 0;

void recordOrder(int type, int a = 0, int b = 0, int c = 0) {
    if (nowOrderCount < 512) nowOrders[nowOrderCount++] = {type, a, b, c};
}

void processPreviousIssues(const Obs& o) {
    for (int idx : o.failed) {
        if (idx < 0 || idx >= prevOrderCount) continue;
        const Pending& p = prevOrders[idx];
        if (p.type == 4) {
            if (p.a == Collector && valid(p.c)) G.oreRetry[p.c] = o.round + 14;
            else if (valid(p.b)) G.oreRetry[p.b] = o.round + 18;
        }
    }
}

bool canPay(int budget, int cost) { return budget >= cost; }

int countOwn(const Obs& o, int kind) {
    int n = 0;
    for (const Building& b : o.buildings) {
        if (b.team == o.me && b.kind == kind) ++n;
    }
    return n;
}

int countOwnDone(const Obs& o, int kind) {
    int n = 0;
    for (const Building& b : o.buildings) {
        if (b.team == o.me && b.kind == kind && b.left == 0 && b.hp > 0) ++n;
    }
    return n;
}

bool ownBuildingAt(const Obs& o, int pos, int kind) {
    for (const Building& b : o.buildings) {
        if (b.team == o.me && b.kind == kind && b.pos == pos) return true;
    }
    return false;
}

int pickCollectorSpot(const Obs& o, std::vector<Proposed>& props, int base) {
    int bestCenter = -1;
    int bestOre = -1;
    int bestScore = INF;
    for (const Ore& m : o.ores) {
        if (m.left == 0 || m.owner >= 0) continue;
        if (o.round < G.oreRetry[m.pos]) continue;
        if (!valid(m.pos)) continue;
        for (int p : neighbors(m.pos)) {
            if (!landTile(p)) continue;
            if (o.round < G.oreRetry[p]) continue;
            if (!placeCan(o, Collector, p, m.pos, props)) continue;
            int score = distance(p, base) * 18 + distance(p, m.pos) * 2;
            score += o.round >= G.oreFailedOnce[m.pos] ? 40 : 0;
            if (m.left < 0) score += 20;
            else score -= std::min(900, m.left) / 30;
            if (mapTiles[m.pos] == '*') score -= 10;
            if (score < bestScore) {
                bestScore = score;
                bestCenter = p;
                bestOre = m.pos;
            }
        }
    }
    (void)bestCenter;
    return bestOre < 0 ? -1 : (bestScore >= 0 ? bestOre : -1);
}

bool tryPlaceAtOre(const Obs& o, int ore, std::vector<Proposed>& props, int base, int& outPos) {
    int bestCenter = -1;
    int bestScore = INF;
    for (int p : neighbors(ore)) {
        if (!landTile(p)) continue;
        if (o.round < G.oreRetry[p]) continue;
        if (!placeCan(o, Collector, p, ore, props)) continue;
        int score = distance(p, base) * 18;
        if (score < bestScore) {
            bestScore = score;
            bestCenter = p;
        }
    }
    if (bestCenter < 0) return false;
    outPos = bestCenter;
    return true;
}

int pickBuildingSpot(const Obs& o, int kind, std::vector<Proposed>& props, int base, int desiredMin, int desiredMax) {
    int best = -1;
    int bestScore = INF;
    int r = footprintRadius(kind);
    int minDist = 0;
    for (const Building& b : o.buildings) {
        if (b.team == o.me && b.kind == kind) minDist = std::max(minDist, distance(b.pos, base));
    }
    for (int p = 0; p < N; ++p) {
        if (!landTile(p)) continue;
        if (o.round < G.oreRetry[p]) continue;
        int db = distance(p, base);
        if (db > 30) continue;
        if (!placeCan(o, kind, p, -1, props)) continue;
        int target = std::max(minDist + 2, desiredMin);
        target = std::min(target, desiredMax);
        int score = std::abs(db - target) * 14 + db;
        score += (mapTiles[p] == '^' ? -3 : 0);
        int enemyD = nearestEnemyBaseDist(o, p);
        score += std::max(0, 14 - enemyD) * 8;
        if (score < bestScore) {
            bestScore = score;
            best = p;
        }
    }
    return best;
}

int countFreeBarracksSites(const Obs& o, int base) {
    int chosen[8];
    int count = 0;
    for (int p = 0; p < N && count < 8; ++p) {
        if (distance(p, base) > 18) continue;
        if (!o.can_build(Barracks, p, -1)) continue;
        bool overlaps = false;
        for (int i = 0; i < count; ++i) {
            if (distance(p, chosen[i]) < 4) { overlaps = true; break; }
        }
        if (!overlaps) chosen[count++] = p;
    }
    return count;
}

int defensiveWallDemand(const Obs& o) {
    int n = 0;
    for (const Unit& u : o.units) {
        if (u.team != o.me && isCombatKind(u.kind)) {
            int d = distance(u.pos, myBasePos(o));
            if (d <= 7) n += 2 - d / 4;
        }
    }
    return n;
}

void doEconomy(const Obs& o, Commands& c, bool savingMode, std::vector<Proposed>& props, int& budget) {
    const int base = myBasePos(o);
    const int collectorsUnfinished = countOwn(o, Collector);
    const int collectorsDone = countOwnDone(o, Collector);
    const int barracks = countOwn(o, Barracks);
    const int castles = countOwn(o, Castle);
    const int academies = countOwn(o, Academy);

    int desiredCollectors = 2;
    if (o.round > 45) desiredCollectors = 4;
    if (o.round > 90) desiredCollectors = 6;
    if (o.age >= 2) desiredCollectors = std::max(desiredCollectors, 4);
    if (o.age >= 3) desiredCollectors = std::max(desiredCollectors, 8);
    if (o.age == 1) desiredCollectors = std::min(desiredCollectors, 3);
    if (savingMode) {
        if (o.bases.size() >= 3) {
            if (o.age == 1) desiredCollectors = std::min(desiredCollectors, 2);
            else desiredCollectors = std::min(desiredCollectors, o.age == 2 ? 4 : 7);
        } else if (o.age == 1) {
            desiredCollectors = std::min(desiredCollectors, 2);
        } else {
            desiredCollectors = collectorsUnfinished;
        }
    }

    bool primaryBuildingNeed = (o.age == 2 && castles == 0) ||
                               (o.age >= 3 && academies == 0) ||
                               (o.age >= 3 && !(o.mask & (1 << Powder)));
    int collectorBuildsThisTurn = 0;
    int maxCollectorBuilds = (o.money > 190) ? 2 : 1;
    while (!primaryBuildingNeed &&
           collectorsUnfinished + collectorBuildsThisTurn < desiredCollectors &&
           collectorBuildsThisTurn < maxCollectorBuilds &&
           (savingMode ? budget >= prices[Collector] : budget >= prices[Collector] + 90)) {
        int bestOre = -1;
        int bestCenter = -1;
        int bestScore = INF;
        for (const Ore& m : o.ores) {
            if (m.left == 0 || m.owner >= 0) continue;
            if (o.round < G.oreRetry[m.pos]) continue;
            if (!valid(m.pos)) continue;
            for (int p : neighbors(m.pos)) {
                if (!landTile(p)) continue;
                if (o.round < G.oreRetry[p]) continue;
                if (!placeCan(o, Collector, p, m.pos, props)) continue;
                int score = distance(p, base) * 18;
                if (m.left < 0) score += 20;
                else score -= std::min(900, m.left) / 30;
                if (mapTiles[m.pos] == '*') score -= 12;
                if (score < bestScore) {
                    bestScore = score;
                    bestOre = m.pos;
                    bestCenter = p;
                }
            }
        }
        if (bestOre < 0) break;
        c.build(Collector, bestCenter, bestOre);
        recordOrder(4, Collector, bestCenter, bestOre);
        props.push_back({Collector, bestCenter, bestOre});
        budget -= prices[Collector];
        ++collectorBuildsThisTurn;
    }

    bool emergencyProducer = (G.startedAge2 || o.age >= 3) && castles == 0;
    int freeBigSites = (o.age >= 2 && barracks == 0) ? countFreeBarracksSites(o, base) : 0;
    int reserveBigForAcademy = academies == 0 ? 1 : 0;
    bool spareForBarracks = freeBigSites >= 1 + reserveBigForAcademy;
    if (barracks == 0 && (castles > 0 || emergencyProducer) && (!savingMode || spareForBarracks || emergencyProducer) && canPay(budget, prices[Barracks])) {
        int pos = pickBuildingSpot(o, Barracks, props, base, 4, 7);
        if (pos >= 0) {
            c.build(Barracks, pos, -1);
            recordOrder(4, Barracks, pos, -1);
            props.push_back({Barracks, pos, -1});
            budget -= prices[Barracks];
        }
    }

    int desiredBarracks = savingMode ? 0 : 1;
    if (!savingMode && o.age >= 2 && o.round > 45) desiredBarracks = 2;
    if (!savingMode && o.age >= 3 && o.round > 90) desiredBarracks = 3;
    if (barracks < desiredBarracks && canPay(budget, prices[Barracks] + 70)) {
        int pos = pickBuildingSpot(o, Barracks, props, base, 5, 10);
        if (pos >= 0) {
            c.build(Barracks, pos, -1);
            recordOrder(4, Barracks, pos, -1);
            props.push_back({Barracks, pos, -1});
            budget -= prices[Barracks];
        }
    }

    if (o.age >= 2 && castles == 0 && canPay(budget, prices[Castle])) {
        int pos = pickBuildingSpot(o, Castle, props, base, 4, 8);
        if (pos >= 0) {
            c.build(Castle, pos, -1);
            recordOrder(4, Castle, pos, -1);
            props.push_back({Castle, pos, -1});
            budget -= prices[Castle];
        }
    }

    int desiredCastles = 1;
    if (!savingMode && o.age >= 3 && o.round > 75) desiredCastles = 2;
    if (o.age >= 2 && castles < desiredCastles && canPay(budget, prices[Castle] + 60)) {
        int pos = pickBuildingSpot(o, Castle, props, base, 7, 12);
        if (pos >= 0) {
            c.build(Castle, pos, -1);
            recordOrder(4, Castle, pos, -1);
            props.push_back({Castle, pos, -1});
            budget -= prices[Castle];
        }
    }

    if (o.age >= 3 && academies == 0 && canPay(budget, prices[Academy])) {
        int pos = pickBuildingSpot(o, Academy, props, base, 6, 11);
        if (pos >= 0) {
            c.build(Academy, pos, -1);
            recordOrder(4, Academy, pos, -1);
            props.push_back({Academy, pos, -1});
            budget -= prices[Academy];
        }
    }

    if (!savingMode && o.age >= 2 && countOwn(o, Workshop) == 0 && canPay(budget, prices[Workshop] + 70)) {
        int pos = pickBuildingSpot(o, Workshop, props, base, 4, 7);
        if (pos >= 0) {
            c.build(Workshop, pos, -1);
            recordOrder(4, Workshop, pos, -1);
            props.push_back({Workshop, pos, -1});
            budget -= prices[Workshop];
        }
    }

    if (o.age >= 2 && countOwn(o, Tower) < (savingMode ? 1 : 2) && canPay(budget, prices[Tower] + (savingMode ? 0 : 70))) {
        int pos = pickBuildingSpot(o, Tower, props, base, 3, 5);
        if (pos >= 0) {
            c.build(Tower, pos, -1);
            recordOrder(4, Tower, pos, -1);
            props.push_back({Tower, pos, -1});
            budget -= prices[Tower];
        }
    }

    if (!savingMode && o.age >= 3 && (o.mask & (1 << Powder)) && countOwn(o, Cannon) == 0 && canPay(budget, prices[Cannon] + 70)) {
        int pos = pickBuildingSpot(o, Cannon, props, base, 3, 5);
        if (pos >= 0) {
            c.build(Cannon, pos, -1);
            recordOrder(4, Cannon, pos, -1);
            props.push_back({Cannon, pos, -1});
            budget -= prices[Cannon];
        }
    }

    int desiredWalls = std::min(6, defensiveWallDemand(o));
    int walls = countOwn(o, Wall);
    if (!savingMode && o.age >= 2 && walls < desiredWalls && canPay(budget, prices[Wall] + 70)) {
        int placed = 0;
        for (int p = 0; p < N && placed < 2; ++p) {
            if (distance(p, base) > 8 || distance(p, base) < 3) continue;
            if (!placeCan(o, Wall, p, -1, props)) continue;
            if (distance(p, base) > 7) continue;
            c.build(Wall, p, -1);
            recordOrder(4, Wall, p, -1);
            props.push_back({Wall, p, -1});
            budget -= prices[Wall];
            ++placed;
            if (!canPay(budget, prices[Wall])) break;
        }
    }
}

int seedForKnight(const Obs& o) {
    return (o.round + (o.me * 11)) & 1;
}

int chooseUnitKind(const Obs& o, int seed) {
    int t = (seed + o.round * 7) % 100;
    int enemyInfantry = 0, enemyRanged = 0, enemyCav = 0;
    for (const Unit& u : o.units) {
        if (u.team == o.me) continue;
        if (u.kind == Spear || u.kind == Shield || u.kind == Sapper) ++enemyInfantry;
        else if (u.kind == Archer || u.kind == Rider || u.kind == Gunner) ++enemyRanged;
        else if (u.kind == Knight) ++enemyCav;
    }
    int enemyTotal = enemyInfantry + enemyRanged + enemyCav;
    bool cavHeavy = enemyCav >= 3 && enemyCav * 3 >= enemyTotal;
    bool rangedHeavy = enemyRanged >= 3 && enemyRanged * 2 >= enemyTotal;
    if (o.age >= 3 && (o.mask & (1 << Powder))) {
        if (cavHeavy) {
            if (t < 34) return Spear;
            if (t < 58) return Gunner;
            if (t < 74) return Knight;
            if (t < 86) return Shield;
            if (t < 91) return Archer;
            if (t < 95) return Rider;
            if (t < 97) return Ballista;
            if (t < 98) return Trebuchet;
            return Medic;
        }
        if (rangedHeavy) {
            if (t < 45) return Knight;
            if (t < 65) return Shield;
            if (t < 85) return Gunner;
            if (t < 89) return Archer;
            if (t < 92) return Rider;
            if (t < 96) return Ballista;
            if (t < 98) return Trebuchet;
            return Medic;
        }
        if (t < 10) return Spear;
        if (t < 36) return Gunner;
        if (t < 60) return Knight;
        if (t < 70) return Rider;
        if (t < 80) return Archer;
        if (t < 88) return Shield;
        if (t < 94) return Ballista;
        if (t < 96) return Medic;
        return Trebuchet;
    }
    if (o.age >= 2) {
        if (cavHeavy) {
            if (t < 38) return Spear;
            if (t < 64) return Archer;
            if (t < 78) return Knight;
            if (t < 90) return Ballista;
            if (t < 95) return Rider;
            return Medic;
        }
        if (rangedHeavy) {
            if (t < 34) return Knight;
            if (t < 58) return Shield;
            if (t < 74) return Archer;
            if (t < 84) return Spear;
            if (t < 92) return Rider;
            if (t < 96) return Medic;
            return Ballista;
        }
        if (t < 18) return Knight;
        if (t < 48) return Archer;
        if (t < 62) return Spear;
        if (t < 72) return Rider;
        if (t < 80) return Shield;
        if (t < 92) return Ballista;
        if (t < 97) return Medic;
        return Sapper;
    }
    if (enemyCav >= 2 && t < 28) return Spear;
    if (enemyInfantry > enemyRanged && t < 24) return Archer;
    if (t < 35) return Spear;
    if (t < 75) return Archer;
    if (t < 88) return Shield;
    if (t < 92) return Scout;
    if (t < 96) return Medic;
    return Sapper;
}

void doTraining(const Obs& o, Commands& c, int reserve, int& budget, int& usedPop) {
    int ownFood = 0;
    for (const Unit& u : o.units) {
        if (u.team == o.me && isCombatKind(u.kind)) {}
    }
    int ownScout = 0;
    for (const Unit& u : o.units) if (u.team == o.me && u.kind == Scout) ++ownScout;
    for (const Building& b : o.buildings) if (b.team == o.me && b.training == Scout && b.queue > 0) ++ownScout;
    for (const Building& b : o.buildings) {
        if (b.team == o.me && (b.kind == Barracks || b.kind == Castle) && b.left == 0) ++ownFood;
    }
    if (ownFood == 0) return;
    bool baseThreat = false;
    int nearCav = 0, nearRanged = 0, nearInf = 0, nearSiege = 0;
    int base = myBasePos(o);
    for (const Unit& e : o.units) {
        if (e.team == o.me || distance(e.pos, base) > 12) continue;
        baseThreat = true;
        if (e.kind == Knight) ++nearCav;
        else if (e.kind == Archer || e.kind == Rider || e.kind == Gunner) ++nearRanged;
        else if (e.kind == Ballista || e.kind == Trebuchet) ++nearSiege;
        else if (e.kind == Spear || e.kind == Shield || e.kind == Sapper) ++nearInf;
    }
    int index = 0;
    for (const Building& b : o.buildings) {
        if (b.team != o.me || (b.kind != Barracks && b.kind != Castle)) continue;
        if (b.left != 0 || b.hp <= 0) continue;
        int reserveForBuilding = reserve;
        if (b.queue >= 5) { ++index; continue; }
        int kind = chooseUnitKind(o, b.id * 13 + index * 7 + 3);
        if (ownScout == 0 && o.round < 110) { kind = Scout; ++ownScout; }
        else if (baseThreat && o.age <= 2) {
            int pick = (b.id * 7 + index * 13 + o.round) % 20;
            if (nearSiege > 0 && o.age >= 2) kind = pick < 15 ? Knight : Spear;
            else if (nearCav >= nearRanged && nearCav >= nearInf) kind = pick < 15 ? Spear : Archer;
            else if (nearRanged >= nearInf) kind = pick < 12 ? Shield : Archer;
            else kind = pick < 15 ? Archer : Spear;
        }
        int w = weight(kind);
        if (usedPop + w > o.cap) {
            if (usedPop + 1 > o.cap) break;
            kind = Spear;
            w = 1;
        }
        int cost = prices[kind];
        if (budget - cost < reserveForBuilding) { ++index; continue; }
        if (!o.unlocked(kind)) {
            kind = (o.age >= 2 && (seedForKnight(o) != 0)) ? Knight : Spear;
            if (!o.unlocked(kind)) kind = Spear;
            w = weight(kind);
            cost = prices[kind];
            if (usedPop + w > o.cap || budget < cost) { ++index; continue; }
        }
        c.train(b.id, kind);
        recordOrder(5, b.id, kind);
        budget -= cost;
        G.spendCredit = std::max(0, G.spendCredit - cost);
        usedPop += w;
        ++index;
    }
}

void doUpgradeAndResearch(const Obs& o, Commands& c, int reserve, int& budget) {
    if (o.age == 1 && o.upgrade == 0 && budget >= 280 && o.round >= 16) {
        c.upgrade();
        recordOrder(7);
        budget -= 280;
        return;
    }
    if (o.age == 2 && o.upgrade == 0 && budget >= 520 && countOwnDone(o, Castle) > 0) {
        c.upgrade();
        recordOrder(7);
        budget -= 520;
        return;
    }
    if (o.age >= 3 && countOwnDone(o, Academy) > 0 && o.research < 0) {
        int want = -1;
        int col = countOwnDone(o, Collector);
        if (!(o.mask & (1 << Powder)) && budget >= tech_price(Powder)) want = Powder;
        else if (!(o.mask & (1 << Mining)) && budget >= tech_price(Mining) && col >= 2) want = Mining;
        else if (!(o.mask & (1 << Veterans)) && budget >= tech_price(Veterans)) want = Veterans;
        if (want >= 0 && o.can_research(want)) {
            c.research(want);
            recordOrder(8, want);
            budget -= tech_price(want);
        }
    }
}

} // namespace

namespace {

struct TargetChoice {
    bool valid = false;
    int id = -1;
    int pos = -1;
    int kind = -1;
    bool building = false;
    int score = INF;
};

int floorDiv2(int v) {
    return v >= 0 ? v / 2 : (v - 1) / 2;
}

int cubeToPos(int q, int r) {
    int x = q + floorDiv2(r);
    int y = r;
    if (x < 0 || x >= 50 || y < 0 || y >= 50) return -1;
    return y * 50 + x;
}

void cubeCoords(int p, int& q, int& r, int& s) {
    q = axial(p);
    r = p / 50;
    s = -q - r;
}

bool hasLoS(const Obs& o, int a, int b) {
    if (a == b) return true;
    int q1, r1, s1, q2, r2, s2;
    cubeCoords(a, q1, r1, s1);
    cubeCoords(b, q2, r2, s2);
    int n = std::max({std::abs(q1 - q2), std::abs(r1 - r2), std::abs(s1 - s2)});
    if (n <= 1) return true;
    bool bothLow = (mapTiles[a] != '^' && mapTiles[b] != '^');
    for (int i = 1; i < n; ++i) {
        double t = double(i) / double(n);
        double qf = q1 + (q2 - q1) * t;
        double rf = r1 + (r2 - r1) * t;
        double sf = s1 + (s2 - s1) * t;
        int rq = int(std::llround(qf));
        int rr = int(std::llround(rf));
        int rs = int(std::llround(sf));
        int dq = std::abs(rq - qf), dr = std::abs(rr - rf), ds = std::abs(rs - sf);
        if (dq > dr && dq > ds) rq = -rr - rs;
        else if (dr > ds) rr = -rq - rs;
        else rs = -rq - rr;
        (void)rs;
        int p = cubeToPos(rq, rr);
        if (!valid(p)) return false;
        if (mapTiles[p] == '#') return false;
        if (bothLow && mapTiles[p] == 'T') return false;
    }
    return true;
}

int buildingAttackDamage(int kind, int mask) {
    int d = combatPower(kind, mask);
    if (kind == Sapper) d = veteranStat(Sapper, 54, mask);
    else if (kind == Ballista) {
        d = veteranStat(Ballista, 84, mask);
        if (mask & (1 << Powder)) d = d * 6 / 5;
    } else if (kind == Trebuchet) {
        d = 210;
        if (mask & (1 << Powder)) d = d * 6 / 5;
    } else if (kind == Archer || kind == Rider) d /= 2;
    else if (kind == Gunner) d = d * 3 / 4;
    return std::max(1, d);
}

int unitThreatScore(int kind) {
    switch (kind) {
        case Medic: return 26;
        case Sapper: return 14;
        case Ballista: return 55;
        case Trebuchet: return 60;
        case Gunner: return 32;
        case Rider: return 20;
        case Archer: return 24;
        case Knight: return 18;
        case Shield: return 12;
        case Spear: return 7;
        default: return 5;
    }
}

int buildingPriority(int kind) {
    switch (kind) {
        case Base: return -20;
        case Wall: return 1;
        case Barracks: return 3;
        case Academy: return 4;
        case Castle: return 4;
        case Collector: return 6;
        case Workshop: return 7;
        case Tower: return 9;
        case Cannon: return 10;
        default: return 18;
    }
}

bool canHitWith(const Obs& o, const Unit& u, int targetPos, int targetRadius, int maxRange, bool needLoS) {
    int gap = distance(u.pos, targetPos) - targetRadius;
    int minR = (u.kind == Trebuchet) ? 4 : 1;
    if (gap < minR || gap > maxRange) return false;
    if (needLoS && !hasLoS(o, u.pos, targetPos)) return false;
    return true;
}

TargetChoice pickBestTarget(const Obs& o, const Unit& u, int extraRange, bool includeBuildings, bool needLoS) {
    TargetChoice best;
    int range = unitAttackRange(u.kind, o.mask) + extraRange;
    bool siegeFocus = (u.kind == Sapper || u.kind == Ballista || u.kind == Trebuchet);
    for (const Unit& e : o.units) {
        if (e.team == o.me || e.hp <= 0) continue;
        if (!canHitWith(o, u, e.pos, 0, range, needLoS)) continue;
        int dmg = std::max(1, counterDamage(u.kind, e.kind, combatPower(u.kind, o.mask)));
        int shots = (e.hp + dmg - 1) / dmg;
        int score = shots * 12 + unitThreatScore(e.kind);
        score -= (e.kind == Sapper || e.kind == Medic) ? 2 : 0;
        if (siegeFocus) score += 75;
        int d = distance(u.pos, e.pos);
        score += d;
        if (score < best.score) {
            best = {true, e.id, e.pos, e.kind, false, score};
        }
    }
    if (!includeBuildings) return best;
    for (const Building& b : o.buildings) {
        if (b.team == o.me || b.hp <= 0) continue;
        int rad = footprintRadius(b.kind);
        if (!canHitWith(o, u, b.pos, rad, range, needLoS)) continue;
        int dmg = buildingAttackDamage(u.kind, o.mask);
        int shots = (b.hp + dmg - 1) / dmg;
        int score = shots * 5 + buildingPriority(b.kind) * 3;
        score += (u.kind == Trebuchet || u.kind == Ballista || u.kind == Sapper) ? -25 : 14;
        if (score < best.score) {
            best = {true, b.id, b.pos, b.kind, true, score};
        }
    }
    return best;
}

bool isOccupiedByOther(const Obs& o, int pos, int selfId) {
    for (const Unit& u : o.units) {
        if (u.id != selfId && u.pos == pos) return true;
    }
    return false;
}

bool cellFreeForMove(const Obs& o, int pos, int selfId) {
    if (!standableStatic(pos)) return false;
    return !isOccupiedByOther(o, pos, selfId);
}

bool findKnightApproach(const Obs& o, const Unit& u, int targetPos, int targetRadius, int& p1, int& p2) {
    int gapNow = distance(u.pos, targetPos) - targetRadius;
    if (gapNow <= 1) return false;
    int bestScore = INF;
    int bp1 = -1, bp2 = -1;
    const auto& n1 = neighbors(u.pos);
    for (int a : n1) {
        if (!cellFreeForMove(o, a, u.id)) continue;
        int gapA = distance(a, targetPos) - targetRadius;
        if (gapA <= 1) {
            int score = gapA * 10 + (a + u.id * 7 + o.round) % 5;
            if (score < bestScore) { bestScore = score; bp1 = a; bp2 = -1; }
        }
        const auto& n2 = neighbors(a);
        for (int b : n2) {
            if (!cellFreeForMove(o, b, u.id)) continue;
            int gapB = distance(b, targetPos) - targetRadius;
            if (gapB <= 1) {
                int score = gapB * 10 + (b + u.id * 7 + o.round) % 5;
                if (score < bestScore && (gapA > 1 || b == a)) {
                    bestScore = score; bp1 = a; bp2 = b;
                }
            }
        }
    }
    if (bp1 < 0) return false;
    p1 = bp1;
    p2 = bp2;
    return true;
}

bool findRiderApproach(const Obs& o, const Unit& u, const TargetChoice& t, int& p1) {
    int range = unitAttackRange(u.kind, o.mask);
    int bestScore = INF;
    int bestPos = -1;
    for (int p : neighbors(u.pos)) {
        if (!cellFreeForMove(o, p, u.id)) continue;
        int gap = distance(p, t.pos) - (t.building ? footprintRadius(t.kind) : 0);
        int minR = 1;
        if (gap < minR || gap > range) continue;
        if (!hasLoS(o, p, t.pos)) continue;
        int score = gap * 5 + (p + u.id * 11 + o.round) % 7;
        if (score < bestScore) {
            bestScore = score;
            bestPos = p;
        }
    }
    if (bestPos < 0) return false;
    p1 = bestPos;
    return true;
}

int fieldPriorityPenalty(const Obs& o, const Field& f) {
    if (f.mode == 0) {
        if (f.extra < 0) return -80;
        int kind = Wall;
        for (const Building& b : o.buildings) {
            if (b.id == f.extra) { kind = b.kind; break; }
        }
        return buildingPriority(kind) * 4;
    }
    if (f.mode == 1) return 0;
    if (f.mode == 2) return 12;
    return 20;
}

int chooseFieldForUnit(const Obs& o, const Unit& u, bool defensive, bool holdHome, const std::vector<int>& enemyFieldIndices) {
    int bestField = -1;
    int bestScore = INF;
    int base = myBasePos(o);
    bool siege = (u.kind == Ballista || u.kind == Trebuchet || u.kind == Sapper);
    if (u.kind == Scout) {
        bool anySite = false;
        for (int i = 0; i < fieldCount; ++i) {
            if (fields[i].mode != 1) continue;
            anySite = true;
            int d = fields[i].dist[u.pos];
            if (d >= INF) continue;
            bool visited = false;
            for (const Site& s : o.sites) {
                if (s.pos == fields[i].pos) {
                    visited = (G.scoutVisited & (1 << (&s - &o.sites[0]))) != 0;
                }
            }
            int score = d * 14 + (visited ? 70 : 0);
            if (score < bestScore) { bestScore = score; bestField = i; }
        }
        if (!anySite) {
            for (int i = 0; i < fieldCount; ++i) {
                if (fields[i].mode != 2) continue;
                int d = fields[i].dist[u.pos];
                if (d < INF && d * 12 + 10 < bestScore) { bestScore = d * 12 + 10; bestField = i; }
            }
        }
        return bestField;
    }
    if (defensive) {
        int enemyNearBase = -1;
        int bestD = 1000;
        for (int fi : enemyFieldIndices) {
            int d = fields[fi].dist[base];
            if (d < 22 && d < bestD) { bestD = d; enemyNearBase = fi; }
        }
        int baseMax = o.age == 1 ? 1800 : (o.age == 2 ? 2400 : 3200);
        bool critical = myBaseHp(o) * 10 < baseMax * 7;
        int recallDist = critical ? 60 : (holdHome || u.kind == Medic ? 32 : 0);
        if (enemyNearBase >= 0 && recallDist > 0 && distance(u.pos, base) <= recallDist) return enemyNearBase;
    }
    if (holdHome) {
        for (int i = 0; i < fieldCount; ++i) {
            if (fields[i].mode == 5) return i;
        }
    }
    if (!siege) {
        int nearestEnemyUnit = -1;
        int bestD = INF;
        for (int fi : enemyFieldIndices) {
            if (fields[fi].mode != 2) continue;
            int d = distance(u.pos, fields[fi].pos);
            int limit = (defensive && holdHome) ? 22 : (defensive ? 7 : 15);
            if (d <= limit && d * 10 < bestD) { bestD = d * 10; nearestEnemyUnit = fi; }
        }
        if (nearestEnemyUnit >= 0) return nearestEnemyUnit;
    }
    for (int i = 0; i < fieldCount; ++i) {
        if (fields[i].mode != 0) continue;
        int d = fields[i].dist[u.pos];
        if (d >= INF) continue;
        int score = d * 10 + fieldPriorityPenalty(o, fields[i]);
        if (score < bestScore) { bestScore = score; bestField = i; }
    }
    if (bestField >= 0) return bestField;
    for (int i = 0; i < fieldCount; ++i) {
        if (fields[i].mode != 1) continue;
        int d = fields[i].dist[u.pos];
        if (d < INF && d * 15 < bestScore) { bestScore = d * 15; bestField = i; }
    }
    if (bestField < 0) {
        for (int i = 0; i < fieldCount; ++i) {
            if (fields[i].dist[u.pos] < INF) { bestField = i; break; }
        }
    }
    return bestField;
}

void issueFieldMove(const Obs& o, const Unit& u, int fi, Commands& c) {
    if (fi < 0) return;
    const Field& f = fields[fi];
    int curD = f.dist[u.pos];
    if (curD == 0) return;
    if (curD >= INF) return;
    int speed = fast(u.kind) ? 2 : 1;
    int bestA = -1, bestB = -1;
    int bestD = curD;
    int bestTie = INF;
    const auto& n1 = neighbors(u.pos);
    for (int a : n1) {
        if (!cellFreeForMove(o, a, u.id)) continue;
        int da = f.dist[a];
        int tieA = (a * 17 + u.id * 31 + o.round * 7) % 97;
        if (da < bestD || (da == bestD && curD > 0 && da < curD && tieA < bestTie)) {
            if (da < bestD || (da < curD && tieA < bestTie)) {
                bestD = da; bestTie = tieA; bestA = a; bestB = -1;
            }
        }
        if (speed >= 2) {
            const auto& n2 = neighbors(a);
            for (int b : n2) {
                if (!cellFreeForMove(o, b, u.id)) continue;
                int db = f.dist[b];
                int tieB = (b * 17 + u.id * 31 + o.round * 7) % 97;
                if (db < bestD || (db < curD && db == bestD && tieB < bestTie)) {
                    bestD = db; bestTie = tieB; bestA = a; bestB = b;
                }
            }
        }
    }
    if (bestA < 0 || bestD >= curD) return;
    c.step(u.id, bestA, bestB);
}

void issueMedicAction(const Obs& o, const Unit& u, Commands& c) {
    for (const Unit& ally : o.units) {
        if (ally.team != o.me || ally.kind > Trebuchet) continue;
        int maxHp = unitMaxHp(ally.kind, o.mask);
        if (maxHp - ally.hp > 0 && distance(ally.pos, u.pos) <= 2) return;
    }
    int anchor = -1;
    int bestScore = INF;
    for (const Unit& ally : o.units) {
        if (ally.team != o.me || ally.id == u.id || ally.kind == Medic || ally.kind > Trebuchet) continue;
        int missing = unitMaxHp(ally.kind, o.mask) - ally.hp;
        int score = distance(ally.pos, u.pos) * 10 - missing / 3;
        if (score < bestScore) { bestScore = score; anchor = ally.pos; }
    }
    if (anchor < 0 || distance(u.pos, anchor) <= 2) return;
    int curD = distance(u.pos, anchor);
    int bestStep = -1;
    int bestD = curD;
    int bestTie = INF;
    for (int p : neighbors(u.pos)) {
        if (!cellFreeForMove(o, p, u.id)) continue;
        int d = distance(p, anchor);
        int tie = (p * 13 + u.id * 7 + o.round) % 31;
        if (d < bestD || (d == bestD && tie < bestTie)) {
            bestD = d; bestTie = tie; bestStep = p;
        }
    }
    if (bestStep >= 0 && bestD < curD) c.step(u.id, bestStep);
}

void issueCombatUnitAction(const Obs& o, const Unit& u, Commands& c, bool defensive, bool holdHome, const std::vector<int>& enemyFieldIndices) {
    int range = unitAttackRange(u.kind, o.mask);
    bool siege = (u.kind == Ballista || u.kind == Trebuchet || u.kind == Sapper);
    TargetChoice now = pickBestTarget(o, u, 0, true, true);
    if (u.kind == Trebuchet && u.ready > 0 && now.valid) return;
    if (now.valid) {
        c.attack(u.id, now.id);
        return;
    }
    if (u.kind == Knight) {
        TargetChoice near = pickBestTarget(o, u, 2, true, false);
        if (near.valid) {
            int p1, p2;
            if (findKnightApproach(o, u, near.pos, near.building ? footprintRadius(near.kind) : 0, p1, p2)) {
                c.step_attack(u.id, p1, near.id, p2);
                return;
            }
        }
    } else if (u.kind == Rider) {
        TargetChoice near = pickBestTarget(o, u, 1, true, false);
        if (near.valid) {
            int p1;
            if (findRiderApproach(o, u, near, p1)) {
                c.step_attack(u.id, p1, near.id);
                return;
            }
        }
    }
    bool squishyRanged = (u.kind == Archer || u.kind == Gunner || u.kind == Ballista || u.kind == Trebuchet);
    if (squishyRanged) {
        int minSafe = (u.kind == Ballista || u.kind == Trebuchet) ? 6 : 4;
        int bestFi = -1;
        int bestScore = INF;
        for (int fi = 0; fi < fieldCount; ++fi) {
            if (fields[fi].mode != 0 && fields[fi].mode != 2) continue;
            int d = fields[fi].dist[u.pos];
            if (d >= INF) continue;
            int enemyD = 99;
            bool tooClose = false;
            for (const Unit& e : o.units) {
                if (e.team == o.me) continue;
                int ed = distance(u.pos, e.pos);
                if (ed < enemyD) enemyD = ed;
                if (ed < minSafe && isCombatKind(e.kind)) tooClose = true;
            }
            if (tooClose) continue;
            int score = d * 10 + fieldPriorityPenalty(o, fields[fi]);
            if (fields[fi].mode == 2) score -= 3;
            if (score < bestScore) { bestScore = score; bestFi = fi; }
        }
        if (bestFi >= 0) {
            issueFieldMove(o, u, bestFi, c);
            return;
        }
        int retreat = -1;
        int bestRetreatDist = 0;
        for (int p : neighbors(u.pos)) {
            if (!cellFreeForMove(o, p, u.id)) continue;
            int nearD = 99;
            for (const Unit& e : o.units) {
                if (e.team == o.me) continue;
                nearD = std::min(nearD, distance(e.pos, p));
            }
            if (nearD > bestRetreatDist) { bestRetreatDist = nearD; retreat = p; }
        }
        if (retreat >= 0) { c.step(u.id, retreat); return; }
    }
    if (siege && (u.kind == Ballista || u.kind == Trebuchet)) {
        bool hasEnemyInRange = false;
        for (const Unit& e : o.units) {
            if (e.team == o.me) continue;
            if (canHitWith(o, u, e.pos, 0, range, true)) { hasEnemyInRange = true; break; }
        }
        if (hasEnemyInRange && u.ready > 0) return;
    }
    int fi = chooseFieldForUnit(o, u, defensive, holdHome, enemyFieldIndices);
    issueFieldMove(o, u, fi, c);
}

void buildFields(const Obs& o, std::vector<int>& enemyFieldIndices) {
    enemyFieldIndices.clear();
    int base = myBasePos(o);
    struct BChoice { int id; int pos; int kind; int score; };
    std::vector<BChoice> bs;
    for (const Building& b : o.buildings) {
        if (b.team == o.me) continue;
        int score = distance(b.pos, base) * 2 + buildingPriority(b.kind) * 20;
        if (b.kind == Base) score -= 500;
        bs.push_back({b.id, b.pos, b.kind, score});
    }
    std::sort(bs.begin(), bs.end(), [](const BChoice& a, const BChoice& b) { return a.score < b.score; });
    int addedB = 0;
    for (const BChoice& b : bs) {
        if (addedB >= 16) break;
        if (addAttackField(o, b.pos, footprintRadius(b.kind), b.id) >= 0) ++addedB;
    }
    struct UChoice { int id; int pos; int kind; int score; };
    std::vector<UChoice> us;
    for (const Unit& e : o.units) {
        if (e.team == o.me) continue;
        int score = distance(e.pos, base) + unitThreatScore(e.kind) * 2;
        us.push_back({e.id, e.pos, e.kind, score});
    }
    std::sort(us.begin(), us.end(), [](const UChoice& a, const UChoice& b) { return a.score < b.score; });
    int addedU = 0;
    for (const UChoice& e : us) {
        if (addedU >= 5) break;
        int fi = addPointField(o, e.pos);
        if (fi >= 0) {
            fields[fi].extra = e.id;
            fields[fi].mode = 2;
            enemyFieldIndices.push_back(fi);
            ++addedU;
        }
    }
    for (size_t i = 0; i < o.sites.size(); ++i) {
        const Site& s = o.sites[i];
        addAreaField(o, s.pos, s.second, 2, 1);
    }
    for (size_t i = 0; i < o.bases.size(); ++i) {
        if ((int)i == o.me || (i < o.alive.size() && !o.alive[i])) continue;
        int baseId = -1;
        for (const Building& b : o.buildings) {
            if (b.team != o.me && b.kind == Base && b.pos == o.bases[i]) { baseId = b.id; break; }
        }
        addAttackField(o, o.bases[i], 1, baseId >= 0 ? baseId : -1);
    }
    addAreaField(o, base, -1, 2, 5);
}

} // namespace

namespace {

int siteFieldIndex(const Obs& o, int siteIdx) {
    if (siteIdx < 0 || siteIdx >= (int)o.sites.size()) return -1;
    int sp = o.sites[siteIdx].pos;
    for (int i = 0; i < fieldCount; ++i) {
        if (fields[i].mode == 1 && fields[i].pos == sp) return i;
    }
    return -1;
}

bool eligibleGarrisonKind(int k) {
    return k == Scout || k == Spear || k == Shield || k == Archer || k == Knight || k == Rider || k == Gunner || k == Ballista;
}

void runSiteGarrisons(const Obs& o, Commands& c, bool frontDanger, const std::vector<int>& enemyFieldIndices, std::vector<int>& handled) {
    int army = 0;
    bool hasScout = false;
    for (const Unit& u : o.units) {
        if (u.team == o.me && isCombatKind(u.kind)) ++army;
        if (u.team == o.me && u.kind == Scout) hasScout = true;
    }
    if (army < 1 || o.sites.empty()) return;
    bool lateContest = (o.age >= 3 && (o.mask & (1 << Powder)) != 0);
    std::vector<int> used;
    bool ffaMode = o.bases.size() >= 3;
    int ownedSites = 0;
    for (const Site& s : o.sites) if (s.owner == o.me) ++ownedSites;
    int homeReserve = ffaMode ? (frontDanger ? 2 : 1) : (frontDanger ? 5 : 3);
    int cap = std::min(ffaMode ? 16 : 26, std::max(0, army - homeReserve));
    if (o.round < 85 && o.age >= 2 && army >= 10) cap = 3;
    if (frontDanger) cap = std::min(cap, ffaMode ? 10 : 24);
    bool sentCapture = false;
    int basePos = myBasePos(o);
    std::vector<int> order;
    for (int si = 0; si < (int)o.sites.size(); ++si) order.push_back(si);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const Site& sa = o.sites[a];
        const Site& sb = o.sites[b];
        int ra = (sa.owner == o.me ? 0 : (sa.owner < 0 ? 1 : 2)) * 100 + distance(basePos, sa.pos);
        int rb = (sb.owner == o.me ? 0 : (sb.owner < 0 ? 1 : 2)) * 100 + distance(basePos, sb.pos);
        return ra < rb;
    });
    for (int ord : order) {
        int si = ord;
        const Site& s = o.sites[si];
        int ownIn = 0;
        int enemyIn = 0;
        for (const Unit& u : o.units) {
            bool inside = distance(u.pos, s.pos) <= 2 || (s.second >= 0 && distance(u.pos, s.second) <= 2);
            if (!inside) continue;
            if (u.team == o.me) { if (eligibleGarrisonKind(u.kind)) ++ownIn; }
            else ++enemyIn;
        }
        int desired = 1;
        if (s.owner == o.me) {
            desired = (s.progress > 0 && s.progress < 12) ? 2 : (enemyIn > 0 ? (army >= 30 ? 5 : 3) : 1);
        } else if (!lateContest) {
            if (s.owner < 0) {
                desired = army >= 2 ? 1 : 0;
            } else {
                if (sentCapture) continue;
                desired = army >= 14 ? std::min(4, army / 3) : 0;
                if (desired > 0) sentCapture = true;
            }
        } else {
            if (sentCapture) continue;
            int baseMax = o.age == 1 ? 1800 : (o.age == 2 ? 2400 : 3200);
            bool baseCritical = myBaseHp(o) * 10 < baseMax * 7;
            if (baseCritical) desired = 0;
            else if (!ffaMode) {
                if (ownedSites >= 3 || army < 30) desired = 0;
                else desired = std::max(0, cap - (int)used.size());
            } else if (s.owner < 0) {
                desired = army < 10 ? 0 : (army < 20 ? 4 : (army < 32 ? 8 : 10));
            } else {
                desired = army < 12 ? 0 : (army < 24 ? 4 : (army < 36 ? 6 : 8));
            }
            if (desired > 0) sentCapture = true;
        }
        desired = std::min(desired, cap - (int)used.size());
        if (desired <= 0 || ownIn >= desired) continue;
        int fi = siteFieldIndex(o, si);
        if (fi < 0) continue;
        for (int need = ownIn; need < desired && (int)used.size() < cap; ++need) {
            int bestId = -1;
            int bestScore = INF;
            for (const Unit& u : o.units) {
                if (u.team != o.me || !eligibleGarrisonKind(u.kind)) continue;
                if (std::find(used.begin(), used.end(), u.id) != used.end()) continue;
                if (std::find(handled.begin(), handled.end(), u.id) != handled.end()) continue;
                int d = distance(u.pos, s.pos);
                if (s.second >= 0) d = std::min(d, distance(u.pos, s.second));
                int score = d * 10;
                if (u.kind == Spear) score -= 5;
                else if (u.kind == Shield) score -= 3;
                else if (u.kind == Archer) score -= 2;
                if (u.hp * 3 < unitMaxHp(u.kind, o.mask)) score += 25;
                if (score < bestScore) { bestScore = score; bestId = u.id; }
            }
            if (bestId < 0) break;
            used.push_back(bestId);
            handled.push_back(bestId);
            const Unit* picked = nullptr;
            for (const Unit& u : o.units) if (u.id == bestId) { picked = &u; break; }
            if (!picked) continue;
            TargetChoice fire = pickBestTarget(o, *picked, 0, false, true);
            if (fire.valid) {
                c.attack(picked->id, fire.id);
                continue;
            }
            int dsite = distance(picked->pos, s.pos);
            if (s.second >= 0) dsite = std::min(dsite, distance(picked->pos, s.second));
            if (dsite > 2) {
                issueFieldMove(o, *picked, fi, c);
                continue;
            }
            int enemyPos = -1;
            int bestEDist = INF;
            for (const Unit& e : o.units) {
                if (e.team == o.me) continue;
                int ed = distance(e.pos, s.pos);
                if (s.second >= 0) ed = std::min(ed, distance(e.pos, s.second));
                if (ed <= 6 && distance(e.pos, picked->pos) <= 5 && ed < bestEDist) {
                    bestEDist = ed;
                    enemyPos = e.pos;
                }
            }
            if (enemyPos >= 0) {
                int curD = distance(picked->pos, enemyPos);
                int stepPos = -1;
                int bestD = curD;
                for (int p : neighbors(picked->pos)) {
                    if (!cellFreeForMove(o, p, picked->id)) continue;
                    bool inside = distance(p, s.pos) <= 2 || (s.second >= 0 && distance(p, s.second) <= 2);
                    if (!inside) continue;
                    int d = distance(p, enemyPos);
                    if (d < bestD) { bestD = d; stepPos = p; }
                }
                if (stepPos >= 0) c.step(picked->id, stepPos);
            }
        }
    }
}

} // namespace

namespace {

int reserveForUpgrade(const Obs& o, int budget) {
    if (o.age == 1 && o.upgrade == 0) {
        if (o.round < 8) return 0;
        if (o.round < 16) return std::min(120, std::max(0, 280 - budget));
        if (o.round < 30) return std::min(260, std::max(0, 280 - budget));
    }
    if (o.age == 2 && o.upgrade == 0 && countOwnDone(o, Castle) > 0) {
        if (o.round < 90) return std::min(260, std::max(0, 520 - budget));
    }
    return 0;
}

void updateScoutVisited(const Obs& o) {
    for (const Unit& u : o.units) {
        if (u.team != o.me || u.kind != Scout) continue;
        for (size_t i = 0; i < o.sites.size(); ++i) {
            if (distance(u.pos, o.sites[i].pos) <= 3) {
                G.scoutVisited |= (1 << i);
            }
        }
    }
}

} // namespace

void act(const arena::Obs& o, arena::Commands& c) {
    if (!G.inited || o.round <= 1) {
        initMap(o);
    }
    rebuildBlocked(o);
    fieldCount = 0;
    std::vector<int> enemyFieldIndices;
    buildFields(o, enemyFieldIndices);
    processPreviousIssues(o);
    updateScoutVisited(o);
    nowOrderCount = 0;

    std::vector<Proposed> props;
    int budget = o.money;

    int ownFighters = 0;
    for (const Unit& u : o.units) {
        if (u.team == o.me && isCombatKind(u.kind)) ++ownFighters;
    }
    bool frontDanger = false;
    bool baseUnderAttack = false;
    int baseNow = myBasePos(o);
    for (const Unit& e : o.units) {
        if (e.team == o.me) continue;
        if (distance(e.pos, baseNow) <= 12) { frontDanger = true; baseUnderAttack = true; }
        else if (distance(e.pos, baseNow) <= 10) frontDanger = true;
        for (const Building& b : o.buildings) {
            if (b.team != o.me || b.kind == Wall) continue;
            int guard = (b.kind == Collector || b.kind == Tower) ? 6 : 8;
            if (distance(e.pos, b.pos) <= guard) frontDanger = true;
        }
    }
    bool savingMode = false;
    if (o.age <= 2) savingMode = true;
    if (o.age >= 3) {
        bool anyTech = !(o.mask & (1 << Powder)) || !(o.mask & (1 << Veterans)) || !(o.mask & (1 << Mining));
        if (countOwnDone(o, Academy) == 0 || anyTech) savingMode = true;
    }
    int baseMax = o.age == 1 ? 1800 : (o.age == 2 ? 2400 : 3200);

    bool upgradedThisTurn = false;
    if (o.age == 1 && o.upgrade == 0 && budget >= 280 && o.round >= 16) {
        c.upgrade();
        recordOrder(7);
        budget -= 280;
        upgradedThisTurn = true;
    } else if (o.age == 2 && o.upgrade == 0 && budget >= 520 && countOwnDone(o, Castle) > 0) {
        c.upgrade();
        recordOrder(7);
        budget -= 520;
        upgradedThisTurn = true;
    } else if (o.age >= 3 && countOwnDone(o, Academy) > 0 && o.research < 0) {
        int want = -1;
        if (!(o.mask & (1 << Powder))) {
            if (budget >= tech_price(Powder)) want = Powder;
        } else if (!(o.mask & (1 << Mining)) && countOwnDone(o, Collector) >= 2 && budget >= tech_price(Mining)) {
            want = Mining;
        } else if (!(o.mask & (1 << Veterans)) && budget >= tech_price(Veterans)) {
            want = Veterans;
        }
        if (want >= 0 && o.can_research(want)) {
            c.research(want);
            recordOrder(8, want);
            budget -= tech_price(want);
            upgradedThisTurn = true;
        }
    }
    doEconomy(o, c, savingMode, props, budget);

    int reserve = 0;
    if (savingMode) {
        int addCredit = 0;
        if (G.startedAge2 && o.age == 2 && o.pop < 18) {
            addCredit = std::max(0, o.income) + 1;
        } else if (o.age == 2) {
            addCredit = std::max(0, o.income) / (o.bases.size() >= 3 ? 4 : 8) + 1;
            if (frontDanger && myBaseHp(o) * 4 < baseMax * 3) addCredit = std::max(0, o.income) / (o.bases.size() >= 3 ? 2 : 3) + 1;
        } else if (o.age >= 3) {
            addCredit = std::max(0, o.income) / 4 + 1;
            if (frontDanger && myBaseHp(o) * 4 < baseMax * 3) addCredit = std::max(0, o.income) / 2 + 1;
        }
        G.spendCredit = std::min(140, G.spendCredit + addCredit);
        int allowance = std::min(G.spendCredit, budget);
        reserve = budget - allowance;
    } else {
        G.spendCredit = 0;
    }

    int usedPop = o.pop;
    doTraining(o, c, reserve, budget, usedPop);

    int base = myBasePos(o);
    bool defensive = frontDanger;
    for (const Building& b : o.buildings) {
        if (b.team != o.me && distance(b.pos, base) <= 10) { defensive = true; break; }
    }
    if (!defensive) {
        for (const Unit& e : o.units) {
            if (e.team != o.me && distance(e.pos, base) <= 12) { defensive = true; break; }
        }
    }

    std::vector<int> handled;
    runSiteGarrisons(o, c, frontDanger, enemyFieldIndices, handled);
    bool ffa = o.bases.size() >= 3;
    bool holdHome = ffa
        ? (o.age < 3 || !(o.mask & (1 << Powder)) || ownFighters < 12)
        : (o.age < 3 || !(o.mask & (1 << Powder)) || ownFighters < 30);

    std::vector<int> homeGuards;
    if (!holdHome) {
        std::vector<std::pair<int, int>> cand;
        for (const Unit& u : o.units) {
            if (u.team != o.me || u.kind == Medic || u.kind > Trebuchet) continue;
            if (std::find(handled.begin(), handled.end(), u.id) != handled.end()) continue;
            cand.push_back({distance(u.pos, base), u.id});
        }
        std::sort(cand.begin(), cand.end());
        int guardCount = frontDanger ? 8 : 5;
        for (int i = 0; i < (int)cand.size() && i < guardCount; ++i) homeGuards.push_back(cand[i].second);
    }

    int ownMedics = 0;
    for (const Unit& u : o.units) {
        if (u.team != o.me) continue;
        if (u.kind == Medic) {
            issueMedicAction(o, u, c);
            ++ownMedics;
            continue;
        }
        if (std::find(handled.begin(), handled.end(), u.id) != handled.end()) continue;
        bool stayHome = holdHome;
        if (!stayHome && std::find(homeGuards.begin(), homeGuards.end(), u.id) != homeGuards.end()) stayHome = true;
        issueCombatUnitAction(o, u, c, defensive, stayHome, enemyFieldIndices);
    }

    if (ownMedics > 0 || base >= 0) {
        c.think("eco=" + std::to_string(o.money) + " a=" + std::to_string(o.age) +
                " r=" + std::to_string(o.round) + (defensive ? " D" : " O"));
    }

    prevOrderCount = nowOrderCount;
    for (int i = 0; i < nowOrderCount; ++i) prevOrders[i] = nowOrders[i];
}
