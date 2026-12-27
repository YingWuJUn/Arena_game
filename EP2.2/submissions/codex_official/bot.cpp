#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace b {

using arena::Obs;
using arena::Commands;
using arena::Building;
using arena::Unit;

static bool walkMap[2500];
static bool stopMap[2500];
static int siteField[3][2500];
static int stageField[3][2500];
static int baseField[8][2500];
static int midField[8][2500];
static int outerField[8][2500];
static int ownField[8][2500];
static int bfsQueue[2500];

static int siteDist(const arena::Site& s, int p) {
    int d = arena::distance(s.pos, p);
    if (s.second >= 0) d = std::min(d, arena::distance(s.second, p));
    return d;
}

static bool inSiteRadius(const arena::Site& s, int p, int r) {
    return siteDist(s, p) <= r;
}

static bool isLand(char ch) {
    return ch == '.' || ch == '^';
}

static bool isCombatKind(int k) {
    return k >= arena::Spear && k <= arena::Trebuchet && k != arena::Medic;
}

static bool isSiegeKind(int k) {
    return k == arena::Sapper || k == arena::Ballista || k == arena::Trebuchet;
}

static int maxHealthOf(int k, int mask) {
    int h = arena::health[k];
    if (k >= arena::Spear && k <= arena::Rider && (mask & (1 << arena::Veterans))) h = h * 5 / 4;
    return h;
}

static int unitRange(const Obs& o, int k) {
    int r = arena::ranges[k];
    if ((o.mask & (1 << arena::Powder)) &&
        (k == arena::Archer || k == arena::Rider || k == arena::Gunner)) {
        r += 1;
    }
    return r;
}

static int minRangeOf(int k) {
    return k == arena::Trebuchet ? 4 : 0;
}

static int buildField(int* dist, const std::vector<int>& seeds) {
    std::fill(dist, dist + 2500, -1);
    int head = 0, tail = 0;
    for (int p : seeds) {
        if (!arena::valid(p) || !walkMap[p] || dist[p] >= 0) continue;
        dist[p] = 0;
        bfsQueue[tail++] = p;
    }
    while (head < tail) {
        int p = bfsQueue[head++];
        int nd = dist[p] + 1;
        for (int q : arena::neighbors(p)) {
            if (walkMap[q] && dist[q] < 0) {
                dist[q] = nd;
                bfsQueue[tail++] = q;
            }
        }
    }
    return tail;
}

static void fieldAroundTile(int* dist, int anchor, int radius) {
    std::vector<int> seeds;
    seeds.reserve(48);
    for (int p = 0; p < 2500; ++p) {
        if (walkMap[p] && arena::distance(p, anchor) <= radius) seeds.push_back(p);
    }
    if (seeds.empty()) {
        int best = 10000;
        for (int p = 0; p < 2500; ++p) {
            if (!walkMap[p]) continue;
            int d = arena::distance(p, anchor);
            if (d < best) {
                best = d;
                seeds.clear();
                seeds.push_back(p);
            } else if (d == best) {
                seeds.push_back(p);
            }
        }
    }
    buildField(dist, seeds);
}

static void fieldAroundSite(int* dist, const arena::Site& s) {
    std::vector<int> seeds;
    seeds.reserve(80);
    for (int p = 0; p < 2500; ++p) {
        if (walkMap[p] && inSiteRadius(s, p, 2)) seeds.push_back(p);
    }
    if (seeds.empty()) {
        int best = 10000;
        for (int p = 0; p < 2500; ++p) {
            if (!walkMap[p]) continue;
            int d = siteDist(s, p);
            if (d < best) {
                best = d;
                seeds.clear();
                seeds.push_back(p);
            } else if (d == best) {
                seeds.push_back(p);
            }
        }
    }
    buildField(dist, seeds);
}

static void fieldAroundSiteStage(int* dist, const arena::Site& s) {
    std::vector<int> seeds;
    seeds.reserve(64);
    for (int p = 0; p < 2500; ++p) {
        int d = siteDist(s, p);
        if (walkMap[p] && d >= 5 && d <= 7) seeds.push_back(p);
    }
    if (seeds.empty()) {
        int best = 10000;
        for (int p = 0; p < 2500; ++p) {
            if (!walkMap[p]) continue;
            int d = siteDist(s, p);
            if (d < 5) continue;
            if (d < best) {
                best = d;
                seeds.clear();
                seeds.push_back(p);
            } else if (d == best) {
                seeds.push_back(p);
            }
        }
    }
    buildField(dist, seeds);
}

struct PlannedBuild {
    int kind;
    int pos;
    int ore;
};

struct Ctx {
    const Obs& o;
    std::vector<int> myUnits;
    std::vector<int> enemyUnits;
    std::vector<int> myBuildings;
    std::vector<int> enemyBuildings;
    std::vector<int> ownBases;
    std::vector<int> enemyBases;
    std::array<int, 21> count{};
    std::array<int, 21> totalCount{};

    explicit Ctx(const Obs& obs) : o(obs) {
        for (int i = 0; i < (int)o.units.size(); ++i) {
            if (o.units[i].team == o.me) {
                myUnits.push_back(i);
                ++count[o.units[i].kind];
            } else if (o.units[i].hp > 0) {
                enemyUnits.push_back(i);
            }
        }
        for (int i = 0; i < (int)o.buildings.size(); ++i) {
            const Building& bl = o.buildings[i];
            ++totalCount[bl.kind];
            if (bl.team == o.me) {
                myBuildings.push_back(i);
                if (bl.kind == arena::Base && bl.hp > 0) ownBases.push_back(bl.pos);
            } else if (bl.hp > 0) {
                enemyBuildings.push_back(i);
            }
        }
        if (ownBases.empty() && o.me >= 0 && o.me < (int)o.bases.size()) {
            ownBases.push_back(o.bases[o.me]);
        }
        for (int i = 0; i < (int)o.bases.size() && i < 8; ++i) {
            if (i < (int)o.alive.size() && !o.alive[i]) continue;
            bool own = false;
            for (int p : ownBases) {
                if (p == o.bases[i]) {
                    own = true;
                    break;
                }
            }
            if (!own) enemyBases.push_back(o.bases[i]);
        }
    }
};

static void prepareMap(const Obs& o) {
    for (int p = 0; p < 2500; ++p) {
        walkMap[p] = o.walk(p);
        char t = o.tiles[p];
        stopMap[p] = (t == '~' || t == 'T');
    }
    for (const Building& bl : o.buildings) {
        if (bl.team == o.me && bl.kind == arena::Wall && bl.left == 0 && bl.hp > 0) {
            if (arena::valid(bl.pos)) {
                walkMap[bl.pos] = false;
                stopMap[bl.pos] = true;
            }
        }
    }
}

static int ownerBaseDistance(const Ctx& x, int p) {
    int best = 10000;
    for (int q : x.ownBases) best = std::min(best, arena::distance(p, q));
    return best;
}

static bool compatibleWithPlans(int kind, int pos, int ore, const std::vector<PlannedBuild>& planned) {
    int r = arena::radius(kind);
    for (const PlannedBuild& pb : planned) {
        int rr = arena::radius(pb.kind);
        int gap = arena::distance(pos, pb.pos) - r - rr;
        int lim = r ? r : rr;
        if (gap <= lim) return false;
        if (kind == arena::Collector && pb.kind == arena::Collector && ore == pb.ore) return false;
    }
    return true;
}

static void findFutureLargeSites(const Ctx& x, const std::vector<PlannedBuild>& planned,
                                 std::vector<int>& out) {
    out.clear();
    for (int slot = 0; slot < 2; ++slot) {
        int best = -1, bestDist = 10000;
        for (int p = 0; p < 2500; ++p) {
            if (!isLand(x.o.tiles[p])) continue;
            const auto& nb = arena::neighbors(p);
            if (nb.size() != 6) continue;
            bool landOk = true;
            for (int q : nb) {
                if (!isLand(x.o.tiles[q])) {
                    landOk = false;
                    break;
                }
            }
            if (!landOk) continue;
            bool spaced = true;
            for (int q : out) {
                if (arena::distance(p, q) <= 3) {
                    spaced = false;
                    break;
                }
            }
            if (!spaced) continue;
            if (!compatibleWithPlans(arena::Academy, p, -1, planned)) continue;
            bool siteBlocked = false;
            for (const arena::Site& s : x.o.sites) {
                if (arena::distance(p, s.pos) <= 2 ||
                    (s.second >= 0 && arena::distance(p, s.second) <= 2)) {
                    siteBlocked = true;
                    break;
                }
            }
            if (siteBlocked) continue;
            bool inRange = false, ok = true;
            for (const Building& bl : x.o.buildings) {
                int gap = arena::distance(p, bl.pos) - 1 - arena::radius(bl.kind);
                if (gap <= 1) {
                    ok = false;
                    break;
                }
                if (bl.team != x.o.me) {
                    if (gap <= (bl.kind == arena::Wall ? 3 : 9)) {
                        ok = false;
                        break;
                    }
                } else if (bl.left == 0 && bl.hp > 0 && arena::extends(bl.kind) && gap <= 5) {
                    inRange = true;
                }
            }
            if (!ok || !inRange) continue;
            int d = ownerBaseDistance(x, p);
            if (d < bestDist) {
                bestDist = d;
                best = p;
            }
        }
        if (best < 0) break;
        out.push_back(best);
    }
}

static bool findCollectorSite(const Ctx& x, const std::vector<PlannedBuild>& planned,
                              int& outPos, int& outOre) {
    std::vector<int> reserved;
    findFutureLargeSites(x, planned, reserved);
    int bestScore = std::numeric_limits<int>::max();
    outPos = -1;
    outOre = -1;
    for (const arena::Ore& m : x.o.ores) {
        if (m.left == 0 || m.owner >= 0) continue;
        bool rich = arena::valid(m.pos) && x.o.tiles[m.pos] == '*';
        int knownBonus = (m.owner == -1 ? 0 : -18);
        int leftBonus = (m.left > 0 ? 0 : -10);
        for (int p : arena::neighbors(m.pos)) {
            if (!arena::valid(p) || !isLand(x.o.tiles[p])) continue;
            if (!x.o.can_build(arena::Collector, p, m.pos)) continue;
            if (!compatibleWithPlans(arena::Collector, p, m.pos, planned)) continue;
            bool nearReserved = false;
            for (int rp : reserved) {
                if (arena::distance(p, rp) <= 2) {
                    nearReserved = true;
                    break;
                }
            }
            if (nearReserved) continue;
            int score = ownerBaseDistance(x, p) * 4 + knownBonus + leftBonus - (rich ? 28 : 0);
            if (score < bestScore) {
                bestScore = score;
                outPos = p;
                outOre = m.pos;
            }
        }
    }
    return outPos >= 0;
}

static bool hasOwnExtendNear(const Ctx& x, int p, int within) {
    for (int bi : x.myBuildings) {
        const Building& bl = x.o.buildings[bi];
        if (bl.left != 0 || bl.hp <= 0 || !arena::extends(bl.kind)) continue;
        if (arena::distance(p, bl.pos) <= within) return true;
    }
    return false;
}

static bool findGenericSite(const Ctx& x, int kind, const std::vector<PlannedBuild>& planned,
                            int& outPos) {
    int r = arena::radius(kind);
    std::vector<int> reserved;
    findFutureLargeSites(x, planned, reserved);
    bool large = (kind == arena::Castle || kind == arena::Academy);
    int bestScore = std::numeric_limits<int>::max();
    outPos = -1;
    int passes = (large && !reserved.empty()) ? 2 : 1;
    for (int pass = 0; pass < passes && outPos < 0; ++pass) {
        for (int p = 0; p < 2500; ++p) {
            if (large && passes == 2 && pass == 0 &&
                std::find(reserved.begin(), reserved.end(), p) == reserved.end()) continue;
            if (!isLand(x.o.tiles[p])) continue;
            if (!hasOwnExtendNear(x, p, 8)) continue;
            if (r == 1) {
                const auto& nb = arena::neighbors(p);
                if (nb.size() != 6) continue;
                bool ok = true;
                for (int q : nb) {
                    if (!isLand(x.o.tiles[q])) {
                        ok = false;
                        break;
                    }
                }
                if (!ok) continue;
            }
            if (!x.o.can_build(kind, p, -1)) continue;
            if (!compatibleWithPlans(kind, p, -1, planned)) continue;
            if (!large) {
                bool nearReserved = false;
                int keep = r ? 3 : 2;
                for (int rp : reserved) {
                    if (arena::distance(p, rp) <= keep) {
                        nearReserved = true;
                        break;
                    }
                }
                if (nearReserved) continue;
            }
            int d = ownerBaseDistance(x, p);
            int score = d * 10 + (x.o.tiles[p] == '^' ? 2 : 0);
            if (kind == arena::Tower || kind == arena::Cannon) score += 0;
            if (score < bestScore) {
                bestScore = score;
                outPos = p;
            }
        }
    }
    return outPos >= 0;
}

static bool tryBuildKind(const Ctx& x, Commands& c, int kind, int& budget,
                         std::vector<PlannedBuild>& planned, bool reserveProtected,
                         int reserve) {
    int price = arena::prices[kind];
    if (budget < price) return false;
    if (reserveProtected && budget - price < reserve) return false;
    int pos = -1, ore = -1;
    bool ok = (kind == arena::Collector) ? findCollectorSite(x, planned, pos, ore)
                                         : findGenericSite(x, kind, planned, pos);
    if (!ok) return false;
    c.build(kind, pos, ore);
    budget -= price;
    planned.push_back({kind, pos, ore});
    return true;
}

}

namespace b {

static bool upgradeActive = false;
static int upgradeAge = 0;
static int upgradeStartRound = -1000;
static int age2StartRound = -1;
static int softSaveUpgradeAge = 0;
static bool saveCastle = false;
static bool softSaveTech = false;
static std::unordered_map<int, std::deque<int>> pendingQueues;

static int countMyBuildings(const Ctx& x, int kind, bool completedOnly) {
    int n = 0;
    for (int bi : x.myBuildings) {
        const Building& bl = x.o.buildings[bi];
        if (bl.kind == kind && bl.hp > 0 && (!completedOnly || bl.left == 0)) ++n;
    }
    return n;
}

static int nextTech(const Obs& o) {
    static const int order[3] = {arena::Powder, arena::Veterans, arena::Mining};
    for (int t : order) {
        if (!(o.mask & (1 << t))) return t;
    }
    return -1;
}

static bool baseUnderThreat(const Ctx& x, int radius, int* minDistOut = nullptr) {
    int best = 10000;
    for (int ei : x.enemyUnits) {
        int p = x.o.units[ei].pos;
        for (int bp : x.ownBases) best = std::min(best, arena::distance(p, bp));
    }
    if (minDistOut) *minDistOut = best;
    return best <= radius;
}

static int targetForUnitKind(const Ctx& x, int kind, int popNow) {
    int age = x.o.age;
    bool powder = (x.o.mask & (1 << arena::Powder)) != 0;
    switch (kind) {
        case arena::Spear: return age >= 3 ? 8 : (age == 2 ? 6 : 4);
        case arena::Shield: return age >= 2 ? 10 : 5;
        case arena::Archer: return age >= 2 ? 4 : 3;
        case arena::Scout: return 1;
        case arena::Medic:
            if (popNow < 4) return 0;
            if (age >= 3 && popNow >= 18) return 5;
            if (age >= 2 && popNow >= 16) return 3;
            return 1;
        case arena::Sapper:
            if (age >= 3) return popNow >= 24 ? 2 : 1;
            if (age >= 2) return popNow >= 7 ? 1 : 0;
            return popNow >= 9 ? 1 : 0;
        case arena::Knight: return age >= 2 ? 9 : 0;
        case arena::Ballista: return age >= 2 && popNow >= 7 ? 2 : 0;
        case arena::Rider: return age >= 2 && popNow >= 6 ? 2 : 0;
        case arena::Gunner: return powder && popNow >= 8 ? 8 : 0;
        case arena::Trebuchet: return age >= 3 && popNow >= 18 ? 1 : 0;
        default: return 0;
    }
}

static int chooseUnitKind(const Ctx& x, const std::array<int, 21>& have,
                          int popNow, int budget, int reserve) {
    static const int priority[11] = {0, 2, 4, 9, 8, 10, 3, 7, 5, 1, 0};
    int bestKind = -1;
    int bestScore = -1000000;
    for (int k = arena::Spear; k <= arena::Trebuchet; ++k) {
        if (!x.o.unlocked(k)) continue;
        int target = targetForUnitKind(x, k, popNow);
        if (target <= 0) continue;
        int deficit = target - have[k];
        if (deficit <= 0) continue;
        int price = arena::prices[k];
        if (budget < price) continue;
        if (budget - price < reserve) continue;
        int score = deficit * 1000 / target + (10 - priority[k]) * 12;
        if (k == arena::Scout && have[k] == 0) score += 80;
        if (k == arena::Medic && have[k] == 0 && popNow >= 4) score += 25;
        if (score > bestScore) {
            bestScore = score;
            bestKind = k;
        }
    }
    if (bestKind >= 0) return bestKind;
    int fallback[4] = {arena::Knight, arena::Archer, arena::Shield, arena::Spear};
    for (int k : fallback) {
        if (!x.o.unlocked(k)) continue;
        int price = arena::prices[k];
        if (budget < price) continue;
        if (budget - price < reserve) continue;
        return k;
    }
    return -1;
}

struct Producer {
    int bi;
    int bid;
    int kind;
    int q;
};

static void doProduction(const Ctx& x, Commands& c, int& budget,
                         int hardReserve, int softReserve, int popLimit = -1) {
    std::vector<Producer> prod;
    for (int bi : x.myBuildings) {
        const Building& bl = x.o.buildings[bi];
        if (bl.hp <= 0 || bl.left != 0) continue;
        if (bl.kind != arena::Barracks && bl.kind != arena::Castle) continue;
        auto& dq = pendingQueues[bl.id];
        int q = bl.queue;
        if (q < 0) q = 0;
        if (q < (int)dq.size()) {
            while ((int)dq.size() > q) dq.pop_front();
        } else {
            while ((int)dq.size() < q) dq.push_back(-1);
        }
        prod.push_back({bi, bl.id, bl.kind, q});
    }
    if (prod.empty()) return;

    std::array<int, 21> have = x.count;
    for (auto& kv : pendingQueues) {
        for (int k : kv.second) {
            if (k >= 0 && k <= arena::Trebuchet) ++have[k];
        }
    }

    int popNow = x.o.pop;
    int capLimit = (popLimit > 0 ? std::min(x.o.cap, popLimit) : x.o.cap);
    int activeReserve = hardReserve > softReserve ? hardReserve : softReserve;

    for (int step = 0; step < 40; ++step) {
        if (popNow >= capLimit) break;
        int kind = chooseUnitKind(x, have, popNow, budget, activeReserve);
        if (kind < 0) break;
        int weight = arena::weight(kind);
        if (popNow + weight > capLimit) {
            std::array<int, 21> altHave = have;
            altHave[arena::Trebuchet] = 1000;
            int cheap = chooseUnitKind(x, altHave, popNow, budget, activeReserve);
            if (cheap < 0 || popNow + arena::weight(cheap) > capLimit) break;
            kind = cheap;
            weight = arena::weight(kind);
        }
        int price = arena::prices[kind];
        if (budget < price) break;

        int pick = -1;
        for (int i = 0; i < (int)prod.size(); ++i) {
            if (prod[i].q >= 5) continue;
            if (pick < 0) {
                pick = i;
                continue;
            }
            bool ci = prod[i].kind == arena::Castle;
            bool cp = prod[pick].kind == arena::Castle;
            if (ci != cp) {
                if (ci) pick = i;
            } else if (prod[i].q != prod[pick].q) {
                if (prod[i].q < prod[pick].q) pick = i;
            } else if (prod[i].bid < prod[pick].bid) {
                pick = i;
            }
        }
        if (pick < 0) break;

        c.train(prod[pick].bid, kind);
        budget -= price;
        popNow += weight;
        ++prod[pick].q;
        ++have[kind];
        pendingQueues[prod[pick].bid].push_back(kind);
    }
}

static void pushKindCount(int& a, int& b, int& c, int& d, int& e, int& f, int& g, int kind,
                          const std::vector<PlannedBuild>& planned) {
    (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)kind;(void)planned;
}

static void doMacro(Ctx& x, Commands& c, int& budget) {
    Obs const& o = x.o;
    if (o.age == 2) {
        if (age2StartRound < 0) age2StartRound = o.round;
    } else if (o.age != 2) {
        age2StartRound = -1;
    }
    static bool warFooting = false;
    static int warFootingStart = -1000;
    static int warCooldownUntil = 0;
    if (o.age < 2) {
        warFooting = false;
        warCooldownUntil = 0;
    } else {
        int castleNow = (o.age == 2 ? countMyBuildings(x, arena::Castle, false) : 0);
        int desperateFloor = (o.age == 2 && castleNow > 0) ? 4 : 8;
        int age2NeedFloor = (castleNow > 0) ? 6 : 12;
        bool desperate = (o.pop < desperateFloor);
        bool lowNeed = desperate ||
                       (o.age == 2 && o.pop < age2NeedFloor && age2StartRound >= 0 &&
                        o.round - age2StartRound >= 45) ||
                       (o.age >= 3 && o.pop < 12 && o.round >= 300);
        if (!warFooting && (o.round >= warCooldownUntil || desperate) && lowNeed) {
            warFooting = true;
            warFootingStart = o.round;
        }
        int exitPop = o.age >= 3 ? std::min(22, std::max(16, o.cap - 8))
                                 : std::min(18, std::max(14, o.cap - 12));
        bool recovered = (o.pop >= exitPop && !baseUnderThreat(x, 7));
        bool timedOut = (o.round - warFootingStart >= 25);
        if (warFooting && (recovered || timedOut)) {
            warFooting = false;
            warCooldownUntil = o.round + 90;
        }
    }
    if (upgradeActive && o.age > upgradeAge) upgradeActive = false;
    int expected = (upgradeAge == 1 ? 30 : 45);
    if (upgradeActive && o.round - upgradeStartRound > expected + 4) upgradeActive = false;

    int coll = countMyBuildings(x, arena::Collector, false);
    int bar = countMyBuildings(x, arena::Barracks, false);
    int barDone = countMyBuildings(x, arena::Barracks, true);
    int castle = countMyBuildings(x, arena::Castle, false);
    int castleDone = countMyBuildings(x, arena::Castle, true);
    int acad = countMyBuildings(x, arena::Academy, false);
    int acadDone = countMyBuildings(x, arena::Academy, true);
    int workshop = countMyBuildings(x, arena::Workshop, false);
    int tower = countMyBuildings(x, arena::Tower, false);
    int cannon = countMyBuildings(x, arena::Cannon, false);
    int ownedSites = 0;
    int enemySites = 0;
    for (const arena::Site& s : o.sites) {
        if (s.owner == o.me) ++ownedSites;
        else if (s.owner >= 0) ++enemySites;
    }

    std::vector<PlannedBuild> planned;
    planned.reserve(8);

    auto reach = [&](int kind, int& counter, int goal) {
        int guard = 0;
        while (counter < goal && guard++ < 6) {
            if (!tryBuildKind(x, c, kind, budget, planned, false, 0)) break;
            ++counter;
        }
    };

    int earlyRounds = (age2StartRound <= 1 ? 55 : 110);
    bool earlyArmy = (o.age == 2 && age2StartRound >= 0 &&
                      o.round - age2StartRound <= earlyRounds && o.pop < 22);
    if (bar < 1) reach(arena::Barracks, bar, 1);
    if (o.age == 1) {
        reach(arena::Collector, coll, 2);
    } else if (o.age == 2) {
        reach(arena::Barracks, bar, 2);
        if (!warFooting && castle < 1) reach(arena::Castle, castle, 1);
        if (!earlyArmy && !warFooting) {
            reach(arena::Collector, coll, 3);
            if (workshop < 1) reach(arena::Workshop, workshop, 1);
        }
    } else {
        if (acad < 1) reach(arena::Academy, acad, 1);
        if (!warFooting && bar < 3 && o.pop >= 18) {
            reach(arena::Barracks, bar, 3);
        }
        if (!warFooting && (o.mask & (1 << arena::Powder)) &&
            o.pop >= 24) {
            reach(arena::Castle, castle, 2);
        }
    }

    int tech = nextTech(o);
    bool didUpgrade = false;
    bool didResearch = false;
    int doneTech = ((o.mask & (1 << arena::Mining)) ? 1 : 0) +
                   ((o.mask & (1 << arena::Veterans)) ? 1 : 0) +
                   ((o.mask & (1 << arena::Powder)) ? 1 : 0);
    int techPopReq = doneTech == 0 ? 20 : (doneTech == 1 ? 26 : 30);
    int techRoundReq = doneTech == 0 ? 260 : (doneTech == 1 ? 340 : 410);
    bool techTime = (o.age >= 3 &&
                     (o.pop >= techPopReq ||
                      (ownedSites >= 2 && o.pop >= techPopReq - 4) ||
                      (o.round >= techRoundReq && o.pop >= 10) ||
                      (o.round >= techRoundReq + 70 && o.pop >= 8)));

    if (o.age >= 3) softSaveUpgradeAge = 0;
    if (o.age < 3 || o.research >= 0) softSaveTech = false;
    if (o.age >= 3) saveCastle = false;
    bool baseEmergency = baseUnderThreat(x, 4);
    if (o.age == 2 && !upgradeActive && castle == 0 &&
        !baseEmergency &&
        (o.pop >= 10 || (ownedSites >= 1 && o.pop >= 8) ||
         (age2StartRound >= 0 && o.round - age2StartRound >= 25 && o.pop >= 8))) {
        saveCastle = true;
    }
    if (o.age == 2 && castle >= 1) saveCastle = false;
    if (o.age == 2 && saveCastle && castle == 0 &&
        (o.pop < 8 || baseEmergency)) {
        saveCastle = false;
    }
    if (o.age == 2 && !upgradeActive && castle >= 1 && !baseEmergency &&
        (o.pop >= 15 || (ownedSites >= 2 && o.pop >= 13) ||
         (age2StartRound >= 0 && o.round - age2StartRound >= 65 && o.pop >= 9))) {
        softSaveUpgradeAge = 2;
    }
    if (o.age == 2 && softSaveUpgradeAge == 2 &&
        (o.pop < 9 || baseEmergency)) {
        softSaveUpgradeAge = 0;
    }
    if (o.age >= 3 && acad >= 1 && o.research < 0 && tech >= 0 &&
        (ownedSites >= 1 || o.pop >= 20)) {
        softSaveTech = true;
    }

    if (o.age == 1 && !upgradeActive && budget >= 280) {
        c.upgrade();
        budget -= 280;
        upgradeActive = true;
        upgradeAge = 1;
        upgradeStartRound = o.round;
        didUpgrade = true;
        softSaveUpgradeAge = 0;
    } else if (o.age == 2 && !warFooting && !upgradeActive && castleDone > 0 && budget >= 520) {
        c.upgrade();
        budget -= 520;
        upgradeActive = true;
        upgradeAge = 2;
        upgradeStartRound = o.round;
        didUpgrade = true;
        softSaveUpgradeAge = 0;
        saveCastle = false;
    } else if (o.age >= 3 && !warFooting && tech >= 0 && acadDone > 0 && o.research < 0 && techTime) {
        int price = arena::tech_price(tech);
        if (price >= 0 && budget >= price && o.can_research(tech)) {
            c.research(tech);
            budget -= price;
            didResearch = true;
            softSaveTech = false;
        }
    }
    (void)didUpgrade;(void)didResearch;

    int hardReserve = 0;
    int softReserve = 0;
    if (upgradeActive) {
        hardReserve = 0;
        softReserve = 0;
    } else if (o.age == 1) {
        softReserve = o.round >= 2 ? 280 : 0;
    } else if (o.age == 2) {
        if (castle == 0) {
            if (saveCastle) softReserve = 260;
        } else if (softSaveUpgradeAge == 2) {
            softReserve = 520;
        }
    } else if (o.age >= 3) {
        if (acad == 0) {
            softReserve = 180;
        } else if (acadDone > 0 && tech >= 0 && o.research < 0 && techTime &&
                   o.pop >= 10) {
            softReserve = arena::tech_price(tech);
        }
        if (softReserve == 0 && !warFooting && bar < 3 && o.pop >= 18) {
            softReserve = arena::prices[arena::Barracks];
        } else if (softReserve == 0 && !warFooting && bar >= 3 && castle < 2 &&
                   (o.mask & (1 << arena::Powder)) && o.pop >= 24) {
            softReserve = arena::prices[arena::Castle];
        }
    }
    if (didUpgrade || didResearch) {
        hardReserve = 0;
        softReserve = 0;
    }
    if (warFooting) {
        hardReserve = 0;
        softReserve = 0;
    }
    int minBaseDist = 10000;
    bool threat = baseUnderThreat(x, 12, &minBaseDist);
    int baseHp = 0;
    for (int bi : x.myBuildings) {
        const Building& bl = x.o.buildings[bi];
        if (bl.kind == arena::Base && bl.hp > 0) baseHp = std::max(baseHp, bl.hp);
    }
    int maxBaseHp = o.age == 1 ? 1800 : (o.age == 2 ? 2400 : 3200);
    bool baseCritical = (baseHp > 0 && baseHp * 10 < maxBaseHp * 7);
    int reserve = hardReserve > 0 ? hardReserve : softReserve;
    int trainSoftReserve = softReserve;
    int prodPopLimit = x.o.cap;
    int emergencyMin = o.age == 1 ? 4 : (o.age == 2 ? 7 : 9);
    if (o.age == 2 && age2StartRound >= 0 && o.round - age2StartRound >= 60) {
        emergencyMin = 4;
    }
    if (o.age >= 3 && o.round >= 300) emergencyMin = 6;
    if (o.pop < emergencyMin) {
        trainSoftReserve = 0;
        prodPopLimit = std::min(x.o.cap, emergencyMin);
    }
    if (threat && o.age >= 2 &&
        (minBaseDist <= 3 || (minBaseDist <= 6 && baseCritical))) {
        trainSoftReserve = 0;
        prodPopLimit = x.o.cap;
    }
    if (warFooting) {
        trainSoftReserve = 0;
        prodPopLimit = std::min(x.o.cap, 24);
    }
    int optColl = o.age == 1 ? 2 : (o.age == 2 ? 5 : 8);
    int optBar = o.age == 1 ? 1 : (o.age == 2 ? 2 : 3);
    int optCastle = o.age >= 3 ? 2 : 1;
    int optWorkshop = o.age >= 3 ? 2 : 1;
    bool powder = (o.mask & (1 << arena::Powder)) != 0;

    auto optionalReach = [&](int kind, int& counter, int goal, int* guard) {
        while (counter < goal && *guard < 8) {
            if (!tryBuildKind(x, c, kind, budget, planned, true, reserve)) break;
            ++counter;
            ++(*guard);
        }
    };

    int guard = 0;
    bool infraOk = !earlyArmy && !warFooting;
    int towerGoal = baseCritical ? 2 : 1;
    if (threat && minBaseDist <= 10 && o.age >= 2 && tower + cannon < towerGoal) {
        while (tower + cannon < towerGoal && guard < 8) {
            if (!tryBuildKind(x, c, arena::Tower, budget, planned, false, 0)) break;
            ++tower;
            ++guard;
        }
    }
    if (infraOk && threat && o.age >= 2) {
        if (powder) optionalReach(arena::Cannon, cannon, std::min(2, 1 + cannon), &guard);
        else optionalReach(arena::Tower, tower, std::min(2, 1 + tower), &guard);
    }
    if (infraOk) {
        optionalReach(arena::Collector, coll, optColl, &guard);
        optionalReach(arena::Barracks, bar, optBar, &guard);
        optionalReach(arena::Castle, castle, optCastle, &guard);
        optionalReach(arena::Workshop, workshop, optWorkshop, &guard);
        if (o.age >= 2) {
            if (powder) {
                optionalReach(arena::Cannon, cannon, 2, &guard);
            } else if (tower + cannon < 1) {
                optionalReach(arena::Tower, tower, 1, &guard);
            }
        }
    }

    doProduction(x, c, budget, hardReserve, trainSoftReserve, prodPopLimit);
}

}

namespace b {

static std::unordered_map<int, int> unitRoles;

static int nearestOwnBaseIndex(const Ctx& x, int p) {
    int best = -1, bd = 10000;
    for (int i = 0; i < (int)x.ownBases.size(); ++i) {
        int d = arena::distance(p, x.ownBases[i]);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

static int nearestEnemyBaseIndex(const Ctx& x, int p) {
    int best = -1, bd = 10000;
    for (int i = 0; i < (int)x.enemyBases.size() && i < 8; ++i) {
        int d = arena::distance(p, x.enemyBases[i]);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

struct ThreatInfo {
    int enemyObs = -1;
    int basePos = -1;
    int dist = 10000;
    int nearbyEnemies = 0;
    bool urgent = false;
};

static ThreatInfo findThreat(const Ctx& x) {
    ThreatInfo t;
    for (int ei : x.enemyUnits) {
        int ep = x.o.units[ei].pos;
        for (int bp : x.ownBases) {
            int d = arena::distance(ep, bp);
            if (d < t.dist) {
                t.dist = d;
                t.enemyObs = ei;
                t.basePos = bp;
            }
        }
    }
    if (t.basePos >= 0) {
        for (int ei : x.enemyUnits) {
            if (arena::distance(x.o.units[ei].pos, t.basePos) <= 9) {
                ++t.nearbyEnemies;
            }
        }
    }
    t.urgent = t.dist <= 7;
    return t;
}

static int pickAttackUnit(const Ctx& x, int upos, int minR, int maxR, int attackerKind) {
    int best = -1;
    double bestScore = 1e18;
    for (int ei : x.enemyUnits) {
        const Unit& e = x.o.units[ei];
        int d = arena::distance(upos, e.pos);
        if (d < minR || d > maxR) continue;
        double score = e.hp + d * 8.0;
        bool counters = false;
        if (attackerKind == arena::Spear &&
            (e.kind == arena::Knight || e.kind == arena::Rider || e.kind == arena::Scout)) {
            counters = true;
        } else if (attackerKind == arena::Shield &&
                   (e.kind == arena::Archer || e.kind == arena::Rider)) {
            counters = true;
        } else if (attackerKind == arena::Knight && e.kind != arena::Knight &&
                   e.kind != arena::Spear && e.kind != arena::Scout &&
                   e.kind != arena::Sapper) {
            counters = true;
        } else if (attackerKind == arena::Gunner &&
                   (e.kind == arena::Spear || e.kind == arena::Sapper ||
                    e.kind == arena::Shield)) {
            counters = true;
        } else if ((attackerKind == arena::Archer || attackerKind == arena::Rider) &&
                   (e.kind == arena::Spear || e.kind == arena::Sapper)) {
            counters = true;
        }
        if (counters) score -= 55.0;
        if (e.kind == arena::Medic) score -= 42.0;
        if (e.kind == arena::Ballista || e.kind == arena::Trebuchet) score -= 30.0;
        if (e.kind == arena::Gunner) score -= 18.0;
        if (e.kind == arena::Archer) score -= 12.0;
        if (e.kind == arena::Sapper) score -= 8.0;
        if (e.kind == arena::Scout) score -= 5.0;
        if (score < bestScore) {
            bestScore = score;
            best = ei;
        }
    }
    return best;
}

static int pickAttackBuilding(const Ctx& x, int upos, int minR, int maxR, bool preferBase) {
    int best = -1;
    double bestScore = 1e18;
    for (int bi : x.enemyBuildings) {
        const Building& bl = x.o.buildings[bi];
        int d = arena::distance(upos, bl.pos) - arena::radius(bl.kind);
        if (d < minR || d > maxR) continue;
        double score = bl.hp * 0.22 + d * 5.0;
        if (bl.kind == arena::Base) score -= preferBase ? 85.0 : 32.0;
        else if (bl.kind == arena::Castle) score -= 32.0;
        else if (bl.kind == arena::Barracks) score -= 12.0;
        else if (bl.kind == arena::Tower || bl.kind == arena::Cannon) score -= 26.0;
        else if (bl.kind == arena::Wall) score += 28.0;
        if (score < bestScore) {
            bestScore = score;
            best = bi;
        }
    }
    return best;
}

static int pickNearEnemy(const Ctx& x, int upos, int maxDist) {
    int best = -1;
    int bestScore = 1000000;
    for (int ei : x.enemyUnits) {
        const Unit& e = x.o.units[ei];
        int d = arena::distance(upos, e.pos);
        if (d > maxDist) continue;
        int score = d * 16 + e.hp / 4;
        if (e.kind == arena::Medic) score -= 18;
        if (e.kind == arena::Ballista || e.kind == arena::Trebuchet) score -= 10;
        if (score < bestScore) {
            bestScore = score;
            best = ei;
        }
    }
    return best;
}

static int countRole(const Ctx& x, int role) {
    int n = 0;
    for (int ui : x.myUnits) {
        const Unit& u = x.o.units[ui];
        auto it = unitRoles.find(u.id);
        if (it != unitRoles.end() && it->second == role) ++n;
    }
    return n;
}

static int chooseMainSite(const Ctx& x) {
    int ns = std::min(3, (int)x.o.sites.size());
    static int locked = -1;
    static int lockedRound = -1000;
    if (locked >= ns) locked = -1;
    std::array<int, 3> enemies{};
    std::array<int, 3> enemiesWide{};
    for (int i = 0; i < ns; ++i) {
        for (int ei : x.enemyUnits) {
            int d = siteDist(x.o.sites[i], x.o.units[ei].pos);
            if (d <= 2) ++enemies[i];
            if (d <= 4) ++enemiesWide[i];
        }
    }
    auto baseDist = [&](int i) {
        int db = 10000;
        for (int bp : x.ownBases) {
            db = std::min(db, arena::distance(bp, x.o.sites[i].pos));
            if (x.o.sites[i].second >= 0) {
                db = std::min(db, arena::distance(bp, x.o.sites[i].second));
            }
        }
        return db;
    };

    int urgent = -1, urgentScore = 1000000;
    for (int i = 0; i < ns; ++i) {
        const arena::Site& s = x.o.sites[i];
        int ownNear = 0;
        for (int ui : x.myUnits) {
            if (inSiteRadius(s, x.o.units[ui].pos, 2)) ++ownNear;
        }
        bool outnumbered = (enemies[i] >= 4 && enemies[i] >= ownNear) ||
                           enemies[i] >= ownNear + 2;
        bool losingClaim = s.claim >= 0 && s.claim != x.o.me && s.progress >= 6;
        bool gathering = enemiesWide[i] >= 3 && ownNear < enemiesWide[i] + 2;
        if (s.owner == x.o.me &&
            ((enemies[i] >= 2 && (outnumbered || losingClaim)) ||
             (gathering && (enemies[i] >= 1 || losingClaim)))) {
            int sc = baseDist(i);
            if (sc < urgentScore) {
                urgentScore = sc;
                urgent = i;
            }
        }
    }
    if (urgent >= 0) return urgent;

    if (locked >= 0 && x.o.sites[locked].owner == x.o.me && enemies[locked] < 2) {
        locked = -1;
    }
    if (locked >= 0 && x.o.round - lockedRound > 60) {
        locked = -1;
    }
    if (locked >= 0) return locked;

    int best = -1;
    int bestScore = 1000000;
    for (int i = 0; i < ns; ++i) {
        const arena::Site& s = x.o.sites[i];
        if (s.owner == x.o.me) continue;
        int sc = enemies[i] * 48 + enemiesWide[i] * 14 + std::min(40, baseDist(i)) * 2;
        if (s.owner >= 0) sc += 10;
        if (s.owner == -1) sc -= 24;
        if (s.claim == x.o.me) sc -= 18;
        for (int bi : x.enemyBuildings) {
            const Building& bl = x.o.buildings[bi];
            int bd = arena::distance(bl.pos, s.pos);
            if (s.second >= 0) bd = std::min(bd, arena::distance(bl.pos, s.second));
            if (bl.kind == arena::Castle && bd <= 7) sc += 150 - bd * 12;
            else if ((bl.kind == arena::Tower || bl.kind == arena::Cannon) && bd <= 7) {
                sc += 65 - bd * 7;
            } else if (bl.kind == arena::Barracks && bd <= 4) {
                sc += 12;
            }
        }
        if (sc < bestScore) {
            bestScore = sc;
            best = i;
        }
    }
    locked = best;
    lockedRound = x.o.round;
    return best;
}

static void assignRoles(const Ctx& x) {
    int ns = std::min(3, (int)x.o.sites.size());
    std::array<int, 3> enemyNear{};
    for (int ui : x.myUnits) {
        const Unit& u = x.o.units[ui];
        if (!unitRoles.count(u.id)) unitRoles[u.id] = (u.kind == arena::Scout ? 4 : 0);
    }
    for (int i = 0; i < ns; ++i) {
        for (int ei : x.enemyUnits) {
            if (inSiteRadius(x.o.sites[i], x.o.units[ei].pos, 2)) ++enemyNear[i];
        }
    }
    for (int i = 0; i < ns; ++i) {
        bool have = false;
        for (int ui : x.myUnits) {
            const Unit& u = x.o.units[ui];
            if (u.kind != arena::Medic && unitRoles[u.id] == i + 1 &&
                inSiteRadius(x.o.sites[i], u.pos, 2)) {
                have = true;
                break;
            }
        }
        if (!have) {
            for (int ui : x.myUnits) {
                const Unit& u = x.o.units[ui];
                if (u.kind == arena::Medic) continue;
                int r = unitRoles[u.id];
                if ((r == 0 || r == 4) && inSiteRadius(x.o.sites[i], u.pos, 2)) {
                    unitRoles[u.id] = i + 1;
                    break;
                }
            }
        }
    }

    int combat = 0;
    for (int ui : x.myUnits) {
        if (isCombatKind(x.o.units[ui].kind)) ++combat;
    }
    int maxGar = combat >= 10 ? 3 : (combat >= 7 ? 2 : (combat >= 5 ? 1 : 0));
    maxGar = std::min(maxGar, ns);

    for (int i = 0; i < ns; ++i) {
        int desired = 0;
        bool ownedSite = x.o.sites[i].owner == x.o.me;
        if (ownedSite) desired = (combat >= 8 ? 2 : 1);
        if (ownedSite && enemyNear[i] > 0 && combat >= 8) desired = std::max(desired, 2);
        int have = 0;
        int farUi = -1, farDist = -1;
        for (int ui : x.myUnits) {
            const Unit& u = x.o.units[ui];
            if (unitRoles[u.id] != i + 1) continue;
            ++have;
            int d = siteDist(x.o.sites[i], u.pos);
            if (d > farDist) {
                farDist = d;
                farUi = ui;
            }
        }
        while (have > desired && enemyNear[i] == 0 && farUi >= 0) {
            unitRoles[x.o.units[farUi].id] = 0;
            --have;
            farUi = -1;
            farDist = -1;
            for (int ui : x.myUnits) {
                const Unit& u = x.o.units[ui];
                if (unitRoles[u.id] != i + 1) continue;
                int d = siteDist(x.o.sites[i], u.pos);
                if (d > farDist) {
                    farDist = d;
                    farUi = ui;
                }
            }
        }
        while (have < desired) {
            int pick = -1;
            int bestScore = 1000000;
            for (int ui : x.myUnits) {
                const Unit& u = x.o.units[ui];
                if (!isCombatKind(u.kind)) continue;
                int r = unitRoles[u.id];
                if (r != 0 && r != 4) continue;
                int score = siteDist(x.o.sites[i], u.pos) * 10;
                if (u.kind == arena::Ballista) score += 180;
                if (u.kind == arena::Trebuchet) score += 300;
                if (u.kind == arena::Sapper) score += 30;
                if (r == 4) score -= 25;
                if (score < bestScore) {
                    bestScore = score;
                    pick = ui;
                }
            }
            if (pick < 0) break;
            unitRoles[x.o.units[pick].id] = i + 1;
            ++have;
        }
    }
}

}

namespace b {

struct Plan {
    int obs = -1;
    int kind = 0;
    int id = 0;
    int pos = 0;
    int action = 0; // 0 stay, 1 attack unit, 2 attack building, 3 field, 4 chase
    int targetId = 0;
    int targetUnitObs = -1;
    int targetBuildObs = -1;
    const int* field = nullptr;
    int chasePos = -1;
    int steps = 1;
    bool postAttack = false;
    int score = 9000;
};

static int countMainCombat(const Ctx& x) {
    int n = 0;
    for (int ui : x.myUnits) {
        const Unit& u = x.o.units[ui];
        if (!isCombatKind(u.kind)) continue;
        auto it = unitRoles.find(u.id);
        if (it != unitRoles.end() && it->second == 0) ++n;
    }
    return n;
}

static void planChase(const Ctx& x, Plan& p, const Unit& u, int chasePos, int targetId,
                      bool wantPost) {
    p.action = 4;
    p.chasePos = chasePos;
    p.targetId = targetId;
    p.steps = 1;
    p.postAttack = false;
    p.field = nullptr;
    p.score = arena::distance(u.pos, chasePos);
    if (!arena::fast(u.kind)) return;
    p.steps = 2;
    if (!wantPost || (u.kind != arena::Knight && u.kind != arena::Rider)) return;
    if (u.kind == arena::Knight) {
        p.postAttack = true;
        return;
    }
    int maxR = unitRange(x.o, arena::Rider);
    int minR = minRangeOf(arena::Rider);
    int bestAfter = 10000;
    for (int q : arena::neighbors(u.pos)) {
        if (!walkMap[q]) continue;
        bool occupiedByEnemy = false;
        for (int ei : x.enemyUnits) {
            if (x.o.units[ei].pos == q) {
                occupiedByEnemy = true;
                break;
            }
        }
        if (occupiedByEnemy) continue;
        bestAfter = std::min(bestAfter, arena::distance(q, chasePos));
    }
    if (bestAfter >= minR && bestAfter <= maxR) {
        p.steps = 1;
        p.postAttack = true;
    }
}

static void planField(const Obs& o, Plan& p, const Unit& u, const int* field) {
    p.action = 3;
    p.field = field;
    p.steps = 1;
    p.postAttack = false;
    p.targetId = 0;
    p.chasePos = -1;
    int d = (field && arena::valid(u.pos)) ? field[u.pos] : -1;
    p.score = (d >= 0 ? d : 9000);
}

static std::vector<Plan> buildPlans(const Ctx& x, const ThreatInfo& threat) {
    std::vector<Plan> plans;
    plans.reserve(x.myUnits.size());
    int mainCombat = countMainCombat(x);
    int mainSite = chooseMainSite(x);
    int nsNow = std::min(3, (int)x.o.sites.size());
    int ownedNow = 0;
    int enemySitesNow = 0;
    for (int i = 0; i < nsNow; ++i) {
        if (x.o.sites[i].owner == x.o.me) ++ownedNow;
        else if (x.o.sites[i].owner >= 0) ++enemySitesNow;
    }
    int targetDefenders = 0;
    if (mainSite >= 0) {
        for (int ei : x.enemyUnits) {
            if (siteDist(x.o.sites[mainSite], x.o.units[ei].pos) <= 5) ++targetDefenders;
        }
    }
    bool enemyBaseWeak = false;
    for (int bi : x.enemyBuildings) {
        const Building& bl = x.o.buildings[bi];
        if (bl.kind == arena::Base && bl.hp < 750) enemyBaseWeak = true;
    }
    int attackNeed = x.o.age >= 3 ? 26 : (x.o.age == 2 ? 16 : 8);
    bool holdAllSites = (nsNow > 0 && ownedNow >= nsNow && mainSite < 0 &&
                         !enemyBaseWeak && mainCombat < attackNeed);
    int assaultNeed;
    bool multiFront = (int)x.o.alive.size() > 2;
    if (ownedNow == 0) {
        assaultNeed = multiFront ? std::min(7, 2 + targetDefenders * 2)
                                 : std::min(10, 3 + targetDefenders * 2);
    } else if (ownedNow < enemySitesNow) {
        assaultNeed = std::min(14, 7 + targetDefenders * 2);
    } else if (ownedNow == enemySitesNow) {
        assaultNeed = std::min(18, 12 + targetDefenders * 2);
    } else {
        int maxAssault = (x.o.age == 1 ? 8 : std::max(12, x.o.cap - 4));
        assaultNeed = std::min(maxAssault, 22 + targetDefenders * 4);
    }
    bool holdForAssault = (mainSite >= 0 && x.o.sites[mainSite].owner != x.o.me &&
                           targetDefenders >= 1 && mainCombat < assaultNeed &&
                           !enemyBaseWeak);

    std::array<int, 3> siteRoleCount{};
    for (int i = 0; i < std::min(3, (int)x.o.sites.size()); ++i) {
        siteRoleCount[i] = countRole(x, i + 1);
    }

    for (int ui : x.myUnits) {
        const Unit& u = x.o.units[ui];
        Plan p;
        p.obs = ui;
        p.kind = u.kind;
        p.id = u.id;
        p.pos = u.pos;

        if (u.kind == arena::Medic) {
            bool woundedNear = false;
            for (int oi : x.myUnits) {
                const Unit& a = x.o.units[oi];
                if (a.id == u.id) continue;
                if (arena::distance(u.pos, a.pos) <= 2 && a.hp < maxHealthOf(a.kind, x.o.mask)) {
                    woundedNear = true;
                    break;
                }
            }
            if (woundedNear) {
                plans.push_back(p);
                continue;
            }
            int follow = -1, followDist = 10000;
            for (int oi : x.myUnits) {
                const Unit& a = x.o.units[oi];
                if (a.id == u.id || a.kind == arena::Medic) continue;
                int d = arena::distance(u.pos, a.pos);
                if (d < followDist) {
                    followDist = d;
                    follow = oi;
                }
            }
            if (follow >= 0 && followDist > 2) {
                planChase(x, p, u, x.o.units[follow].pos, -1, false);
            } else if (follow < 0 && !x.ownBases.empty()) {
                int oi = nearestOwnBaseIndex(x, u.pos);
                if (oi >= 0 && ownField[oi][u.pos] > 0) planField(x.o, p, u, ownField[oi]);
            }
            plans.push_back(p);
            continue;
        }

        if (u.ready > 0) {
            plans.push_back(p);
            continue;
        }

        int rng = unitRange(x.o, u.kind);
        int minR = minRangeOf(u.kind);
        int eu = pickAttackUnit(x, u.pos, minR, rng, u.kind);
        int bu = pickAttackBuilding(x, u.pos, minR, rng, isSiegeKind(u.kind));
        bool preferBuilding = (u.kind == arena::Sapper);
        int chosenUnit = -1, chosenBuild = -1;
        if (preferBuilding && bu >= 0) {
            chosenBuild = bu;
        } else if (eu >= 0) {
            chosenUnit = eu;
        } else if (bu >= 0) {
            chosenBuild = bu;
        }

        int setupReq = (u.kind == arena::Ballista ? 1 : (u.kind == arena::Trebuchet ? 2 : 0));
        if (setupReq > 0 && (chosenUnit >= 0 || chosenBuild >= 0) &&
            u.stationary < setupReq) {
            plans.push_back(p);
            continue;
        }

        if (chosenUnit >= 0) {
            p.action = 1;
            p.targetUnitObs = chosenUnit;
            p.targetId = x.o.units[chosenUnit].id;
            plans.push_back(p);
            continue;
        }
        if (chosenBuild >= 0) {
            p.action = 2;
            p.targetBuildObs = chosenBuild;
            p.targetId = x.o.buildings[chosenBuild].id;
            plans.push_back(p);
            continue;
        }

        auto itRole = unitRoles.find(u.id);
        int role = (itRole == unitRoles.end() ? 0 : itRole->second);

        int unitToBase = arena::distance(u.pos, threat.basePos);
        bool defendOrder = (threat.enemyObs >= 0 && role != 4 &&
                            (threat.dist <= 6 ||
                             (threat.dist <= 7 && unitToBase <= 22) ||
                             (threat.urgent && threat.nearbyEnemies >= 4 && unitToBase <= 28)));
        if (defendOrder) {
            const Unit& target = x.o.units[threat.enemyObs];
            planChase(x, p, u, target.pos, target.id,
                      u.kind == arena::Knight || u.kind == arena::Rider);
            plans.push_back(p);
            continue;
        }

        if (role >= 1 && role <= 3 && role - 1 < (int)x.o.sites.size()) {
            int si = role - 1;
            const arena::Site& s = x.o.sites[si];
            bool inside = inSiteRadius(s, u.pos, 2);
            int nearEnemy = pickNearEnemy(x, u.pos, inside ? 5 : 4);
            if (nearEnemy >= 0 && !isSiegeKind(u.kind)) {
                const Unit& e = x.o.units[nearEnemy];
                planChase(x, p, u, e.pos, e.id,
                          u.kind == arena::Knight || u.kind == arena::Rider);
            } else if (!inside && siteField[si][u.pos] >= 0) {
                planField(x.o, p, u, siteField[si]);
            }
            plans.push_back(p);
            continue;
        }

        if (role == 4) {
            bool capturing = false;
            for (int i = 0; i < std::min(3, (int)x.o.sites.size()); ++i) {
                if (x.o.sites[i].owner != x.o.me && inSiteRadius(x.o.sites[i], u.pos, 2)) {
                    capturing = true;
                    break;
                }
            }
            if (capturing) {
                plans.push_back(p);
                continue;
            }
            int si = -1, sd = 1000000;
            for (int i = 0; i < std::min(3, (int)x.o.sites.size()); ++i) {
                if (x.o.sites[i].owner == x.o.me || siteRoleCount[i] > 0) continue;
                int sc = siteDist(x.o.sites[i], u.pos) * 10;
                if (x.o.sites[i].owner >= 0) sc += 60;
                if (sc < sd) {
                    sd = sc;
                    si = i;
                }
            }
            if (si >= 0 && siteField[si][u.pos] >= 0) {
                planField(x.o, p, u, siteField[si]);
            } else {
                int bi = nearestEnemyBaseIndex(x, u.pos);
                if (bi >= 0 && outerField[bi][u.pos] >= 0) {
                    planField(x.o, p, u, outerField[bi]);
                } else {
                    int oi = nearestOwnBaseIndex(x, u.pos);
                    if (oi >= 0 && ownField[oi][u.pos] > 0) planField(x.o, p, u, ownField[oi]);
                }
            }
            plans.push_back(p);
            continue;
        }

        if (mainCombat < 3) {
            int oi = nearestOwnBaseIndex(x, u.pos);
            if (oi >= 0 && ownField[oi][u.pos] > 0) planField(x.o, p, u, ownField[oi]);
            plans.push_back(p);
            continue;
        }

        if (holdAllSites || holdForAssault) {
            int stage = -1;
            if (holdAllSites && ownedNow > 0) {
                int bestScore = 1000000;
                for (int i = 0; i < nsNow; ++i) {
                    if (x.o.sites[i].owner != x.o.me) continue;
                    int cnt = 0;
                    for (int oi : x.myUnits) {
                        if (inSiteRadius(x.o.sites[i], x.o.units[oi].pos, 2)) ++cnt;
                    }
                    int sc = cnt * 100 + siteDist(x.o.sites[i], u.pos);
                    if (sc < bestScore) {
                        bestScore = sc;
                        stage = i;
                    }
                }
            } else if (holdForAssault && ownedNow > 0 && mainSite >= 0) {
                int bestDist = 1000000;
                for (int i = 0; i < nsNow; ++i) {
                    if (x.o.sites[i].owner != x.o.me) continue;
                    int d = arena::distance(x.o.sites[i].pos, x.o.sites[mainSite].pos);
                    if (x.o.sites[i].second >= 0) {
                        d = std::min(d, arena::distance(x.o.sites[i].second,
                                                       x.o.sites[mainSite].pos));
                    }
                    if (d < bestDist) {
                        bestDist = d;
                        stage = i;
                    }
                }
            }
            if (stage >= 0 && siteField[stage][u.pos] > 0) {
                planField(x.o, p, u, siteField[stage]);
            } else {
                int oi = nearestOwnBaseIndex(x, u.pos);
                if (oi >= 0 && ownField[oi][u.pos] > 0) planField(x.o, p, u, ownField[oi]);
            }
            plans.push_back(p);
            continue;
        }

        if (mainSite >= 0) {
            int d = siteField[mainSite][u.pos];
            if (d > 0) {
                planField(x.o, p, u, siteField[mainSite]);
            } else if (!isSiegeKind(u.kind)) {
                int aggro = (u.kind == arena::Knight || u.kind == arena::Rider) ? 8
                            : (unitRange(x.o, u.kind) >= 3 ? 7 : 6);
                if (multiFront && ownedNow == 0) aggro = 2;
                int chaseEnemy = pickNearEnemy(x, u.pos, aggro);
                if (chaseEnemy >= 0) {
                    const Unit& e = x.o.units[chaseEnemy];
                    planChase(x, p, u, e.pos, e.id,
                              u.kind == arena::Knight || u.kind == arena::Rider);
                }
            }
            plans.push_back(p);
            continue;
        }

        int bi = nearestEnemyBaseIndex(x, u.pos);
        if (bi < 0) {
            int oi = nearestOwnBaseIndex(x, u.pos);
            if (oi >= 0 && ownField[oi][u.pos] > 0) planField(x.o, p, u, ownField[oi]);
            plans.push_back(p);
            continue;
        }

        const int* fld = baseField[bi];
        if (u.kind == arena::Trebuchet) fld = outerField[bi];
        else if (u.kind == arena::Archer || u.kind == arena::Gunner ||
                 u.kind == arena::Rider || u.kind == arena::Ballista) {
            fld = midField[bi];
        }
        int fd = fld[u.pos];
        if (fd > 0) {
            planField(x.o, p, u, fld);
        } else if (fd == 0 && !isSiegeKind(u.kind)) {
            int aggro = (u.kind == arena::Knight || u.kind == arena::Rider) ? 8
                        : (unitRange(x.o, u.kind) >= 3 ? 7 : 6);
            int chaseEnemy = pickNearEnemy(x, u.pos, aggro);
            if (chaseEnemy >= 0) {
                const Unit& e = x.o.units[chaseEnemy];
                planChase(x, p, u, e.pos, e.id,
                          u.kind == arena::Knight || u.kind == arena::Rider);
            }
        }
        plans.push_back(p);
        continue;
    }
    return plans;
}

static int chooseMoveDest(const Plan& p, int from, int uid, int exclude,
                          const std::array<int, 2500>& occupied,
                          const std::array<char, 2500>& willVacate,
                          const std::array<char, 2500>& claimed,
                          const std::array<char, 2500>& enemyOcc) {
    int best = -1;
    int bestScore = 100000000;
    for (int q : arena::neighbors(from)) {
        if (!walkMap[q] || claimed[q] || enemyOcc[q] || q == exclude) continue;
        int occ = occupied[q];
        if (occ >= 0 && occ != uid && !willVacate[q]) continue;
        int sc = 0;
        if (p.field) {
            int d = p.field[q];
            if (d < 0) continue;
            sc = d * 100;
        } else {
            sc = arena::distance(q, p.chasePos) * 100;
        }
        if (stopMap[q]) sc += 7;
        if (occ >= 0) sc += 3;
        if (arena::distance(q, p.chasePos) > arena::distance(from, p.chasePos)) sc += 1;
        if (sc < bestScore) {
            bestScore = sc;
            best = q;
        }
    }
    return best;
}

static void executePlans(const Ctx& x, Commands& c, const std::vector<Plan>& plans) {
    for (const Plan& p : plans) {
        if (p.action == 1 || p.action == 2) {
            c.attack(p.id, p.targetId);
        }
    }

    std::array<int, 2500> occupied;
    occupied.fill(-1);
    std::array<char, 2500> enemyOcc{};
    for (int ui : x.myUnits) {
        const Unit& u = x.o.units[ui];
        if (arena::valid(u.pos)) occupied[u.pos] = u.id;
    }
    for (int ei : x.enemyUnits) {
        int p = x.o.units[ei].pos;
        if (arena::valid(p)) enemyOcc[p] = 1;
    }

    std::vector<int> movers;
    for (int i = 0; i < (int)plans.size(); ++i) {
        if (plans[i].action == 3 || plans[i].action == 4) {
            if (plans[i].field || plans[i].chasePos >= 0) movers.push_back(i);
        }
    }
    std::sort(movers.begin(), movers.end(), [&](int a, int b) {
        if (plans[a].score != plans[b].score) return plans[a].score < plans[b].score;
        return plans[a].id < plans[b].id;
    });

    std::array<char, 2500> claimed{};
    std::array<char, 2500> willVacate{};
    for (int mi : movers) {
        const Plan& p = plans[mi];
        const Unit& u = x.o.units[p.obs];
        int origin = u.pos;
        int q1 = chooseMoveDest(p, origin, u.id, -1, occupied, willVacate, claimed, enemyOcc);
        if (q1 < 0) continue;
        int q2 = -1;
        if (p.steps >= 2 && !stopMap[q1]) {
            q2 = chooseMoveDest(p, q1, u.id, origin, occupied, willVacate, claimed, enemyOcc);
        }
        int used = (q2 >= 0 ? 2 : 1);
        claimed[q1] = 1;
        if (q2 >= 0) claimed[q2] = 1;
        willVacate[origin] = 1;
        if (p.action == 4 && p.postAttack &&
            (u.kind == arena::Knight || u.kind == arena::Rider)) {
            c.step_attack(u.id, q1, p.targetId, used == 2 ? q2 : -1);
        } else {
            c.step(u.id, q1, used == 2 ? q2 : -1);
        }
    }
}

}

namespace b {

static void doMicro(const Ctx& x, Commands& c) {
    if (x.myUnits.empty()) return;
    assignRoles(x);
    ThreatInfo threat = findThreat(x);

    int neb = std::min(8, (int)x.enemyBases.size());
    for (int i = 0; i < neb; ++i) {
        fieldAroundTile(baseField[i], x.enemyBases[i], 2);
        fieldAroundTile(midField[i], x.enemyBases[i], 4);
        fieldAroundTile(outerField[i], x.enemyBases[i], 6);
    }
    int nob = std::min(8, (int)x.ownBases.size());
    for (int i = 0; i < nob; ++i) {
        fieldAroundTile(ownField[i], x.ownBases[i], 3);
    }
    int ns = std::min(3, (int)x.o.sites.size());
    for (int i = 0; i < ns; ++i) {
        fieldAroundSite(siteField[i], x.o.sites[i]);
        fieldAroundSiteStage(stageField[i], x.o.sites[i]);
    }

    std::vector<Plan> plans = buildPlans(x, threat);
    executePlans(x, c, plans);
}

}

void act(const arena::Obs& o, arena::Commands& c) {
    b::Ctx x(o);
    b::prepareMap(o);
    int budget = o.money;
    b::doMacro(x, c, budget);
    b::doMicro(x, c);
    c.think("macro+shrine");
}
