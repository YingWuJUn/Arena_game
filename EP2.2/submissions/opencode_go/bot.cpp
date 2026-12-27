#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace arena;

namespace {
constexpr int N = 2500;
constexpr int INF = 30000;
constexpr int MAX_TEAMS = 5;
constexpr int MAX_SITES = 4;

struct Plan {
    int kind;
    int pos;
    int rad;
    int ore;
};

static bool g_init = false;
static std::string g_tiles;
static int g_me = -1;
static int g_nteams = 0;
static std::array<std::array<short, N>, MAX_TEAMS> g_baseField;
static std::array<bool, MAX_TEAMS> g_baseFieldReady{};
static std::array<std::array<short, N>, MAX_SITES> g_siteField;
static std::array<std::array<short, N>, MAX_SITES> g_siteSecondField;
static std::array<bool, MAX_SITES> g_siteFieldReady{};
static std::array<bool, MAX_SITES> g_siteSecondReady{};
static int g_nsites = 0;
static std::array<int, MAX_SITES> g_sitePos{};
static std::array<int, MAX_SITES> g_siteSecond{};
static std::unordered_map<int, int> g_role;
static int g_waveSize = 0;
static int g_pushSite = -1;
static int g_pushUntil = 0;
static long long g_lastOwnHpSum = -1;
static int g_lastOwnBldCount = 0;
static int g_lastBaseHurtRound = -1000;

static bool landTile(char t) {
    return t == '.' || t == '^';
}

static bool passableTerrain(char t) {
    return walkableTerrain(t);
}

static void bfsTerrain(int start, short* d) {
    for (int i = 0; i < N; ++i) d[i] = INF;
    if (!valid(start)) return;
    static int q[N];
    int head = 0, tail = 0;
    d[start] = 0;
    q[tail++] = start;
    while (head < tail) {
        int cur = q[head++];
        int nd = d[cur] + 1;
        for (int nb : neighbors(cur)) {
            if (d[nb] != INF) continue;
            if (!passableTerrain(g_tiles[nb])) continue;
            d[nb] = (short)nd;
            q[tail++] = nb;
        }
    }
}

static void initGame(const Obs& o) {
    g_init = true;
    g_tiles = o.tiles;
    g_me = o.me;
    g_nteams = (int)o.bases.size();
    if (g_nteams > MAX_TEAMS) g_nteams = MAX_TEAMS;
    g_baseFieldReady.fill(false);
    g_siteFieldReady.fill(false);
    g_siteSecondReady.fill(false);
    g_role.clear();
    g_waveSize = 0;
    g_pushSite = -1;
    g_pushUntil = 0;
    g_lastOwnHpSum = -1;
    g_lastOwnBldCount = 0;
    g_lastBaseHurtRound = -1000;
    g_nsites = (int)o.sites.size();
    if (g_nsites > MAX_SITES) g_nsites = MAX_SITES;
    for (int i = 0; i < g_nsites; ++i) {
        g_sitePos[i] = o.sites[i].pos;
        g_siteSecond[i] = o.sites[i].second;
    }
    // Base distance fields are built once; bases are fixed map anchors.
    for (int i = 0; i < g_nteams; ++i) {
        bfsTerrain(o.bases[i], g_baseField[i].data());
        g_baseFieldReady[i] = true;
    }
    for (int i = 0; i < g_nsites; ++i) {
        bfsTerrain(g_sitePos[i], g_siteField[i].data());
        g_siteFieldReady[i] = true;
        if (g_siteSecond[i] >= 0 && g_siteSecond[i] != g_sitePos[i]) {
            bfsTerrain(g_siteSecond[i], g_siteSecondField[i].data());
            g_siteSecondReady[i] = true;
        }
    }
}

static int maxHealthOf(int kind, int age) {
    int h = health[kind];
    if (kind == Base) {
        if (age >= 2) h += 600;
        if (age >= 3) h += 800;
    }
    return h;
}

static bool planConflict(int pos, int rad, int ore, const std::vector<Plan>& plans) {
    for (const Plan& pl : plans) {
        int gap = distance(pos, pl.pos) - rad - pl.rad;
        if (gap <= std::max(rad, pl.rad)) return true;
        if (ore >= 0 && pl.ore == ore) return true;
    }
    return false;
}

static int nearestSiteAnchor(const Obs& o) {
    int best = o.bases[o.me];
    int bd = 1000000;
    for (int i = 0; i < (int)o.sites.size(); ++i) {
        int d = distance(o.bases[o.me], o.sites[i].pos);
        if (d < bd) { bd = d; best = o.sites[i].pos; }
        if (o.sites[i].second >= 0) {
            int d2 = distance(o.bases[o.me], o.sites[i].second);
            if (d2 < bd) { bd = d2; best = o.sites[i].second; }
        }
    }
    return best;
}

static int findCollectorSpot(const Obs& o, int anchor, const std::vector<Plan>& plans,
                             int& outOre, int moneyAvailable) {
    if (moneyAvailable < prices[Collector]) return -1;
    int ownBase = o.bases[o.me];
    int best = -1, bestOre = -1, bestScore = 1000000000;
    for (const Ore& m : o.ores) {
        if (m.left == 0) continue;
        if (m.owner >= 0) continue;
        if (m.left > 0 && m.left < 90) continue;
        bool plannedOre = false;
        for (const Plan& pl : plans) if (pl.ore == m.pos) { plannedOre = true; break; }
        if (plannedOre) continue;
        for (int p : neighbors(m.pos)) {
            if (!valid(p) || !landTile(o.tiles[p])) continue;
            if (planConflict(p, 0, m.pos, plans)) continue;
            if (!o.can_build(Collector, p, m.pos)) continue;
            int score = distance(p, ownBase) * 10 + distance(p, anchor) * 2;
            if (o.tiles[m.pos] == '*') score -= 22;
            if (m.left > 0) score -= 4;
            if (m.owner == -2 || m.left < 0) score += 3;
            if (score < bestScore) {
                bestScore = score;
                best = p;
                bestOre = m.pos;
            }
        }
    }
    outOre = bestOre;
    return best;
}

static int findBuildSpot(const Obs& o, int kind, int anchor, const std::vector<Plan>& plans) {
    int ownBase = o.bases[o.me];
    int rad = radius(kind);
    int best = -1, bestScore = 1000000000;

    std::vector<int> oreTiles;
    for (const Ore& m : o.ores) {
        if (m.left == 0 || m.owner >= 0) continue;
        for (int q : neighbors(m.pos)) {
            if (valid(q) && landTile(o.tiles[q])) oreTiles.push_back(q);
        }
    }

    for (int p = 0; p < N; ++p) {
        if (!landTile(o.tiles[p])) continue;
        if (rad == 1) {
            if (neighbors(p).size() != 6) continue;
            bool ok = true;
            for (int q : neighbors(p)) {
                if (!landTile(o.tiles[q])) { ok = false; break; }
            }
            if (!ok) continue;
        }
        bool ext = false;
        for (const Building& b : o.buildings) {
            if (b.team != o.me || b.left != 0 || !extends(b.kind)) continue;
            int gap = distance(p, b.pos) - rad - radius(b.kind);
            if (gap <= 5) { ext = true; break; }
        }
        if (!ext) continue;
        if (planConflict(p, rad, -1, plans)) continue;
        if (!o.can_build(kind, p)) continue;
        int dBase = distance(p, ownBase);
        int dAnchor = distance(p, anchor);
        int score = dBase * 4 + dAnchor * 3;
        if (rad == 1) {
            int danger = 0;
            for (int q : oreTiles) if (distance(p, q) <= 2) ++danger;
            score += danger * 26;
            int hill = 0;
            if (o.tiles[p] == '^') ++hill;
            for (int q : neighbors(p)) if (o.tiles[q] == '^') ++hill;
            score -= hill;
        }
        // Prefer sites/map-center direction lightly for forward buildings.
        if (o.tiles[p] == '^') score -= 1;
        if (score < bestScore) {
            bestScore = score;
            best = p;
        }
    }
    return best;
}

static bool isTrainingBuilding(int kind) {
    return kind == Barracks || kind == Castle;
}

static bool isSiegeUnit(int kind) {
    return kind == Sapper || kind == Ballista || kind == Trebuchet;
}

static int unitPriority(int kind) {
    if (kind == Medic) return 45;
    if (kind == Trebuchet) return 42;
    if (kind == Ballista) return 38;
    if (kind == Gunner) return 34;
    if (kind == Archer || kind == Rider) return 28;
    if (kind == Knight) return 24;
    if (kind == Sapper) return 18;
    if (kind == Shield) return 10;
    return 8;
}

static int buildingPriority(int kind) {
    if (kind == Cannon) return 45;
    if (kind == Tower) return 38;
    if (kind == Castle) return 34;
    if (kind == Barracks) return 28;
    if (kind == Academy) return 22;
    if (kind == Workshop) return 16;
    if (kind == Base) return 14;
    if (kind == Beacon) return 8;
    if (kind == Collector) return 6;
    return 2;
}

static int effRangeOf(int kind, int mask) {
    int r = ranges[kind];
    if ((mask & (1 << Powder)) &&
        (kind == Archer || kind == Rider || kind == Gunner)) ++r;
    return r;
}

static bool needSetup(int kind, const Unit& u) {
    if (kind == Ballista) return u.stationary < 1;
    if (kind == Trebuchet) return u.stationary < 2;
    return false;
}

static bool inSiteZone(int pos, int s, const std::array<int, MAX_SITES>& p1,
                       const std::array<int, MAX_SITES>& p2) {
    if (distance(pos, p1[s]) <= 2) return true;
    if (p2[s] >= 0 && distance(pos, p2[s]) <= 2) return true;
    return false;
}

static int stepTowardField(const Obs& o, int pos, const short* d, int goal,
                           const std::array<unsigned char, N>& occ) {
    int best = -1;
    int bestD = d[pos];
    int bestHex = 1000000;
    for (int q : neighbors(pos)) {
        if (!o.walk(q) || occ[q]) continue;
        int dq = d[q];
        int hq = distance(q, goal);
        if (dq < bestD || (dq == bestD && dq < INF && hq < bestHex)) {
            bestD = dq;
            bestHex = hq;
            best = q;
        }
    }
    if (best >= 0) return best;
    // Local detour: pick a walkable free neighbor that still makes progress.
    int alt = -1;
    int altScore = 100000000;
    for (int q : neighbors(pos)) {
        if (!o.walk(q) || occ[q]) continue;
        int dq = d[q];
        if (dq >= INF) continue;
        int sc = dq * 8 + distance(q, goal) * 2;
        if (sc < altScore) { altScore = sc; alt = q; }
    }
    return alt;
}

static int secondFieldStep(const Obs& o, int first, int prev, const short* d,
                           int goal, const std::array<unsigned char, N>& occ) {
    int best = -1;
    int bestD = d[first];
    int bestHex = 1000000;
    for (int q : neighbors(first)) {
        if (q == prev) continue;
        if (!o.walk(q) || occ[q]) continue;
        int dq = d[q];
        int hq = distance(q, goal);
        if (dq < bestD || (dq == bestD && dq < INF && hq < bestHex)) {
            bestD = dq;
            bestHex = hq;
            best = q;
        }
    }
    return best;
}

static int greedyStep(const Obs& o, int pos, int goal,
                      const std::array<unsigned char, N>& occ) {
    int best = -1;
    int bestD = distance(pos, goal);
    int bestTie = 1000000;
    for (int q : neighbors(pos)) {
        if (!o.walk(q) || occ[q]) continue;
        int dq = distance(q, goal);
        int tie = std::abs(q % 50 - goal % 50) + std::abs(q / 50 - goal / 50);
        if (dq < bestD || (dq == bestD && tie < bestTie)) {
            bestD = dq;
            bestTie = tie;
            best = q;
        }
    }
    if (best >= 0) return best;
    int alt = -1, altD = 1000000;
    for (int q : neighbors(pos)) {
        if (!o.walk(q) || occ[q]) continue;
        int dq = distance(q, goal);
        if (dq < altD) { altD = dq; alt = q; }
    }
    return alt;
}

static int greedySecond(const Obs& o, int first, int prev, int goal,
                        const std::array<unsigned char, N>& occ) {
    int best = -1;
    int bestD = distance(first, goal);
    int bestTie = 1000000;
    for (int q : neighbors(first)) {
        if (q == prev) continue;
        if (!o.walk(q) || occ[q]) continue;
        int dq = distance(q, goal);
        int tie = std::abs(q % 50 - goal % 50) + std::abs(q / 50 - goal / 50);
        if (dq < bestD || (dq == bestD && tie < bestTie)) {
            bestD = dq;
            bestTie = tie;
            best = q;
        }
    }
    return best;
}
} // namespace

static std::array<double, 21> g_enemyW{};
static double g_enemyTotal = 0.0;

static std::array<double, 21> unitWeights(const Obs& o) {
    double f[21]{};
    if (g_enemyTotal > 0.01) {
        for (int i = 0; i < 21; ++i) f[i] = g_enemyW[i] / g_enemyTotal;
    }
    double w[21]{};
    w[Spear] = 1.00;
    w[Shield] = 0.90;
    w[Archer] = 1.05;
    w[Knight] = 1.25;
    w[Rider] = 0.28;
    w[Gunner] = 1.15;

    double fS = f[Spear], fH = f[Shield], fA = f[Archer], fK = f[Knight];
    double fR = f[Rider], fG = f[Gunner];
    double fM = f[Medic] + f[Scout];
    double fSiege = f[Sapper] + f[Ballista] + f[Trebuchet];
    w[Archer] += 1.35 * fS;
    w[Gunner] += 0.95 * fS;
    w[Rider] += 0.85 * fS;
    w[Knight] -= 0.95 * fS;
    w[Shield] += 0.25 * fS;
    w[Knight] += 1.10 * fH;
    w[Gunner] += 1.45 * fH;
    w[Archer] -= 0.45 * fH;
    w[Rider] -= 0.25 * fH;
    w[Shield] += 1.75 * fA;
    w[Knight] += 1.35 * fA;
    w[Spear] -= 0.40 * fA;
    w[Gunner] -= 0.30 * fA;
    w[Archer] -= 0.35 * fA;
    w[Spear] += 1.75 * fK;
    w[Shield] -= 0.45 * fK;
    w[Gunner] -= 0.35 * fK;
    w[Rider] -= 0.15 * fK;
    w[Archer] -= 0.20 * fK;
    w[Shield] += 1.25 * fR;
    w[Spear] += 0.85 * fR;
    w[Knight] += 0.45 * fR;
    w[Archer] -= 0.20 * fR;
    w[Knight] += 1.55 * fG;
    w[Spear] -= 0.60 * fG;
    w[Shield] -= 0.25 * fG;
    w[Archer] += 0.25 * fG;
    w[Rider] += 0.15 * fG;
    w[Knight] += 0.85 * fSiege;
    w[Archer] += 0.95 * fSiege;
    w[Gunner] += 0.55 * fSiege;
    w[Rider] += 0.80 * fSiege;
    w[Knight] += 0.25 * fM;

    std::array<double, 21> ww{};
    for (int k : {Spear, Shield, Archer, Knight, Rider, Gunner}) {
        if (!o.unlocked(k)) continue;
        ww[k] = std::max(0.06, w[k]);
    }
    return ww;
}

static int chooseUnitKind(const Obs& o, const std::array<int, 21>& cnt, int total) {
    if (total == 0) return Spear;
    std::array<double, 21> ww = unitWeights(o);
    double sum = 0.0;
    for (int k : {Spear, Shield, Archer, Knight, Rider, Gunner}) sum += ww[k];
    if (sum <= 0.0) return Spear;
    int best = Spear;
    double bestScore = -1e9;
    for (int k : {Spear, Shield, Archer, Knight, Rider, Gunner}) {
        if (ww[k] <= 0.0) continue;
        double desired = (double)total * ww[k] / sum;
        double sc = desired - (double)cnt[k];
        if (sc > bestScore) { bestScore = sc; best = k; }
    }
    return best;
}

static int chooseAffordableKind(const Obs& o, const std::array<int, 21>& cnt, int total,
                                int maxPrice, int localPop, int localCap) {
    std::array<double, 21> ww = unitWeights(o);
    double sum = 0.0;
    for (int k : {Spear, Shield, Archer, Knight, Rider, Gunner}) sum += ww[k];
    if (sum <= 0.0) return -1;
    int best = -1;
    double bestScore = -1e9;
    for (int k : {Spear, Shield, Archer, Knight, Rider, Gunner}) {
        if (ww[k] <= 0.0) continue;
        if (prices[k] > maxPrice) continue;
        if (localPop + weight(k) > localCap) continue;
        double desired = (double)total * ww[k] / sum;
        double sc = desired - (double)cnt[k];
        if (sc > bestScore) { bestScore = sc; best = k; }
    }
    return best;
}

static int chooseFallbackKind(const Obs& o, const std::array<int, 21>& cnt, int total) {
    // Cheapest sensible unit when the preferred pick is not affordable.
    if (cnt[Spear] * 4 <= total + 1) return Spear;
    if (o.age >= 2 && o.unlocked(Shield) && cnt[Shield] * 5 < total) return Shield;
    if (o.unlocked(Archer) && cnt[Archer] * 3 <= total) return Archer;
    return Spear;
}

void act(const Obs& o, arena::Commands& c) {
    static int lastRound = -1;
    if (!g_init) initGame(o);
    if (o.round == lastRound) return;
    lastRound = o.round;

    int ownBase = o.bases[o.me];
    int money = o.money;
    std::vector<Plan> plans;
    plans.reserve(8);

    int bTot = 0, bDone = 0, cTot = 0, cDone = 0;
    int casTot = 0, casDone = 0, acTot = 0, acDone = 0, wTot = 0, wDone = 0;
    int towerTot = 0, cannonTot = 0;
    int workshopPos = -1, firstBarracksPos = -1;
    int baseId = -1;
    int ownCount = 0;
    std::array<int, 21> cnt{};
    std::vector<const Unit*> ownUnits;
    for (const Building& b : o.buildings) {
        if (b.team != o.me) continue;
        if (b.kind == Base) baseId = b.id;
        if (b.kind == Barracks) {
            ++bTot;
            if (b.left == 0) ++bDone;
            if (firstBarracksPos < 0) firstBarracksPos = b.pos;
        } else if (b.kind == Collector) {
            ++cTot; if (b.left == 0) ++cDone;
        } else if (b.kind == Castle) {
            ++casTot; if (b.left == 0) ++casDone;
        } else if (b.kind == Academy) {
            ++acTot; if (b.left == 0) ++acDone;
        } else if (b.kind == Workshop) {
            ++wTot; if (b.left == 0) ++wDone;
            if (workshopPos < 0) workshopPos = b.pos;
        } else if (b.kind == Tower) {
            ++towerTot;
        } else if (b.kind == Cannon) {
            ++cannonTot;
        }
    }
    g_enemyW.fill(0.0);
    g_enemyTotal = 0.0;
    for (const Unit& u : o.units) {
        if (u.team == o.me) {
            ++ownCount;
            if (u.kind >= 0 && u.kind <= Cannon) ++cnt[u.kind];
            ownUnits.push_back(&u);
        } else {
            ++g_enemyW[u.kind];
            g_enemyTotal += 1.0;
        }
    }
    for (const Memory& m : o.last_seen) {
        if (o.round - m.round <= 24 && m.kind >= 0 && m.kind <= Cannon) {
            g_enemyW[m.kind] += 0.35;
            g_enemyTotal += 0.35;
        }
    }
    int frontAnchor = nearestSiteAnchor(o);

    auto addBarracks = [&](int pos) {
        c.build(Barracks, pos);
        plans.push_back({Barracks, pos, radius(Barracks), -1});
        money -= prices[Barracks];
        ++bTot;
    };
    auto addCollector = [&](int pos, int ore) {
        c.build(Collector, pos, ore);
        plans.push_back({Collector, pos, 0, ore});
        money -= prices[Collector];
        ++cTot;
    };
    auto addOther = [&](int kind, int pos) {
        c.build(kind, pos);
        plans.push_back({kind, pos, radius(kind), -1});
        money -= prices[kind];
        if (kind == Castle) ++casTot;
        else if (kind == Academy) ++acTot;
        else if (kind == Workshop) ++wTot;
        else if (kind == Barracks) ++bTot;
    };

    auto tryCollector = [&](int minBudget) -> bool {
        if (money < prices[Collector] || money < minBudget) return false;
        int ore = -1;
        int p = findCollectorSpot(o, frontAnchor, plans, ore, money);
        if (p < 0) return false;
        addCollector(p, ore);
        return true;
    };
    auto tryBarracks = [&](int minBudget) -> bool {
        if (money < prices[Barracks] || money < minBudget) return false;
        int p = findBuildSpot(o, Barracks, frontAnchor, plans);
        if (p < 0) return false;
        addBarracks(p);
        return true;
    };
    auto tryBuilding = [&](int kind, int anchor, int minBudget) -> bool {
        if (money < prices[kind] || money < minBudget) return false;
        int p = findBuildSpot(o, kind, anchor, plans);
        if (p < 0) return false;
        addOther(kind, p);
        if (kind == Barracks) ++bTot;
        return true;
    };

    bool issuedUpgrade = false;
    bool issuedResearch = false;

    if (o.round == 0) {
        // Opening: two collectors and one barracks immediately.
        tryCollector(prices[Collector]);
        tryCollector(prices[Collector]);
        if (bTot == 0) tryBarracks(prices[Barracks]);
    } else {
        // Age upgrades are time-critical; start them before optional spending.
        if (o.age == 1 && o.upgrade == 0 && money >= 280) {
            c.upgrade();
            money -= 280;
            issuedUpgrade = true;
        } else if (o.age == 2 && o.upgrade == 0 && casDone > 0 && money >= 520) {
            c.upgrade();
            money -= 520;
            issuedUpgrade = true;
        }

        // Mandatory age-2 / age-3 buildings and research.
        if (o.age == 1) {
            if (bTot == 0 && money >= prices[Barracks]) tryBarracks(prices[Barracks]);
        } else if (o.age == 2) {
            if (casTot == 0 && money >= prices[Castle]) {
                tryBuilding(Castle, ownBase, prices[Castle]);
            }
        } else if (o.age >= 3) {
            if (acTot == 0 && money >= prices[Academy]) {
                tryBuilding(Academy, ownBase, prices[Academy]);
            }
            if (acDone > 0 && o.research < 0) {
                int order[3] = {Veterans, Powder, Mining};
                for (int t : order) {
                    if (o.mask & (1 << t)) continue;
                    int pr = tech_price(t);
                    if (pr > 0 && money >= pr) {
                        c.research(t);
                        money -= pr;
                        issuedResearch = true;
                    }
                    break;
                }
            }
        }
    }

    // Strategic reserve: preserve the next major upgrade/research target.
    bool upNow = (o.upgrade > 0) || issuedUpgrade;
    bool resNow = (o.research >= 0) || issuedResearch;
    int reserve = 0;
    if (o.age == 1) {
        reserve = upNow ? 260 : 280; // during the upgrade, save the castle price
    } else if (o.age == 2) {
        if (upNow) reserve = 0;
        else reserve = (casTot == 0 ? 260 : 520);
    } else {
        if (resNow) {
            reserve = 0;
        } else if (acTot == 0) {
            reserve = 180;
        } else {
            int order[3] = {Veterans, Powder, Mining};
            for (int t : order) {
                if (o.mask & (1 << t)) continue;
                reserve = tech_price(t);
                break;
            }
        }
    }
    auto canSpare = [&](int kind) -> bool {
        int pr = prices[kind];
        return money >= pr && money - pr >= reserve;
    };

    int minArmy = 0;
    if (o.age == 1) minArmy = 2;
    else if (o.age == 2) minArmy = upNow ? 24 : (casTot == 0 ? 2 : 5);
    else minArmy = 14;

    int localPop = o.pop;
    int localCap = o.cap;
    int totalPlanned = ownCount;

    if (o.round != 0 && o.age == 1) {
        // Essential early collectors; retry after the barracks extends reach.
        if (cTot < 2 && money >= prices[Collector]) {
            tryCollector(prices[Collector]);
        } else if (cTot < 3 && canSpare(Collector)) {
            tryCollector(prices[Collector]);
        }
    }

    // Optional infrastructure: try priorities in order; save for the first
    // affordable target, and skip targets that cannot currently be placed.
    int optionalKind = 0;
    if (o.round != 0 && reserve == 0 && o.age >= 2) {
        std::vector<int> cand;
        bool underPressure = (o.round - g_lastBaseHurtRound <= 25);
        if (o.age == 2) {
            if (bTot < 2) cand.push_back(Barracks);
            if (cTot < 5) cand.push_back(Collector);
            bool infra = (o.pop >= 20 || underPressure);
            if (infra && towerTot < 2 && casTot > 0) cand.push_back(Tower);
            if (infra && wTot == 0 && bTot >= 2) cand.push_back(Workshop);
        } else if (o.age >= 3) {
            if (bTot < 3) cand.push_back(Barracks);
            if (cTot < 6) cand.push_back(Collector);
            bool infra = (o.pop >= 24 || underPressure || o.round >= 240);
            if (infra) {
                if ((o.mask & (1 << Powder)) && cannonTot < 2 && towerTot >= 1 &&
                    (casDone > 0 || o.upgrade > 0)) cand.push_back(Cannon);
                if (towerTot < 2) cand.push_back(Tower);
                if (wTot == 0 && bTot >= 2) cand.push_back(Workshop);
            }
            if ((o.mask & 7) == 7 && bTot < 6 && o.pop >= o.cap - 1) {
                cand.push_back(Barracks);
            }
            if ((o.mask & 7) == 7 && money >= 500) {
                if ((o.mask & (1 << Powder)) && cannonTot < 5 && towerTot >= 2) {
                    cand.push_back(Cannon);
                }
                if (towerTot < 5) cand.push_back(Tower);
            }
        }
        for (int k : cand) {
            if (!canSpare(k)) { optionalKind = k; break; }
            bool ok = false;
            if (k == Barracks) {
                ok = tryBarracks(prices[Barracks]);
            } else if (k == Collector) {
                ok = tryCollector(prices[Collector]);
            } else if (k == Tower) {
                ok = tryBuilding(Tower, ownBase, prices[Tower]);
            } else if (k == Cannon) {
                ok = tryBuilding(Cannon, ownBase, prices[Cannon]);
            } else if (k == Workshop) {
                int anchor = firstBarracksPos >= 0 ? firstBarracksPos : ownBase;
                ok = tryBuilding(Workshop, anchor, prices[Workshop]);
            }
            if (ok) break;
        }
    }
    int buildReserveNeed = (optionalKind != 0 ? prices[optionalKind] : 0);

    int fieldCount = ownCount;
    auto canTrainKind = [&](int kind) -> bool {
        if (!o.unlocked(kind)) return false;
        int pr = prices[kind];
        if (localPop + weight(kind) > localCap) return false;
        if (money < pr) return false;
        if (fieldCount >= minArmy && money - pr < reserve) return false;
        if (money - pr < buildReserveNeed) return false;
        return true;
    };
    (void)canSpare;

    std::vector<const Building*> trainers;
    for (const Building& b : o.buildings) {
        if (b.team == o.me && b.left == 0 && b.hp > 0 && isTrainingBuilding(b.kind)) {
            trainers.push_back(&b);
        }
    }
    std::sort(trainers.begin(), trainers.end(), [](const Building* a, const Building* b) {
        int pa = (a->kind == Castle ? 0 : 1);
        int pb = (b->kind == Castle ? 0 : 1);
        if (pa != pb) return pa < pb;
        if (a->queue != b->queue) return a->queue < b->queue;
        return a->id < b->id;
    });
    int maxQueue = 1;
    if (o.age >= 2) maxQueue = (reserve == 0 ? 3 : 2);
    for (const Building* b : trainers) {
        int queuedNow = b->queue;
        int limit = maxQueue;
        if (b->kind == Castle && limit < 3) limit += 1;
        for (int qi = queuedNow; qi < limit; ++qi) {
            if (c.orders.size() >= 480) break;
            int k = chooseUnitKind(o, cnt, totalPlanned);
            int trebLimit = ((o.mask & 7) == 7 ? 4 : 2);
            bool trebTurn = (o.age >= 3 && (o.mask & (1 << Powder)) &&
                             totalPlanned >= 14 && cnt[Trebuchet] < trebLimit &&
                             fieldCount >= minArmy && money - prices[Trebuchet] >= reserve &&
                             money >= 300);
            if (trebTurn && canTrainKind(Trebuchet)) k = Trebuchet;
            if (!canTrainKind(k)) {
                if (prices[k] >= 85 && money < prices[k]) break;
                int maxPrice = money - buildReserveNeed;
                if (fieldCount >= minArmy) maxPrice = std::min(maxPrice, money - reserve);
                maxPrice = std::min(maxPrice, money);
                int alt = chooseAffordableKind(o, cnt, totalPlanned, maxPrice, localPop, localCap);
                if (alt < 0) break;
                k = alt;
            }
            c.train(b->id, k);
            money -= prices[k];
            localPop += weight(k);
            ++totalPlanned;
            ++cnt[k];
        }
    }

    int popNow = localPop;
    (void)popNow;
    (void)baseId;
    (void)frontAnchor;
    (void)issuedResearch;
    (void)addBarracks;
    (void)bDone;
    (void)cDone;
    (void)wDone;
    (void)workshopPos;

    // ---------- Threat assessment and roles ----------
    long long ownHpSum = 0;
    int ownBldCount = 0;
    int baseHp = 0;
    for (const Building& b : o.buildings) {
        if (b.team == o.me) {
            ownHpSum += b.hp;
            ++ownBldCount;
            if (b.kind == Base) baseHp = b.hp;
        }
    }
    int maxBaseHp = maxHealthOf(Base, o.age);
    int critPct = (o.age >= 3 ? 55 : 70);
    bool baseCritical = (baseHp > 0 && baseHp * 100 < maxBaseHp * critPct);
    long long hpDrop = (g_lastOwnHpSum >= 0 ? g_lastOwnHpSum - ownHpSum : 0);
    bool bldLost = (g_lastOwnHpSum >= 0 && ownBldCount < g_lastOwnBldCount);
    if (g_lastOwnHpSum >= 0 &&
        (hpDrop >= 120 || bldLost || (baseCritical && hpDrop > 0))) {
        g_lastBaseHurtRound = o.round;
    }
    g_lastOwnHpSum = ownHpSum;
    g_lastOwnBldCount = ownBldCount;
    bool baseThreat = (o.round - g_lastBaseHurtRound <= 4);
    if (!baseThreat) {
        for (const Unit& e : o.units) {
            if (e.team == o.me) continue;
            if (distance(e.pos, ownBase) <= 4) { baseThreat = true; break; }
        }
    }

    int enemyBaseIdx = -1;
    int enemyBaseBest = 1000000;
    for (int i = 0; i < (int)o.bases.size(); ++i) {
        if (i == o.me || i >= (int)o.alive.size() || !o.alive[i]) continue;
        int d = distance(ownBase, o.bases[i]);
        if (d < enemyBaseBest) { enemyBaseBest = d; enemyBaseIdx = i; }
    }

    // Persistent unit roles: -1 reserve/home, -3 committed attack wave, >=0 shrine guard.
    for (const Unit* up : ownUnits) {
        auto it = g_role.find(up->id);
        if (it == g_role.end()) g_role[up->id] = -1;
        else {
            int r = it->second;
            if (r >= g_nsites || r < -4) it->second = -1;
        }
    }
    std::array<int, MAX_SITES> guardCount{};
    for (const Unit* up : ownUnits) {
        int r = g_role[up->id];
        if (r >= 0 && r < g_nsites) ++guardCount[r];
    }
    int totalOwn = (int)ownUnits.size();
    int wantGuards = 0;
    if (totalOwn >= 1) ++wantGuards;
    if (totalOwn >= 2) ++wantGuards;
    if (totalOwn >= 3) ++wantGuards;
    if (totalOwn >= 5) ++wantGuards;
    if (totalOwn >= 7) ++wantGuards;
    if (totalOwn >= 9) ++wantGuards;

    std::array<int, MAX_SITES> targetGuards{};
    for (int s = 0; s < g_nsites; ++s) {
        if (o.sites[s].owner == o.me) {
            bool contested = (o.sites[s].claim >= 0 && o.sites[s].claim != o.me);
            targetGuards[s] = contested ? 2 : 1;
        } else if (o.sites[s].owner < 0) {
            targetGuards[s] = 2;
        } else if (o.sites[s].claim == o.me && o.sites[s].progress >= 8) {
            targetGuards[s] = 1;
        } else {
            // In duels the field army breaks fortified shrines; in free-for-all
            // a lone contesting guard keeps pressure on enemy-held shrines.
            targetGuards[s] = (g_nteams >= 3 ? 1 : 0);
        }
    }
    // Free surplus garrison troops from captured shrines for the field army.
    for (int s = 0; s < g_nsites; ++s) {
        while (guardCount[s] > targetGuards[s]) {
            int relId = -1, far = -1;
            for (const Unit* up : ownUnits) {
                if (g_role[up->id] != s) continue;
                int d = distance(up->pos, o.sites[s].pos);
                if (d > far) { far = d; relId = up->id; }
            }
            if (relId < 0) break;
            g_role[relId] = -1;
            --guardCount[s];
        }
    }
    int totalGuards = 0;
    for (int s = 0; s < g_nsites; ++s) totalGuards += guardCount[s];
    for (int iter = 0; iter < 12 && totalGuards < wantGuards; ++iter) {
        int bestS = -1, bestSS = 100000000;
        for (int s = 0; s < g_nsites; ++s) {
            if (guardCount[s] >= targetGuards[s]) continue;
            int sc = distance(ownBase, o.sites[s].pos) * 4;
            if (o.sites[s].owner == o.me) sc += 30;
            if (o.sites[s].claim == o.me) sc -= 20;
            if (o.sites[s].owner == o.me && o.sites[s].claim >= 0 &&
                o.sites[s].claim != o.me) sc -= 45;
            else if (o.sites[s].claim >= 0 && o.sites[s].claim != o.me) sc -= 15;
            if (sc < bestSS) { bestSS = sc; bestS = s; }
        }
        if (bestS < 0) break;
        int bestId = -1, bestUS = 100000000;
        for (const Unit* up : ownUnits) {
            if (g_role[up->id] != -1) continue;
            int d = distance(up->pos, o.sites[bestS].pos);
            if (o.sites[bestS].second >= 0) {
                d = std::min(d, distance(up->pos, o.sites[bestS].second));
            }
            int score = d * 3 + distance(up->pos, ownBase);
            if (score < bestUS) { bestUS = score; bestId = up->id; }
        }
        if (bestId < 0) break;
        g_role[bestId] = bestS;
        ++guardCount[bestS];
        ++totalGuards;
    }

    // Coordinated attack waves: reserves gather at home, then commit together.
    int attackingCount = 0, reserveCount = 0;
    for (const Unit* up : ownUnits) {
        int r = g_role[up->id];
        if (r == -3) ++attackingCount;
        else if (r == -1) ++reserveCount;
    }
    if (attackingCount == 0) {
        int waveMin = 100000;
        if (enemyBaseIdx >= 0 && reserveCount >= waveMin && !baseThreat) {
            for (const Unit* up : ownUnits) {
                if (g_role[up->id] == -1) g_role[up->id] = -3;
            }
            g_waveSize = reserveCount;
            attackingCount = reserveCount;
            reserveCount = 0;
        }
    } else {
        if (attackingCount * 2 <= g_waveSize || attackingCount < 2) {
            for (const Unit* up : ownUnits) {
                if (g_role[up->id] == -3) g_role[up->id] = -4;
            }
            attackingCount = 0;
            g_waveSize = 0;
        }
    }

    std::sort(ownUnits.begin(), ownUnits.end(), [](const Unit* a, const Unit* b) {
        return a->id < b->id;
    });

    std::array<unsigned char, N> occ{};
    for (const Unit& u : o.units) {
        if (valid(u.pos)) occ[u.pos] = 1;
    }

    int enemySites = 0;
    for (int s = 0; s < g_nsites; ++s) {
        if (o.sites[s].owner >= 0 && o.sites[s].owner != o.me) ++enemySites;
    }
    int needMain = 4;
    if (g_nteams < 3) {
        if (enemySites >= 3) needMain = 7;
        else if (enemySites == 2) needMain = 12;
    }
    const bool attackMode = ((totalOwn - totalGuards) >= needMain) && (enemyBaseIdx >= 0);
    const short* enemyBaseField = nullptr;
    int enemyBasePos = -1;
    if (enemyBaseIdx >= 0) {
        enemyBaseField = g_baseField[enemyBaseIdx].data();
        enemyBasePos = o.bases[enemyBaseIdx];
    }
    const short* ownBaseField = g_baseField[o.me].data();
    int waveSite = -1;
    {
        int ownedSites = 0;
        for (int s = 0; s < g_nsites; ++s) {
            if (o.sites[s].owner == o.me) ++ownedSites;
        }
        if (ownedSites > 0) {
            g_pushSite = -1;
            g_pushUntil = std::max(g_pushUntil, o.round + 35);
        } else {
            if (g_pushSite >= 0 && o.round >= g_pushUntil) {
                g_pushSite = -1;
                g_pushUntil = o.round + 35;
            }
            if (g_pushSite < 0 && o.round >= g_pushUntil) {
                int bestD = 1000000, bestS = -1;
                for (int s = 0; s < g_nsites; ++s) {
                    int d = distance(ownBase, o.sites[s].pos);
                    if (d < bestD) { bestD = d; bestS = s; }
                }
                g_pushSite = bestS;
                g_pushUntil = o.round + 65;
            }
            if (g_pushSite >= 0) waveSite = g_pushSite;
        }
    }

    for (const Unit* up : ownUnits) {
        const Unit& u = *up;
        if (c.orders.size() >= 505) break;
        int kind = u.kind;
        int er = effRangeOf(kind, o.mask);
        int minR = (kind == Trebuchet ? 5 : 0);
        int role = g_role[u.id];
        if (role >= g_nsites) role = -1;

        if (kind == Medic) {
            bool needHeal = false;
            for (const Unit& x : o.units) {
                if (x.team != o.me) continue;
                if (x.kind == Ballista || x.kind == Trebuchet) continue;
                if (x.hp >= veteranStat(x.kind, health[x.kind], o.mask)) continue;
                if (distance(x.pos, u.pos) <= 2) { needHeal = true; break; }
            }
            if (needHeal) continue;
        }

        bool canFire = (u.ready == 0) && !needSetup(kind, u);

        // Best target already within attacking reach (even if reloading/setting up).
        int bestUnit = -1;
        long long bestUnitScore = (1LL << 60);
        int bestBld = -1;
        long long bestBldScore = (1LL << 60);
        if (kind != Medic) {
            for (const Unit& e : o.units) {
                if (e.team == o.me) continue;
                int d = distance(u.pos, e.pos);
                if (d > er || d < minR) continue;
                long long sc = (long long)e.hp - (long long)unitPriority(e.kind) * 3;
                // Focus slightly on enemies already hurt and close.
                sc += d;
                if (sc < bestUnitScore) { bestUnitScore = sc; bestUnit = e.id; }
            }
            for (const Building& b : o.buildings) {
                if (b.team == o.me) continue;
                int d = distance(u.pos, b.pos);
                int reach = er + radius(b.kind);
                if (d > reach || d < minR) continue;
                long long sc = (long long)b.hp - (long long)buildingPriority(b.kind) * 4 + d;
                if ((kind == Ballista || kind == Trebuchet) && b.kind == Base) {
                    sc -= 100000;
                }
                if (sc < bestBldScore) { bestBldScore = sc; bestBld = b.id; }
            }
        }
        bool preferBuilding = isSiegeUnit(kind);
        int targetId = -1;
        int targetPos = -1;
        int targetRad = 0;
        bool targetIsBuilding = false;
        if (preferBuilding && bestBld >= 0) {
            targetId = bestBld; targetIsBuilding = true;
        } else if (bestUnit >= 0) {
            targetId = bestUnit;
        } else if (bestBld >= 0) {
            targetId = bestBld; targetIsBuilding = true;
        }
        if (targetId >= 0) {
            if (targetIsBuilding) {
                for (const Building& b : o.buildings) {
                    if (b.id == targetId) { targetPos = b.pos; targetRad = radius(b.kind); break; }
                }
            } else {
                for (const Unit& e : o.units) {
                    if (e.id == targetId) { targetPos = e.pos; targetRad = 0; break; }
                }
            }
        }

        if (targetId >= 0 && kind != Medic) {
            if (canFire) {
                c.attack(u.id, targetId);
                continue;
            } else {
                // Already in range; hold to finish setup or reload.
                continue;
            }
        }

        bool fastMover = fast(kind);
        bool mobileAttacker = (kind == Knight || kind == Rider);

        // Out-of-range chase target: visible enemies near this unit.
        int chaseUnitId = -1, chaseUnitPos = -1, chaseUnitRad = 0;
        int chaseBldId = -1, chaseBldPos = -1, chaseBldRad = 0;
        if (kind != Medic) {
            int seek = baseThreat ? 18 : (role >= 0 ? 7 : 9);
            if (kind == Trebuchet) seek = baseThreat ? 0 : 0;
            int bestD = 1000000;
            for (const Unit& e : o.units) {
                if (e.team == o.me) continue;
                int d = distance(u.pos, e.pos);
                if (d <= seek && d < bestD) {
                    bestD = d; chaseUnitId = e.id; chaseUnitPos = e.pos; chaseUnitRad = 0;
                }
            }
            int seekB = 0;
            if (baseThreat || (role == -1 && attackMode)) {
                if (isSiegeUnit(kind) && kind != Trebuchet) seekB = 12;
                else if (kind == Trebuchet) seekB = 9;
                else seekB = 8;
            }
            if (chaseUnitId < 0 && seekB > 0) {
                bestD = 1000000;
                for (const Building& b : o.buildings) {
                    if (b.team == o.me || b.kind == Base) continue;
                    int d = distance(u.pos, b.pos);
                    if (d <= seekB && d < bestD) {
                        bestD = d; chaseBldId = b.id; chaseBldPos = b.pos; chaseBldRad = radius(b.kind);
                    }
                }
            }
        }

        // Mobile units can move and attack in the same turn.
        if (mobileAttacker && canFire && c.orders.size() < 500) {
            int tId = -1, tPos = -1, tRad = 0;
            if (chaseUnitId >= 0) { tId = chaseUnitId; tPos = chaseUnitPos; tRad = chaseUnitRad; }
            else if (chaseBldId >= 0) { tId = chaseBldId; tPos = chaseBldPos; tRad = chaseBldRad; }
            if (tId >= 0) {
                int p1 = greedyStep(o, u.pos, tPos, occ);
                if (p1 >= 0) {
                    auto canHit = [&](int at) {
                        int d = distance(at, tPos);
                        return d <= er + tRad && d >= minR;
                    };
                    if (kind == Rider) {
                        if (canHit(p1)) {
                            c.step_attack(u.id, p1, tId);
                            occ[u.pos] = 0; occ[p1] = 1;
                            continue;
                        }
                    } else {
                        if (canHit(p1)) {
                            c.step_attack(u.id, p1, tId);
                            occ[u.pos] = 0; occ[p1] = 1;
                            continue;
                        }
                        std::array<unsigned char, N> occ2 = occ;
                        occ2[u.pos] = 0;
                        int p2 = greedySecond(o, p1, u.pos, tPos, occ2);
                        if (p2 >= 0 && canHit(p2)) {
                            c.step_attack(u.id, p1, tId, p2);
                            occ[u.pos] = 0; occ[p1] = 1; occ[p2] = 1;
                            continue;
                        }
                    }
                }
            }
        }

        // Strategic movement goal and field.
        int goalPos = ownBase;
        const short* field = ownBaseField;
        bool useField = false;
        bool useGreedy = false;
        int greedyGoal = u.pos;
        bool stay = false;

        if (chaseUnitId >= 0) {
            useGreedy = true;
            greedyGoal = chaseUnitPos;
        } else if (chaseBldId >= 0) {
            useGreedy = true;
            greedyGoal = chaseBldPos;
        } else if (role >= 0) {
            int s = role;
            if (baseThreat && distance(u.pos, ownBase) > 6) {
                useField = true;
                field = ownBaseField;
                goalPos = ownBase;
                if (distance(u.pos, ownBase) <= 6) stay = true;
            } else if (inSiteZone(u.pos, s, g_sitePos, g_siteSecond)) {
                stay = true;
            } else {
                useField = true;
                field = g_siteField[s].data();
                goalPos = g_sitePos[s];
                if (g_siteSecond[s] >= 0 && g_siteSecondReady[s]) {
                    const short* f2 = g_siteSecondField[s].data();
                    if (f2[u.pos] < field[u.pos]) {
                        field = f2;
                        goalPos = g_siteSecond[s];
                    }
                }
            }
        } else if (role == -3) {
            // Committed attack wave: seize missing shrines first, then push a base.
            if (baseThreat) {
                useField = true;
                field = ownBaseField;
                goalPos = ownBase;
                if (distance(u.pos, ownBase) <= 5) stay = true;
            } else if (attackMode) {
                useField = true;
                field = enemyBaseField;
                goalPos = enemyBasePos;
            } else {
                useField = true;
                field = ownBaseField;
                goalPos = ownBase;
                if (distance(u.pos, ownBase) <= 5) stay = true;
            }
        } else {
            // Main army: defend home when threatened, otherwise march on the nearest base.
            if (baseThreat) {
                useField = true;
                field = ownBaseField;
                goalPos = ownBase;
                if (distance(u.pos, ownBase) <= 5) stay = true;
            } else if (attackMode) {
                useField = true;
                if (waveSite >= 0) {
                    field = g_siteField[waveSite].data();
                    goalPos = g_sitePos[waveSite];
                    if (g_siteSecond[waveSite] >= 0 && g_siteSecondReady[waveSite]) {
                        const short* f2 = g_siteSecondField[waveSite].data();
                        if (f2[u.pos] < field[u.pos]) {
                            field = f2;
                            goalPos = g_siteSecond[waveSite];
                        }
                    }
                } else {
                    field = enemyBaseField;
                    goalPos = enemyBasePos;
                }
            } else {
                useField = true;
                field = ownBaseField;
                goalPos = ownBase;
                if (distance(u.pos, ownBase) <= 5) stay = true;
            }
        }
        if (stay) continue;

        if (useGreedy) {
            int p1 = greedyStep(o, u.pos, greedyGoal, occ);
            if (p1 < 0) continue;
            int p2 = -1;
            int finalPos = p1;
            if (fastMover) {
                std::array<unsigned char, N> occ2 = occ;
                occ2[u.pos] = 0;
                p2 = greedySecond(o, p1, u.pos, greedyGoal, occ2);
                if (p2 >= 0) finalPos = p2;
            }
            c.step(u.id, p1, p2);
            occ[u.pos] = 0; occ[p1] = 1; occ[finalPos] = 1;
        } else if (useField && field != nullptr && goalPos >= 0) {
            int p1 = stepTowardField(o, u.pos, field, goalPos, occ);
            if (p1 < 0) p1 = greedyStep(o, u.pos, goalPos, occ);
            if (p1 < 0) continue;
            int p2 = -1;
            int finalPos = p1;
            if (fastMover) {
                std::array<unsigned char, N> occ2 = occ;
                occ2[u.pos] = 0;
                if (field[p1] < INF) {
                    p2 = secondFieldStep(o, p1, u.pos, field, goalPos, occ2);
                }
                if (p2 < 0) p2 = greedySecond(o, p1, u.pos, goalPos, occ2);
                if (p2 >= 0) finalPos = p2;
            }
            c.step(u.id, p1, p2);
            occ[u.pos] = 0; occ[p1] = 1; occ[finalPos] = 1;
        }
    }

    std::string note = "r" + std::to_string(o.round) + " b" + std::to_string((int)o.buildings.size());
    c.think(note);
}
