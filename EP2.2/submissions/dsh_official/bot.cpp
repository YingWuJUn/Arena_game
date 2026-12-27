#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr int MAPN = 2500;

struct BotState {
    int enemyLast[11];
    int lastRound;
    int builtCollectors;
    int pendingIdx;
    int armyCredit;
    int enemyMaxTier;
    std::unordered_map<int, int> role; // >=100 means guard at site (role-100)
    std::array<int, MAPN> dummy;
    BotState() : lastRound(-1), builtCollectors(0), pendingIdx(-1), armyCredit(0), enemyMaxTier(1) {
        for (int i = 0; i < 11; ++i) enemyLast[i] = -1000;
    }
};

struct Ctx {
    const arena::Obs* o;
    int me;
    int basePos;
    int round;
    int enemyBasePos;
    int nEnemies;
    std::vector<int> enemyBasePositions;
    std::vector<const arena::Unit*> myUnits;
    std::vector<const arena::Unit*> enemyUnits;
    std::vector<const arena::Unit*> threatUnits;
    std::vector<const arena::Building*> enemyBuildings;
    std::vector<const arena::Building*> myBuildings;
    std::vector<const arena::Site*> sites;
    uint8_t pass[MAPN];
    int occ[MAPN];
    std::array<int, MAPN> fSite[3];
    std::array<int, MAPN> fThreat;
    std::array<int, MAPN> fBase;
    bool hasSiteField[3];
    bool hasThreatField;
    bool hasBaseField;
    int guardPos[3];
    int mainObjSite;
    int mainObjBase;
    int threatMode; // 0 none, 1 home, 2 relevant
    int mainObjKind; // 0 site, 1 base, 2 rally, 3 home threat
    int mainObjPos;
    bool engageAllowed;
    bool hasFocus;
    int focusEnemyId;
    int focusEnemyPos;
    std::array<int, MAPN> fFocus;
    int sitePresenceMe[3];
    int sitePresenceEnemy[3];
    int siteEnemyNear[3];
};

BotState S;
int g_bfsQ[MAPN];

inline int hdist(int a, int b) { return arena::distance(a, b); }
inline bool isLand(char t) { return t == '.' || t == '^'; }

inline bool inSiteZone(int p, const arena::Site& s) {
    if (!arena::valid(p)) return false;
    if (arena::distance(p, s.pos) <= 2) return true;
    if (s.second >= 0 && arena::distance(p, s.second) <= 2) return true;
    return false;
}

inline int unitAttackRange(int kind, int mask) {
    int r = arena::ranges[kind];
    if ((mask & (1 << arena::Powder)) &&
        (kind == arena::Archer || kind == arena::Rider || kind == arena::Gunner)) {
        r += 1;
    }
    return r;
}

inline int unitMaxHp(int kind, int mask) {
    int base = arena::health[kind];
    return arena::veteranStat(kind, base, mask);
}

void bfsSeeds(const uint8_t* pass, const std::vector<int>& seeds,
              std::array<int, MAPN>& d) {
    d.fill(-1);
    int qh = 0, qt = 0;
    for (int s : seeds) {
        if (arena::valid(s) && d[s] < 0) {
            d[s] = 0;
            g_bfsQ[qt++] = s;
        }
    }
    while (qh < qt) {
        int cur = g_bfsQ[qh++];
        int nd = d[cur] + 1;
        const auto& nb = arena::neighbors(cur);
        for (int nx : nb) {
            if (d[nx] < 0 && pass[nx]) {
                d[nx] = nd;
                g_bfsQ[qt++] = nx;
            }
        }
    }
}

void seedAround(const arena::Obs& o, const uint8_t* pass, int center, int rad,
                std::vector<int>& seeds) {
    seeds.clear();
    (void)o;
    if (!arena::valid(center)) return;
    if (rad <= 0) {
        if (pass[center]) seeds.push_back(center);
        return;
    }
    std::vector<int> seen;
    std::vector<int> frontier;
    seen.push_back(center);
    frontier.push_back(center);
    for (int level = 0; level < rad; ++level) {
        std::vector<int> next;
        for (int cur : frontier) {
            const auto& nb = arena::neighbors(cur);
            for (int nx : nb) {
                if (arena::distance(nx, center) > rad) continue;
                bool found = false;
                for (int v : seen) {
                    if (v == nx) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    seen.push_back(nx);
                    next.push_back(nx);
                }
            }
        }
        frontier.swap(next);
    }
    for (int p : seen)
        if (pass[p]) seeds.push_back(p);
}

void computeSiteField(const arena::Obs& o, const uint8_t* pass,
                      const arena::Site& s, std::array<int, MAPN>& d) {
    (void)o;
    std::vector<int> seeds;
    auto collect = [&](int center) {
        if (!arena::valid(center)) return;
        if (inSiteZone(center, s) && pass[center]) seeds.push_back(center);
        const auto& nb = arena::neighbors(center);
        for (int nx : nb) {
            if (inSiteZone(nx, s) && pass[nx]) seeds.push_back(nx);
            const auto& nb2 = arena::neighbors(nx);
            for (int nx2 : nb2) {
                if (arena::distance(nx2, center) <= 2 && inSiteZone(nx2, s) && pass[nx2])
                    seeds.push_back(nx2);
            }
        }
    };
    collect(s.pos);
    if (s.second >= 0) collect(s.second);
    if (seeds.empty()) {
        seedAround(o, pass, s.pos, 2, seeds);
    }
    bfsSeeds(pass, seeds, d);
}

int chooseGuardPos(const arena::Obs& o, const uint8_t* pass, const arena::Site& s) {
    int best = -1;
    int bestScore = 1000000;
    auto consider = [&](int p) {
        if (!arena::valid(p) || !pass[p]) return;
        int d = arena::distance(p, s.pos);
        if (s.second >= 0) d = std::min(d, arena::distance(p, s.second));
        if (d > 2) return;
        int score = d * 10;
        if (o.tiles[p] == '^') score -= 4;
        if (o.tiles[p] == 'T') score += 2;
        if (o.tiles[p] == '~') score += 2;
        if (score < bestScore) {
            bestScore = score;
            best = p;
        }
    };
    auto collect = [&](int center) {
        if (!arena::valid(center)) return;
        consider(center);
        const auto& nb = arena::neighbors(center);
        for (int nx : nb) {
            consider(nx);
            const auto& nb2 = arena::neighbors(nx);
            for (int nx2 : nb2)
                if (arena::distance(nx2, center) <= 2) consider(nx2);
        }
    };
    collect(s.pos);
    if (s.second >= 0) collect(s.second);
    if (best < 0) best = s.pos;
    return best;
}

} // namespace
namespace {

int countKindOwn(const arena::Obs& o, int me, int kind, bool includeBuilding) {
    int n = 0;
    if (includeBuilding) {
        for (const auto& b : o.buildings)
            if (b.team == me && b.kind == kind) ++n;
    } else {
        for (const auto& u : o.units)
            if (u.team == me && u.kind == kind) ++n;
    }
    return n;
}

int nearestExtendingDist(const arena::Obs& o, int me, int p) {
    int best = 1000;
    for (const auto& b : o.buildings) {
        if (b.team != me || b.left != 0) continue;
        if (!arena::extends(b.kind)) continue;
        int rr = arena::radius(b.kind);
        int gap = arena::distance(p, b.pos) - rr;
        if (gap < best) best = gap;
    }
    return best;
}

bool findCollectorPlacement(const arena::Obs& o, int me, int basePos,
                            int& outPos, int& outOre) {
    int bestScore = 1000000000;
    outPos = -1;
    outOre = -1;
    for (const auto& m : o.ores) {
        if (m.left == 0) continue;
        if (m.owner >= 0) continue;
        char oc = o.tiles[m.pos];
        int oreVal = 0;
        if (oc == '*') oreVal = 55;
        else if (oc == '$') oreVal = 20;
        if (m.left > 0) oreVal += std::min(m.left, 1200) / 60;
        for (int nx : arena::neighbors(m.pos)) {
            if (!o.can_build(arena::Collector, nx, m.pos)) continue;
            int score = arena::distance(m.pos, basePos) * 14 - oreVal * 4
                        + arena::distance(nx, basePos);
            if (score < bestScore) {
                bestScore = score;
                outPos = nx;
                outOre = m.pos;
            }
        }
    }
    return outPos >= 0;
}

int scoreStructure(const arena::Obs& o, int me, int kind, int p, int basePos,
                   int enemyBasePos) {
    int dB = arena::distance(p, basePos);
    int dE = arena::distance(p, enemyBasePos);
    int score = 0;
    if (kind == arena::Barracks || kind == arena::Castle || kind == arena::Academy) {
        score = std::abs(dB - 4) * 30 + dE;
    } else if (kind == arena::Workshop) {
        int bestB = 1000;
        int close = 0;
        for (const auto& b : o.buildings) {
            if (b.team != me || b.left != 0) continue;
            if (b.kind != arena::Barracks && b.kind != arena::Castle) continue;
            int d = arena::distance(p, b.pos);
            if (d < bestB) bestB = d;
            if (d <= 5) ++close;
        }
        score = std::max(0, bestB - 5) * 40 + std::abs(dB - 5) * 10 - close * 25;
    } else if (kind == arena::Tower || kind == arena::Cannon) {
        int want = 4;
        score = std::abs(dB - want) * 25 + dE;
        for (const auto& b : o.buildings) {
            if (b.team != me) continue;
            if (b.kind != arena::Tower && b.kind != arena::Cannon && b.kind != arena::Castle) continue;
            int d = arena::distance(p, b.pos);
            if (d < 5) score += (5 - d) * 30;
        }
    } else if (kind == arena::Beacon) {
        score = std::abs(dB - 6) * 20 + dE;
    } else {
        score = dB * 10;
    }
    return score;
}

bool findStructurePlacement(const arena::Obs& o, int me, int kind, int basePos,
                            int enemyBasePos, int& outPos) {
    int bestScore = 1000000000;
    outPos = -1;
    std::array<int8_t, MAPN> dist;
    dist.fill(-1);
    int q[MAPN];
    int qh = 0, qt = 0;
    for (const auto& b : o.buildings) {
        if (b.team != me || b.left != 0 || !arena::extends(b.kind)) continue;
        if (!arena::valid(b.pos)) continue;
        if (dist[b.pos] < 0) {
            dist[b.pos] = 0;
            q[qt++] = b.pos;
        }
    }
    while (qh < qt) {
        int cur = q[qh++];
        if (dist[cur] >= 7) continue;
        const auto& nb = arena::neighbors(cur);
        for (int nx : nb) {
            if (dist[nx] >= 0) continue;
            dist[nx] = (int8_t)(dist[cur] + 1);
            q[qt++] = nx;
        }
    }
    for (int i = 0; i < qt; ++i) {
        int p = q[i];
        if (!o.can_build(kind, p, -1)) continue;
        int score = scoreStructure(o, me, kind, p, basePos, enemyBasePos);
        score += ((p * 37 + kind * 11) % 13);
        if (score < bestScore) {
            bestScore = score;
            outPos = p;
        }
    }
    return outPos >= 0;
}

bool tryBuildKind(const arena::Obs& o, arena::Commands& c, int me, int kind,
                  int& avail, int basePos, int enemyBasePos) {
    if (!o.unlocked(kind)) return false;
    if (avail < arena::prices[kind]) return false;
    if (kind == arena::Collector) {
        int pos = -1, ore = -1;
        if (!findCollectorPlacement(o, me, basePos, pos, ore)) return false;
        c.build(kind, pos, ore);
        avail -= arena::prices[kind];
        return true;
    }
    int pos = -1;
    if (!findStructurePlacement(o, me, kind, basePos, enemyBasePos, pos)) return false;
    c.build(kind, pos, -1);
    avail -= arena::prices[kind];
    return true;
}

struct ArmyInfo {
    int ownCounts[11];
    int total;
    int enemyCounts[11];
    int enemyTotal;
    int pop;
    int cap;
    int age;
    int mask;
};

void gatherArmyInfo(const arena::Obs& o, int me, ArmyInfo& a) {
    for (int i = 0; i < 11; ++i) {
        a.ownCounts[i] = 0;
        a.enemyCounts[i] = 0;
    }
    a.total = 0;
    a.enemyTotal = 0;
    for (const auto& u : o.units) {
        if (u.team == me) {
            if (u.kind >= 0 && u.kind < 11) ++a.ownCounts[u.kind];
            ++a.total;
        } else {
            if (u.kind >= 0 && u.kind < 11) ++a.enemyCounts[u.kind];
            ++a.enemyTotal;
        }
    }
    if (a.enemyTotal == 0) {
        for (const auto& m : o.last_seen) {
            if (m.team == me) continue;
            if (o.round - m.round > 70) continue;
            if (m.kind >= 0 && m.kind < 11) ++a.enemyCounts[m.kind];
            ++a.enemyTotal;
        }
    }
    a.pop = o.pop;
    a.cap = o.cap;
    a.age = o.age;
    a.mask = o.mask;
}

int chooseTrainKind(const arena::Obs& o, int me, ArmyInfo& a, int budget) {
    float want[11];
    for (int i = 0; i < 11; ++i) want[i] = 0.0f;
    want[arena::Spear] = 0.16f;
    want[arena::Shield] = 0.27f;
    want[arena::Archer] = 0.24f;
    want[arena::Medic] = 0.07f;
    want[arena::Sapper] = 0.05f;
    if (o.age >= 2) {
        want[arena::Knight] = 0.28f;
        want[arena::Rider] = 0.06f;
        want[arena::Sapper] = 0.08f;
    }
    if (o.mask & (1 << arena::Powder)) {
        want[arena::Gunner] = 0.32f;
        want[arena::Archer] *= 0.45f;
    }
    if (o.age >= 2 && a.total < 6) want[arena::Scout] = 0.06f;

    float efrac[11];
    float esum = 0.0f;
    for (int i = 0; i < 11; ++i) esum += (float)a.enemyCounts[i];
    for (int i = 0; i < 11; ++i) efrac[i] = esum > 0 ? a.enemyCounts[i] / esum : 0.0f;

    if (efrac[arena::Shield] > 0.22f) {
        want[arena::Knight] *= 1.7f;
        want[arena::Gunner] *= 1.5f;
    }
    if (efrac[arena::Archer] + efrac[arena::Rider] > 0.22f) {
        want[arena::Shield] *= 1.5f;
        want[arena::Knight] *= 1.4f;
    }
    if (efrac[arena::Spear] + efrac[arena::Scout] > 0.22f) {
        want[arena::Archer] *= 1.5f;
        want[arena::Gunner] *= 1.5f;
        want[arena::Shield] *= 1.15f;
    }
    if (efrac[arena::Knight] > 0.15f) {
        want[arena::Spear] *= 3.0f;
        want[arena::Shield] *= 0.75f;
    }
    if (efrac[arena::Gunner] > 0.15f) {
        want[arena::Knight] *= 1.6f;
        want[arena::Shield] *= 1.3f;
    }
    if (efrac[arena::Sapper] > 0.12f || efrac[arena::Medic] > 0.12f) {
        want[arena::Archer] *= 1.4f;
        want[arena::Rider] *= 1.5f;
        want[arena::Gunner] *= 1.4f;
    }
    if (efrac[arena::Ballista] + efrac[arena::Trebuchet] > 0.08f) {
        want[arena::Knight] *= 1.5f;
    }
    if (a.total < 5) {
        want[arena::Medic] = 0.0f;
        want[arena::Sapper] = 0.0f;
        want[arena::Rider] = 0.0f;
    }
    if (a.total >= 5 && a.ownCounts[arena::Medic] == 0) want[arena::Medic] = 0.40f;
    if (a.ownCounts[arena::Medic] >= 2) want[arena::Medic] = 0.0f;
    if (a.ownCounts[arena::Scout] >= 1) want[arena::Scout] = 0.0f;
    if (a.ownCounts[arena::Sapper] >= 3) want[arena::Sapper] = 0.0f;
    if (a.ownCounts[arena::Rider] >= 3) want[arena::Rider] = 0.0f;
    if (a.ownCounts[arena::Ballista] >= 2) want[arena::Ballista] = 0.0f;
    int enemyFort = 0;
    for (const auto& b : o.buildings)
        if (b.team != me) ++enemyFort;
    if (enemyFort >= 2) want[arena::Sapper] = std::max(want[arena::Sapper], 0.11f);
    if (o.age >= 3 && a.total >= 10 && (enemyFort >= 1 || a.total >= 14)) {
        want[arena::Trebuchet] = 0.10f;
    }
    if (a.ownCounts[arena::Trebuchet] >= 2) want[arena::Trebuchet] = 0.0f;

    int bestKind = -1;
    float bestScore = 1e9f;
    for (int k = arena::Spear; k <= arena::Trebuchet; ++k) {
        if (k < 0 || k > arena::Trebuchet) continue;
        if (want[k] <= 0.0f) continue;
        if (!o.unlocked(k)) continue;
        if (budget >= 0 && arena::prices[k] > budget) continue;
        float ratio = ((float)a.ownCounts[k] + 0.35f) / want[k];
        int jitter = ((o.round * 31 + k * 17) % 100);
        ratio += jitter * 0.0005f;
        if (ratio < bestScore) {
            bestScore = ratio;
            bestKind = k;
        }
    }
    return bestKind;
}

} // namespace
namespace {

void assignRoles(Ctx& ctx, int basePos) {
    const arena::Obs& o = *ctx.o;
    int me = ctx.me;
    // Clean dead roles.
    for (auto it = S.role.begin(); it != S.role.end();) {
        bool alive = false;
        for (const auto* u : ctx.myUnits) {
            if (u->id == it->first) {
                alive = true;
                break;
            }
        }
        if (!alive) it = S.role.erase(it);
        else ++it;
    }
    int ns = (int)o.sites.size();
    if (ns > 3) ns = 3;
    int total = (int)ctx.myUnits.size();
    // No dedicated home guard; free army rallies home when not attacking.
    for (auto it = S.role.begin(); it != S.role.end();) {
        if (it->second == 1) it = S.role.erase(it);
        else ++it;
    }
    int homeCount = 0;

    int guardCount = 0;
    for (const auto* u : ctx.myUnits) {
        auto it = S.role.find(u->id);
        if (it != S.role.end() && it->second >= 100) ++guardCount;
    }
    int maxGuards = std::min(ns, std::max(0, total - 1));
    if (total >= 8) maxGuards = ns;
    if (total < 2) maxGuards = 0;

    int order[3] = {0, 1, 2};
    int prio[3] = {0, 0, 0};
    for (int i = 0; i < ns; ++i) {
        const auto& s = o.sites[i];
        int p = 0;
        if (s.owner < 0) p += 110;
        else if (s.owner == me) p += 40;
        else p -= 1000;
        if (ctx.sitePresenceEnemy[i] > 0) p += 50;
        if (s.owner == me && s.claim != me && s.claim >= 0) p += 35;
        p -= arena::distance(basePos, s.pos) / 8;
        prio[i] = p;
    }
    for (int i = 0; i < ns; ++i)
        for (int j = i + 1; j < ns; ++j)
            if (prio[order[j]] > prio[order[i]]) std::swap(order[i], order[j]);

    for (int oi = 0; oi < ns; ++oi) {
        int si = order[oi];
        if (guardCount >= maxGuards) break;
        int guardsHere = 0;
        for (const auto* u : ctx.myUnits) {
            auto it = S.role.find(u->id);
            if (it != S.role.end() && it->second == 100 + si) ++guardsHere;
        }
        int maxPerSite = (o.sites[si].owner == me && total >= 8) ? 2 : 1;
        if (guardsHere >= maxPerSite) continue;
        if (o.sites[si].owner >= 0 && o.sites[si].owner != me) continue;
        if (o.sites[si].owner < 0 && ctx.nEnemies < 2) continue;
        // Limit total guards at one site to maxGuards.
        int guardsAtThisSite = 0;
        for (const auto* u : ctx.myUnits) {
            auto it = S.role.find(u->id);
            if (it != S.role.end() && it->second == 100 + si) ++guardsAtThisSite;
        }
        if (guardsAtThisSite >= maxPerSite) continue;
        const arena::Unit* best = nullptr;
        int bestScore = 1000000000;
        for (const auto* u : ctx.myUnits) {
            auto it = S.role.find(u->id);
            if (it != S.role.end() && (it->second == 1 || it->second >= 100)) continue;
            if (u->kind == arena::Medic) continue;
            if (u->kind == arena::Ballista || u->kind == arena::Trebuchet) continue;
            int d = arena::distance(u->pos, o.sites[si].pos);
            int score = d * 10;
            if (u->kind == arena::Scout) score -= 60;
            if (u->kind == arena::Spear) score -= 10;
            if (u->kind == arena::Archer) score -= 5;
            if (score < bestScore) {
                bestScore = score;
                best = u;
            }
        }
        if (best) {
            S.role[best->id] = 100 + si;
            ++guardCount;
        }
    }
}

int pickStepTowardsField(const Ctx& ctx, int cur, const std::array<int, MAPN>& field,
                         int& outBestField) {
    int best = -1;
    int bestVal = 1000000000;
    const auto& nb = arena::neighbors(cur);
    for (int nx : nb) {
        if (!ctx.pass[nx]) continue;
        int v = field[nx];
        if (v < 0) continue;
        // prefer moving down the field
        int score = v * 10;
        if (v >= field[cur]) score += 100;
        if (ctx.occ[nx] != 0) score += 400;
        score += ((nx * 7 + cur * 3) % 5);
        if (score < bestVal) {
            bestVal = score;
            best = nx;
        }
    }
    outBestField = bestVal;
    if (best < 0) {
        // Fall back: any passable neighbor with lowest field value.
        for (int nx : nb) {
            if (!ctx.pass[nx]) continue;
            int v = field[nx];
            if (v < 0) v = 100000;
            int score = v * 10 + (ctx.occ[nx] != 0 ? 400 : 0);
            if (score < bestVal) {
                bestVal = score;
                best = nx;
            }
        }
    }
    return best;
}

int greedyStepToward(const Ctx& ctx, int cur, int target) {
    int best = -1;
    int bestScore = 1000000000;
    const auto& nb = arena::neighbors(cur);
    int curD = arena::distance(cur, target);
    for (int nx : nb) {
        if (!ctx.pass[nx]) continue;
        int d = arena::distance(nx, target);
        int score = d * 10;
        if (ctx.occ[nx] != 0) score += 500;
        if (d >= curD) score += 30;
        score += ((nx * 5 + cur * 11) % 7);
        if (score < bestScore) {
            bestScore = score;
            best = nx;
        }
    }
    return best;
}

} // namespace
void act(const arena::Obs& o, arena::Commands& c) {
    int me = o.me;
    static Ctx ctx;
    ctx.myUnits.clear();
    ctx.enemyUnits.clear();
    ctx.threatUnits.clear();
    ctx.enemyBuildings.clear();
    ctx.myBuildings.clear();
    ctx.enemyBasePositions.clear();
    ctx.o = &o;
    ctx.me = me;
    ctx.round = o.round;
    ctx.myUnits.reserve(128);
    ctx.enemyUnits.reserve(128);
    ctx.threatUnits.reserve(128);
    ctx.enemyBuildings.reserve(64);
    ctx.myBuildings.reserve(64);
    ctx.enemyBasePositions.reserve(8);
    ctx.basePos = (me >= 0 && me < (int)o.bases.size()) ? o.bases[me] : 0;
    ctx.enemyBasePos = ctx.basePos;
    ctx.nEnemies = 0;
    int bestEB = 1000000000;
    for (int i = 0; i < (int)o.bases.size(); ++i) {
        if (i == me) continue;
        bool al = (i < (int)o.alive.size()) ? (o.alive[i] != 0) : true;
        if (!al) continue;
        ctx.enemyBasePositions.push_back(o.bases[i]);
        ++ctx.nEnemies;
        int d = arena::distance(ctx.basePos, o.bases[i]);
        if (d < bestEB) {
            bestEB = d;
            ctx.enemyBasePos = o.bases[i];
        }
    }
    if (ctx.enemyBasePositions.empty()) ctx.enemyBasePos = ctx.basePos;

    for (const auto& u : o.units) {
        if (u.team == me) ctx.myUnits.push_back(&u);
        else ctx.enemyUnits.push_back(&u);
    }
    for (const auto& b : o.buildings) {
        if (b.team == me) ctx.myBuildings.push_back(&b);
        else ctx.enemyBuildings.push_back(&b);
    }
    {
        int tier = 1;
        for (const auto* e : ctx.enemyUnits) {
            if (e->kind == arena::Knight || e->kind == arena::Ballista ||
                e->kind == arena::Rider)
                tier = std::max(tier, 2);
            if (e->kind == arena::Gunner || e->kind == arena::Trebuchet)
                tier = std::max(tier, 3);
        }
        for (const auto* b : ctx.enemyBuildings) {
            if (b->kind == arena::Castle || b->kind == arena::Wall)
                tier = std::max(tier, 2);
            if (b->kind == arena::Academy || b->kind == arena::Cannon)
                tier = std::max(tier, 3);
        }
        for (const auto& m : o.last_seen) {
            if (m.team == me) continue;
            if (o.round - m.round > 120) continue;
            if (m.kind == arena::Knight || m.kind == arena::Ballista ||
                m.kind == arena::Rider)
                tier = std::max(tier, 2);
            if (m.kind == arena::Gunner || m.kind == arena::Trebuchet)
                tier = std::max(tier, 3);
        }
        if (tier > S.enemyMaxTier) S.enemyMaxTier = tier;
    }
    for (const auto& u : ctx.enemyUnits) {
        if (u->kind >= 0 && u->kind < 11) S.enemyLast[u->kind] = o.round;
    }
    for (const auto& m : o.last_seen) {
        if (m.team == me) continue;
        if (o.round - m.round <= 150 && m.kind >= 0 && m.kind < 11)
            S.enemyLast[m.kind] = std::max(S.enemyLast[m.kind], m.round);
    }

    for (int p = 0; p < MAPN; ++p) {
        ctx.pass[p] = (arena::valid(p) && arena::walkableTerrain(o.tiles[p])) ? 1 : 0;
        ctx.occ[p] = 0;
    }
    for (int i = 0; i < (int)o.bases.size(); ++i) {
        bool al = (i < (int)o.alive.size()) ? (o.alive[i] != 0) : true;
        if (!al) continue;
        int p = o.bases[i];
        if (arena::valid(p)) {
            ctx.pass[p] = 0;
            for (int nx : arena::neighbors(p)) ctx.pass[nx] = 0;
        }
    }
    for (const auto& b : o.buildings) {
        if (!arena::valid(b.pos)) continue;
        ctx.pass[b.pos] = 0;
        if (arena::radius(b.kind) != 0) {
            for (int nx : arena::neighbors(b.pos)) ctx.pass[nx] = 0;
        }
    }
    for (int i = 0; i < (int)ctx.myUnits.size(); ++i) {
        ctx.occ[ctx.myUnits[i]->pos] = i + 1;
    }

    int ns = std::min(3, (int)o.sites.size());
    for (int i = 0; i < ns; ++i) {
        ctx.hasSiteField[i] = false;
        ctx.sitePresenceMe[i] = 0;
        ctx.sitePresenceEnemy[i] = 0;
        ctx.siteEnemyNear[i] = 0;
        ctx.guardPos[i] = chooseGuardPos(o, ctx.pass, o.sites[i]);
        for (const auto* u : ctx.myUnits)
            if (inSiteZone(u->pos, o.sites[i])) ++ctx.sitePresenceMe[i];
        for (const auto* u : ctx.enemyUnits) {
            if (inSiteZone(u->pos, o.sites[i])) ++ctx.sitePresenceEnemy[i];
            int d = arena::distance(u->pos, o.sites[i].pos);
            if (o.sites[i].second >= 0)
                d = std::min(d, arena::distance(u->pos, o.sites[i].second));
            if (d <= 5) ++ctx.siteEnemyNear[i];
        }
    }

    bool homeThreat = false;
    for (const auto* e : ctx.enemyUnits) {
        if (arena::distance(e->pos, ctx.basePos) <= 7) {
            homeThreat = true;
            break;
        }
        for (const auto* b : ctx.myBuildings) {
            if (arena::distance(e->pos, b->pos) <= 4) {
                homeThreat = true;
                break;
            }
        }
        if (homeThreat) break;
    }
    ctx.threatMode = homeThreat ? 1 : 0;

    assignRoles(ctx, ctx.basePos);
    int totalUnits = (int)ctx.myUnits.size();
    int freeArmy = 0;
    for (const auto* u : ctx.myUnits) {
        auto it = S.role.find(u->id);
        if (it == S.role.end() || it->second == 0) ++freeArmy;
    }

    int ownerCount[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    for (int i = 0; i < ns; ++i) {
        int ow = o.sites[i].owner;
        if (ow >= 0 && ow < 8) ++ownerCount[ow];
    }
    int mySites = (me >= 0 && me < 8) ? ownerCount[me] : 0;
    int maxOtherSites = 0;
    for (int ow = 0; ow < 8; ++ow)
        if (ow != me) maxOtherSites = std::max(maxOtherSites, ownerCount[ow]);
    bool behindSites = mySites < maxOtherSites;

    bool underTech = o.age < S.enemyMaxTier;
    int nearestNeutral = -1, nearestContested = -1;
    int bestN = 1000000000, bestE = 1000000000;
    if (!homeThreat) {
        for (int i = 0; i < ns; ++i) {
            int d = arena::distance(ctx.basePos, o.sites[i].pos);
            const auto& s = o.sites[i];
            if (s.owner < 0) {
                bool canTake = true;
                if (ctx.siteEnemyNear[i] > 0 && underTech &&
                    freeArmy < ctx.siteEnemyNear[i] * 2 + 2)
                    canTake = false;
                if (canTake && d < bestN) {
                    bestN = d;
                    nearestNeutral = i;
                }
            } else if (s.owner != me) {
                if (d < bestE) {
                    bestE = d;
                    nearestContested = i;
                }
            }
        }
    }
    int threatenedOwn = -1;
    int worstThreat = -1000000;
    if (!homeThreat) {
        for (int i = 0; i < ns; ++i) {
            const auto& s = o.sites[i];
            if (s.owner != me) continue;
            bool threat = ctx.siteEnemyNear[i] > 0 || ctx.sitePresenceEnemy[i] > 0 ||
                          (s.claim != me && s.claim >= 0 && s.progress > 0);
            if (!threat) continue;
            int nearE = ctx.siteEnemyNear[i];
            if (nearE > 0) {
                int need = underTech ? nearE * 2 + 2 : nearE - 2;
                if (freeArmy < need) continue;
            }
            int score = nearE * 10 - arena::distance(ctx.basePos, s.pos) / 10;
            if (s.claim != me && s.claim >= 0 && s.progress > 0) score += 15;
            if (score > worstThreat) {
                worstThreat = score;
                threatenedOwn = i;
            }
        }
    }
    int objSite = -1;
    if (threatenedOwn >= 0) {
        objSite = threatenedOwn;
    } else if (nearestNeutral >= 0) {
        objSite = nearestNeutral;
    } else if (behindSites && nearestContested >= 0) {
        bool vetDone = (o.mask & (1 << arena::Veterans)) != 0;
        int contestNeed = (o.age == 1 ? 8 : (o.age == 2 ? 12 : 16));
        int nearE = ctx.siteEnemyNear[nearestContested];
        bool canGo = (!underTech && o.age >= 3) || freeArmy >= 28;
        bool strong = canGo && freeArmy >= contestNeed &&
                      (nearE == 0 || freeArmy + 1 >= nearE);
        bool overwhelming = freeArmy >= 28 &&
                            (nearE == 0 || freeArmy >= nearE + 2);
        bool late = (o.round >= 420 && freeArmy >= 12 && freeArmy >= nearE);
        if (strong || overwhelming || late) objSite = nearestContested;
    }
    int baseNear = 0;
    for (const auto* e : ctx.enemyUnits) {
        if (arena::distance(e->pos, ctx.enemyBasePos) <= 8) ++baseNear;
    }
    bool techsDone = (o.mask & 6) == 6;
    bool edgeOk = (baseNear == 0) || (freeArmy >= baseNear + 3);
    bool canAttack = false;
    if (edgeOk && (o.age >= 3 && techsDone && freeArmy >= 12)) canAttack = true;
    if (edgeOk && freeArmy >= 24) canAttack = true;
    if (edgeOk && o.round >= 450 && freeArmy >= 14) canAttack = true;
    if (edgeOk && o.round >= 400 && freeArmy >= 18) canAttack = true;
    if (ctx.enemyBasePositions.empty()) canAttack = true;
    if (underTech && freeArmy < 40) canAttack = false;
    if (o.round >= 500 && freeArmy >= 30) canAttack = true;
    if (homeThreat) {
        ctx.mainObjKind = 3;
        ctx.mainObjPos = ctx.basePos;
    } else if (objSite >= 0 && (threatenedOwn >= 0 || nearestNeutral >= 0)) {
        ctx.mainObjKind = 0;
        ctx.mainObjSite = objSite;
        ctx.mainObjPos = o.sites[objSite].pos;
    } else if (canAttack) {
        ctx.mainObjKind = 1;
        ctx.mainObjPos = ctx.enemyBasePos;
    } else if (objSite >= 0) {
        ctx.mainObjKind = 0;
        ctx.mainObjSite = objSite;
        ctx.mainObjPos = o.sites[objSite].pos;
    } else {
        ctx.mainObjKind = 2;
        ctx.mainObjPos = ctx.basePos;
    }

    ctx.hasThreatField = false;
    ctx.threatUnits.clear();
    for (const auto* e : ctx.enemyUnits) {
        bool rel = false;
        if (arena::distance(e->pos, ctx.basePos) <= 8) rel = true;
        if (arena::distance(e->pos, ctx.mainObjPos) <= 10) rel = true;
        if (!rel) {
            for (const auto* au : ctx.myUnits) {
                if (arena::distance(e->pos, au->pos) <= 5) {
                    rel = true;
                    break;
                }
            }
        }
        if (!rel && homeThreat) {
            for (const auto* b : ctx.myBuildings) {
                if (arena::distance(e->pos, b->pos) <= 8) {
                    rel = true;
                    break;
                }
            }
        }
        if (rel) ctx.threatUnits.push_back(e);
    }
    if (!ctx.threatUnits.empty()) {
        std::vector<int> seeds;
        for (const auto* e : ctx.threatUnits) seeds.push_back(e->pos);
        bfsSeeds(ctx.pass, seeds, ctx.fThreat);
        ctx.hasThreatField = true;
    }
    ctx.engageAllowed = false;
    if (!ctx.threatUnits.empty()) {
        if (ctx.threatMode == 1 || ctx.mainObjKind == 0 || ctx.mainObjKind == 1 ||
            ctx.mainObjKind == 3)
            ctx.engageAllowed = true;
    }
    ctx.hasFocus = false;
    ctx.focusEnemyId = -1;
    ctx.focusEnemyPos = -1;
    if (false && !ctx.threatUnits.empty() && ctx.engageAllowed) {
        const arena::Unit* best = nullptr;
        int bestScore = 1000000000;
        for (const auto* e : ctx.threatUnits) {
            int w = 10;
            switch (e->kind) {
                case arena::Medic: w = 7; break;
                case arena::Archer: w = 8; break;
                case arena::Gunner: w = 8; break;
                case arena::Ballista: w = 5; break;
                case arena::Trebuchet: w = 5; break;
                case arena::Shield: w = 12; break;
                case arena::Knight: w = 14; break;
                case arena::Scout: w = 10; break;
                case arena::Sapper: w = 11; break;
                default: w = 10; break;
            }
            int score = e->hp * w + arena::distance(e->pos, ctx.mainObjPos) * 2 +
                        arena::distance(e->pos, ctx.basePos);
            if (score < bestScore) {
                bestScore = score;
                best = e;
            }
        }
        if (best) {
            ctx.hasFocus = true;
            ctx.focusEnemyId = best->id;
            ctx.focusEnemyPos = best->pos;
            std::vector<int> seeds;
            seeds.push_back(best->pos);
            bfsSeeds(ctx.pass, seeds, ctx.fFocus);
        }
    }

    for (int i = 0; i < ns; ++i) {
        bool need = (ctx.mainObjKind == 0 && ctx.mainObjSite == i);
        for (const auto& r : S.role) {
            if (r.second == 100 + i) need = true;
        }
        if (need) {
            computeSiteField(o, ctx.pass, o.sites[i], ctx.fSite[i]);
            ctx.hasSiteField[i] = true;
        }
    }

    ctx.hasBaseField = false;
    if (ctx.mainObjKind == 1) {
        std::vector<int> seeds;
        seedAround(o, ctx.pass, ctx.enemyBasePos, 2, seeds);
        bfsSeeds(ctx.pass, seeds, ctx.fBase);
        ctx.hasBaseField = true;
    } else if (ctx.mainObjKind == 2 || ctx.mainObjKind == 3) {
        std::vector<int> seeds;
        seedAround(o, ctx.pass, ctx.basePos, 4, seeds);
        bfsSeeds(ctx.pass, seeds, ctx.fBase);
        ctx.hasBaseField = true;
    } else {
        std::vector<int> seeds;
        seedAround(o, ctx.pass, ctx.basePos, 4, seeds);
        bfsSeeds(ctx.pass, seeds, ctx.fBase);
        ctx.hasBaseField = true;
    }

    // ---------------- Economy ----------------
    ArmyInfo ai;
    gatherArmyInfo(o, me, ai);

    int nBarracksAll = 0, nBarracksDone = 0;
    int nCastleAll = 0, nCastleDone = 0;
    int nCollAll = 0, nCollDone = 0;
    int nTowerAll = 0, nCannonAll = 0, nWorkshopAll = 0;
    int nAcademyAll = 0, nAcademyDone = 0;
    for (const auto* b : ctx.myBuildings) {
        switch (b->kind) {
            case arena::Barracks: ++nBarracksAll; if (b->left == 0) ++nBarracksDone; break;
            case arena::Castle: ++nCastleAll; if (b->left == 0) ++nCastleDone; break;
            case arena::Collector: ++nCollAll; if (b->left == 0) ++nCollDone; break;
            case arena::Tower: ++nTowerAll; break;
            case arena::Cannon: ++nCannonAll; break;
            case arena::Workshop: ++nWorkshopAll; break;
            case arena::Academy: ++nAcademyAll; if (b->left == 0) ++nAcademyDone; break;
            default: break;
        }
    }

    int avail = o.money;
    bool sentUpgrade = false;
    bool sentResearch = false;
    int sentTech = -1;

    auto pickResearch = [&]() -> int {
        if (o.research >= 0) return -1;
        if (!(o.mask & (1 << arena::Veterans))) return arena::Veterans;
        if (!(o.mask & (1 << arena::Powder))) return arena::Powder;
        if (!(o.mask & (1 << arena::Mining)) && nCollDone >= 3 && totalUnits >= 24)
            return arena::Mining;
        return -1;
    };
    auto nextGoalTech = [&]() -> int {
        int order[2] = {arena::Veterans, arena::Powder};
        for (int i = 0; i < 2; ++i) {
            int t = order[i];
            if (o.mask & (1 << t)) continue;
            if (o.research == t) continue;
            if (sentResearch && sentTech == t) continue;
            return t;
        }
        return -1;
    };

    if (o.upgrade == 0) {
        if (o.age == 1 && avail >= 280) {
            c.upgrade();
            avail -= 280;
            sentUpgrade = true;
        } else if (o.age == 2 && nCastleDone >= 1 && avail >= 520) {
            c.upgrade();
            avail -= 520;
            sentUpgrade = true;
        }
    }
    if (o.research < 0 && o.age >= 3 && nAcademyDone >= 1) {
        int t = pickResearch();
        if (t >= 0) {
            int tc = arena::tech_price(t);
            if (tc > 0 && avail >= tc && o.can_research(t)) {
                c.research(t);
                avail -= tc;
                sentResearch = true;
                sentTech = t;
            }
        }
    }

    int reserveGoal = 0;
    if (o.age == 1) {
        if (sentUpgrade) reserveGoal = 260;
        else if (o.upgrade == 0) reserveGoal = 280;
        else reserveGoal = 260;
    } else if (o.age == 2) {
        if (sentUpgrade) reserveGoal = 220;
        else if (nCastleAll == 0) reserveGoal = 260;
        else if (o.upgrade == 0) reserveGoal = 520;
        else reserveGoal = 220;
    } else {
        if (nAcademyAll == 0) reserveGoal = 220;
        else {
            int nt = nextGoalTech();
            if (nt >= 0) reserveGoal = arena::tech_price(nt);
        }
    }

    bool techGoal = (o.age >= 3 &&
                     (nAcademyAll == 0 || nAcademyDone == 0 || (o.mask & 6) != 6 ||
                      o.research == arena::Veterans || o.research == arena::Powder));
    bool built = false;
    int collEssential = (o.age == 1 ? 2 : 3);
    int essentialBarracks = 2;
    int wantBarracks = (o.age == 1 ? 2 : (o.age == 2 ? 3 : 4));
    int ageCap = (o.age == 1 ? 45 : (o.age == 2 ? 75 : 110));

    if (!built && nBarracksAll == 0 && avail >= 65) {
        if (tryBuildKind(o, c, me, arena::Barracks, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    if (!built && o.age >= 3 && nAcademyAll == 0 && avail >= 220) {
        if (tryBuildKind(o, c, me, arena::Academy, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    if (!built && o.age >= 2 && nCastleAll == 0 && avail >= 260 &&
        (!techGoal || o.age == 2)) {
        if (tryBuildKind(o, c, me, arena::Castle, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    if (!built && nCollAll < collEssential && avail >= 70 &&
        (!techGoal || nCollAll == 0 || avail - 70 >= reserveGoal)) {
        if (tryBuildKind(o, c, me, arena::Collector, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    if (!built && nBarracksAll < essentialBarracks && avail >= 65 &&
        (!techGoal || nBarracksAll < 2 || avail - 65 >= reserveGoal)) {
        if (tryBuildKind(o, c, me, arena::Barracks, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    if (!built && o.pop >= o.cap - 1 && o.cap < ageCap && nBarracksAll < 8 &&
        avail >= 65 && (!techGoal || avail - 65 >= reserveGoal)) {
        if (tryBuildKind(o, c, me, arena::Barracks, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    int essTowers = (o.age >= 3 ? 2 : (o.age >= 2 ? 1 : 0));
    if (!built && nTowerAll < essTowers && avail >= 110 && nCollAll >= 2 &&
        (!techGoal || avail - 110 >= reserveGoal || homeThreat)) {
        if (tryBuildKind(o, c, me, arena::Tower, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    if (!built && o.age >= 2 && nWorkshopAll == 0 && nBarracksDone >= 2 &&
        avail - 120 >= reserveGoal) {
        if (tryBuildKind(o, c, me, arena::Workshop, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    if (!built && nCollAll < 6 && avail - 70 >= reserveGoal) {
        if (tryBuildKind(o, c, me, arena::Collector, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    if (!built && nBarracksAll < wantBarracks && avail - 65 >= reserveGoal &&
        nBarracksAll < 8) {
        if (tryBuildKind(o, c, me, arena::Barracks, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    int wantTowers = 1 + (o.age >= 2 ? 1 : 0) + (o.age >= 3 ? 1 : 0);
    if (!built && nTowerAll + nCannonAll < wantTowers && avail >= 110 &&
        ((avail - 110 >= reserveGoal) || (homeThreat && avail >= 110)) &&
        (homeThreat || o.round >= 24) && nCollAll >= 2) {
        if (tryBuildKind(o, c, me, arena::Tower, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }
    int wantCannons = (o.mask & (1 << arena::Powder)) ? (o.age >= 3 ? 2 : 1) : 0;
    if (!built && o.age >= 3 && nCannonAll < wantCannons &&
        ((avail - 220 >= reserveGoal) || (homeThreat && avail >= 220)) &&
        avail >= 220 && nCastleDone >= 1) {
        if (tryBuildKind(o, c, me, arena::Cannon, avail, ctx.basePos, ctx.enemyBasePos)) built = true;
    }

    // Training
    bool hasMajorGoal = false;
    if (o.age < 3) hasMajorGoal = true;
    else if (nAcademyAll == 0 || nAcademyDone == 0 || (o.mask & 6) != 6 ||
             o.research == arena::Veterans || o.research == arena::Powder)
        hasMajorGoal = true;
    bool savingMode = hasMajorGoal && reserveGoal > 0;
    int desiredArmy = (o.age == 1 ? 8 : (o.age == 2 ? 12 : 18));
    if (!hasMajorGoal) desiredArmy = o.cap;

    int localPop = o.pop;
    int localCounts[11];
    for (int i = 0; i < 11; ++i) localCounts[i] = ai.ownCounts[i];
    int spendable = avail;
    if (savingMode) {
        if (localPop < 4) {
            spendable = avail;
            S.armyCredit = 0;
        } else {
            int incomeNow = std::max(5, o.income);
            int rate;
            if (homeThreat) rate = 75;
            else if (o.age == 1) rate = (localPop < 6 ? 70 : 25);
            else if (localPop < desiredArmy) rate = 50;
            else rate = 40;
            S.armyCredit += incomeNow * rate / 100;
            if (S.armyCredit > 400) S.armyCredit = 400;
            int surplus = std::max(0, avail - reserveGoal);
            spendable = surplus + S.armyCredit;
            if (spendable > avail) spendable = avail;
        }
    } else {
        S.armyCredit = 0;
    }
    for (const auto* b : ctx.myBuildings) {
        if (b->left != 0) continue;
        if (b->kind != arena::Barracks && b->kind != arena::Castle) continue;
        if (localPop >= o.cap) break;
        if (b->queue >= 5) continue;
        if (localPop >= desiredArmy && !savingMode) continue;
        if (homeThreat && localPop >= desiredArmy) continue;
        if (spendable < 25) break;
        int budget = std::min(spendable, avail);
        if (budget < 25) break;
        ArmyInfo tmp = ai;
        for (int i = 0; i < 11; ++i) tmp.ownCounts[i] = localCounts[i];
        tmp.total = 0;
        for (int i = 0; i < 11; ++i) tmp.total += localCounts[i];
        int kind = chooseTrainKind(o, me, tmp, budget);
        if (kind < 0) break;
        int cost = arena::prices[kind];
        if (cost > budget) break;
        int w = arena::weight(kind);
        if (localPop + w > o.cap) break;
        c.train(b->id, kind);
        avail -= cost;
        spendable -= cost;
        localPop += w;
        localCounts[kind] += 1;
    }
    if (savingMode) {
        if (spendable < 0) spendable = 0;
        S.armyCredit = std::min(350, spendable);
    }
    // ---------------- Movement / Combat ----------------
    std::array<uint8_t, MAPN> reserved{};
    std::array<uint8_t, MAPN> enemyOcc{};
    for (const auto* e : ctx.enemyUnits) {
        if (arena::valid(e->pos)) enemyOcc[e->pos] = 1;
    }
    const arena::Building* enemyBaseB = nullptr;
    if (ctx.mainObjKind == 1) {
        for (const auto* eb : ctx.enemyBuildings) {
            if (eb->kind == arena::Base && eb->pos == ctx.enemyBasePos) {
                enemyBaseB = eb;
                break;
            }
        }
    }

    auto moveAlongField = [&](const arena::Unit* u, int uidx,
                              const std::array<int, MAPN>& field, int speed) -> bool {
        int cur = u->pos;
        if (field[cur] <= 0) return false;
        int path[2];
        int np = 0;
        int tmpcur = cur;
        ctx.occ[cur] = 0;
        for (int s = 0; s < speed; ++s) {
            if (field[tmpcur] <= 0) break;
            int bestN = -1;
            int bestVal = 1000000000;
            const auto& nb = arena::neighbors(tmpcur);
            for (int nx : nb) {
                if (!ctx.pass[nx]) continue;
                if (ctx.occ[nx] != 0) continue;
                if (reserved[nx]) continue;
                if (enemyOcc[nx]) continue;
                int v = field[nx];
                if (v < 0) continue;
                int score = v * 10;
                if (v >= field[tmpcur]) score += 80;
                score += ((nx * 7 + tmpcur * 3) % 5);
                if (score < bestVal) {
                    bestVal = score;
                    bestN = nx;
                }
            }
            if (bestN < 0) break;
            path[np++] = bestN;
            reserved[bestN] = 1;
            tmpcur = bestN;
        }
        if (np == 0) {
            ctx.occ[cur] = uidx + 1;
            return false;
        }
        ctx.occ[tmpcur] = uidx + 1;
        if (np == 1) c.step(u->id, path[0]);
        else c.step(u->id, path[0], path[1]);
        return true;
    };

    auto moveGreedy = [&](const arena::Unit* u, int uidx, int target, int speed,
                          bool away) -> bool {
        int cur = u->pos;
        int path[2];
        int np = 0;
        int tmpcur = cur;
        ctx.occ[cur] = 0;
        for (int s = 0; s < speed; ++s) {
            int bestN = -1;
            int bestScore = 1000000000;
            int curD = arena::distance(tmpcur, target);
            const auto& nb = arena::neighbors(tmpcur);
            for (int nx : nb) {
                if (!ctx.pass[nx]) continue;
                if (ctx.occ[nx] != 0) continue;
                if (reserved[nx]) continue;
                if (enemyOcc[nx] && !away) continue;
                int d = arena::distance(nx, target);
                int score = away ? (-d * 10) : (d * 10);
                if (!away && d >= curD) score += 25;
                if (away && d <= curD) score += 25;
                score += ((nx * 5 + tmpcur * 11) % 7);
                if (score < bestScore) {
                    bestScore = score;
                    bestN = nx;
                }
            }
            if (bestN < 0) break;
            path[np++] = bestN;
            reserved[bestN] = 1;
            tmpcur = bestN;
            int nd = arena::distance(tmpcur, target);
            if (!away && nd == 0) break;
        }
        if (np == 0) {
            ctx.occ[cur] = uidx + 1;
            return false;
        }
        ctx.occ[tmpcur] = uidx + 1;
        if (np == 1) c.step(u->id, path[0]);
        else c.step(u->id, path[0], path[1]);
        return true;
    };

    for (int ui = 0; ui < (int)ctx.myUnits.size(); ++ui) {
        const arena::Unit* u = ctx.myUnits[ui];
        int speed = arena::fast(u->kind) ? 2 : 1;
        int atkRange = unitAttackRange(u->kind, o.mask);
        int role = 0;
        auto itRole = S.role.find(u->id);
        if (itRole != S.role.end()) role = itRole->second;
        bool isGuard = role >= 100;
        int gsite = isGuard ? role - 100 : -1;
        if (gsite < 0 || gsite >= ns) {
            isGuard = false;
            gsite = -1;
        }

        if (u->kind == arena::Sapper) {
            const arena::Building* bt = nullptr;
            if (enemyBaseB &&
                arena::distance(u->pos, enemyBaseB->pos) <=
                    1 + arena::radius(enemyBaseB->kind)) {
                bt = enemyBaseB;
            } else {
                int bd = 1000000000;
                for (const auto* eb : ctx.enemyBuildings) {
                    int reach = 1 + arena::radius(eb->kind);
                    int d = arena::distance(u->pos, eb->pos);
                    if (d > reach) continue;
                    if (eb->kind == arena::Base) d -= 100;
                    if (d < bd) {
                        bd = d;
                        bt = eb;
                    }
                }
            }
            if (bt) {
                c.attack(u->id, bt->id);
                continue;
            }
        }

        if (role == 1) {
            const arena::Unit* tgt = nullptr;
            int bestD = 1000000000;
            for (const auto* e : ctx.enemyUnits) {
                int du = arena::distance(u->pos, e->pos);
                int db = arena::distance(e->pos, ctx.basePos);
                bool nearB = false;
                for (const auto* b : ctx.myBuildings) {
                    if (arena::distance(e->pos, b->pos) <= 5) {
                        nearB = true;
                        break;
                    }
                }
                if (db <= 8 || nearB || du <= 3) {
                    if (du < bestD) {
                        bestD = du;
                        tgt = e;
                    }
                }
            }
            if (tgt) {
                if (bestD <= atkRange) continue;
                if (ctx.hasThreatField) moveAlongField(u, ui, ctx.fThreat, speed);
                else moveGreedy(u, ui, tgt->pos, speed, false);
            } else {
                if (arena::distance(u->pos, ctx.basePos) > 4)
                    moveGreedy(u, ui, ctx.basePos, speed, false);
            }
            continue;
        }

        if (u->kind == arena::Medic) {
            // Heal when possible without moving.
            const arena::Unit* healTarget = nullptr;
            int bestScore = 1000000000;
            for (const auto* a : ctx.myUnits) {
                if (a->id == u->id) continue;
                int mh = unitMaxHp(a->kind, o.mask);
                if (a->hp >= mh) continue;
                int d = arena::distance(u->pos, a->pos);
                if (d > 2) continue;
                int score = d * 100 + a->hp * 10 / std::max(1, mh);
                if (score < bestScore) {
                    bestScore = score;
                    healTarget = a;
                }
            }
            if (healTarget) continue; // hold => heal
            // Move to nearest damaged ally within 10.
            const arena::Unit* nearDam = nullptr;
            int bestD = 1000;
            for (const auto* a : ctx.myUnits) {
                if (a->id == u->id) continue;
                int mh = unitMaxHp(a->kind, o.mask);
                if (a->hp >= mh) continue;
                int d = arena::distance(u->pos, a->pos);
                if (d < bestD) {
                    bestD = d;
                    nearDam = a;
                }
            }
            if (nearDam && bestD <= 12) {
                if (bestD > 2) moveGreedy(u, ui, nearDam->pos, 1, false);
                continue;
            }
            // Follow nearest non-medic ally.
            const arena::Unit* ally = nullptr;
            int allyD = 1000;
            for (const auto* a : ctx.myUnits) {
                if (a->id == u->id) continue;
                if (a->kind == arena::Medic) continue;
                int d = arena::distance(u->pos, a->pos);
                if (d < allyD) {
                    allyD = d;
                    ally = a;
                }
            }
            if (ally && allyD > 2) moveGreedy(u, ui, ally->pos, 1, false);
            continue;
        }

        if (u->kind == arena::Ballista || u->kind == arena::Trebuchet) {
            int targetPos = -1;
            int bestD = 1000000000;
            bool targetIsUnit = false;
            const arena::Building* targetB = nullptr;
            if (enemyBaseB && ctx.mainObjKind == 1) {
                targetPos = enemyBaseB->pos;
                bestD = arena::distance(u->pos, targetPos);
                targetB = enemyBaseB;
            } else {
                for (const auto* e : ctx.threatUnits) {
                    int d = arena::distance(u->pos, e->pos);
                    if (d <= 12 && d < bestD) {
                        bestD = d;
                        targetPos = e->pos;
                        targetIsUnit = true;
                    }
                }
                if (targetPos < 0 && (ctx.mainObjKind == 1 || ctx.mainObjKind == 0)) {
                    for (const auto* eb : ctx.enemyBuildings) {
                        int d = arena::distance(u->pos, eb->pos);
                        if (d <= 14 && d < bestD) {
                            bestD = d;
                            targetPos = eb->pos;
                            targetIsUnit = false;
                            targetB = eb;
                        }
                    }
                }
                if (targetPos < 0 && ctx.mainObjKind == 1) {
                    targetPos = ctx.mainObjPos;
                    bestD = arena::distance(u->pos, targetPos);
                    targetB = enemyBaseB;
                }
            }
            if (targetPos < 0) {
                // No enemy in sight: follow army objective.
                if (isGuard && gsite >= 0) {
                    if (!inSiteZone(u->pos, o.sites[gsite]) && ctx.hasSiteField[gsite])
                        moveAlongField(u, ui, ctx.fSite[gsite], 1);
                } else if (ctx.mainObjKind == 0 && ctx.hasSiteField[ctx.mainObjSite]) {
                    if (!inSiteZone(u->pos, o.sites[ctx.mainObjSite]))
                        moveAlongField(u, ui, ctx.fSite[ctx.mainObjSite], 1);
                } else if (ctx.mainObjKind == 2 || ctx.mainObjKind == 3) {
                    if (arena::distance(u->pos, ctx.basePos) > 4)
                        moveGreedy(u, ui, ctx.basePos, 1, false);
                } else if (ctx.hasBaseField) {
                    if (arena::distance(u->pos, ctx.enemyBasePos) > 6)
                        moveAlongField(u, ui, ctx.fBase, 1);
                }
                continue;
            }
            int minR = (u->kind == arena::Trebuchet) ? 4 : 2;
            int maxR = (u->kind == arena::Trebuchet) ? 7 : 6;
            if (!ctx.enemyBuildings.empty() || targetIsUnit) {
                // keep standard band
            } else if (targetPos == ctx.enemyBasePos) {
                maxR = (u->kind == arena::Trebuchet) ? 4 : 4;
            }
            if (bestD < minR) {
                moveGreedy(u, ui, targetPos, 1, true);
            } else if (bestD > maxR) {
                if (targetIsUnit && ctx.hasThreatField) {
                    moveAlongField(u, ui, ctx.fThreat, 1);
                } else if (targetPos == ctx.enemyBasePos && ctx.hasBaseField &&
                           ctx.mainObjKind == 1) {
                    moveAlongField(u, ui, ctx.fBase, 1);
                } else {
                    moveGreedy(u, ui, targetPos, 1, false);
                }
            } else {
                // In firing band: focus enemy buildings (especially base).
                int lo = (u->kind == arena::Trebuchet) ? 4 : 1;
                int hi = (u->kind == arena::Trebuchet) ? 9 : 6;
                const arena::Building* bt = nullptr;
                if (enemyBaseB && ctx.mainObjKind == 1 && bestD >= lo && bestD <= hi) {
                    bt = enemyBaseB;
                } else if (!targetIsUnit && targetB && bestD >= lo && bestD <= hi) {
                    bt = targetB;
                }
                if (!bt && enemyBaseB && ctx.mainObjKind == 1) {
                    int d = arena::distance(u->pos, enemyBaseB->pos);
                    if (d >= lo && d <= hi) bt = enemyBaseB;
                }
                if (!bt) {
                    int bd = 1000000000;
                    for (const auto* eb : ctx.enemyBuildings) {
                        int d = arena::distance(u->pos, eb->pos);
                        if (d < lo || d > hi) continue;
                        if (eb->kind == arena::Base) d -= 100;
                        if (d < bd) {
                            bd = d;
                            bt = eb;
                        }
                    }
                }
                if (bt) c.attack(u->id, bt->id);
            }
            continue;
        }

        bool guardEngage = false;
        if (isGuard && gsite >= 0) {
            const auto& s = o.sites[gsite];
            for (const auto* e : ctx.enemyUnits) {
                int de = arena::distance(e->pos, u->pos);
                if (de <= 2) {
                    guardEngage = true;
                    break;
                }
                int ds = arena::distance(e->pos, s.pos);
                if (s.second >= 0) ds = std::min(ds, arena::distance(e->pos, s.second));
                if (ds <= 2) {
                    guardEngage = true;
                    break;
                }
            }
        }

        bool engage = false;
        if (ctx.hasThreatField && !ctx.threatUnits.empty() &&
            (ctx.engageAllowed || isGuard)) {
            if (!isGuard) {
                if (ctx.mainObjKind == 3) {
                    for (const auto* e : ctx.threatUnits) {
                        bool near = (arena::distance(e->pos, ctx.basePos) <= 7);
                        if (!near) {
                            for (const auto* b : ctx.myBuildings) {
                                if (arena::distance(e->pos, b->pos) <= 4) {
                                    near = true;
                                    break;
                                }
                            }
                        }
                        if (near || arena::distance(e->pos, u->pos) <= atkRange) {
                            engage = true;
                            break;
                        }
                    }
                } else {
                    engage = true;
                }
            } else if (guardEngage) {
                engage = true;
            }
        }
        if (engage) {
            if (!isGuard && ctx.hasFocus && ctx.focusEnemyPos >= 0) {
                int fd = arena::distance(u->pos, ctx.focusEnemyPos);
                if (fd <= atkRange) {
                    continue; // hold; auto attack
                }
                int nearD = 1000000000;
                for (const auto* e : ctx.threatUnits) {
                    int d = arena::distance(u->pos, e->pos);
                    if (d < nearD) nearD = d;
                }
                if (nearD <= atkRange) continue;
                if (u->kind == arena::Knight && fd == 2) {
                    int bestN = -1;
                    for (int nx : arena::neighbors(u->pos)) {
                        if (!ctx.pass[nx] || ctx.occ[nx] != 0 || reserved[nx] ||
                            enemyOcc[nx])
                            continue;
                        if (arena::distance(nx, ctx.focusEnemyPos) <= 1) {
                            bestN = nx;
                            break;
                        }
                    }
                    if (bestN >= 0) {
                        ctx.occ[u->pos] = 0;
                        ctx.occ[bestN] = ui + 1;
                        reserved[bestN] = 1;
                        c.step_attack(u->id, bestN, ctx.focusEnemyId);
                        continue;
                    }
                }
                if (u->kind == arena::Rider && fd == 4) {
                    int bestN = -1;
                    for (int nx : arena::neighbors(u->pos)) {
                        if (!ctx.pass[nx] || ctx.occ[nx] != 0 || reserved[nx] ||
                            enemyOcc[nx])
                            continue;
                        if (arena::distance(nx, ctx.focusEnemyPos) <= 3) {
                            bestN = nx;
                            break;
                        }
                    }
                    if (bestN >= 0) {
                        ctx.occ[u->pos] = 0;
                        ctx.occ[bestN] = ui + 1;
                        reserved[bestN] = 1;
                        c.step_attack(u->id, bestN, ctx.focusEnemyId);
                        continue;
                    }
                }
                moveAlongField(u, ui, ctx.fFocus, speed);
                continue;
            }
            int nearId = -1;
            int nearD = 1000000000;
            for (const auto* e : ctx.threatUnits) {
                int d = arena::distance(u->pos, e->pos);
                if (d < nearD) {
                    nearD = d;
                    nearId = e->id;
                }
            }
            if (nearId >= 0 && nearD <= atkRange) {
                continue; // hold; auto attack
            }
            moveAlongField(u, ui, ctx.fThreat, speed);
            continue;
        }

        if (isGuard && gsite >= 0) {
            const auto& s = o.sites[gsite];
            if (inSiteZone(u->pos, s)) continue;
            if (ctx.hasSiteField[gsite]) moveAlongField(u, ui, ctx.fSite[gsite], speed);
            else moveGreedy(u, ui, s.pos, speed, false);
            continue;
        }

        // Army behaviour.
        if (ctx.mainObjKind == 0) {
            const auto& s = o.sites[ctx.mainObjSite];
            if (inSiteZone(u->pos, s)) continue;
            if (ctx.hasSiteField[ctx.mainObjSite])
                moveAlongField(u, ui, ctx.fSite[ctx.mainObjSite], speed);
            else moveGreedy(u, ui, s.pos, speed, false);
        } else if (ctx.mainObjKind == 1) {
            // Attack base.
            if (enemyBaseB) {
                int r = arena::radius(enemyBaseB->kind);
                int reach = (atkRange <= 1) ? (1 + r) : atkRange;
                if (arena::distance(u->pos, enemyBaseB->pos) <= reach) {
                    c.attack(u->id, enemyBaseB->id);
                    continue;
                }
            }
            bool canHitBuilding = false;
            for (const auto* eb : ctx.enemyBuildings) {
                int r = arena::radius(eb->kind);
                int stopD = (atkRange <= 1) ? (1 + r) : atkRange;
                if (arena::distance(u->pos, eb->pos) <= stopD) {
                    canHitBuilding = true;
                    break;
                }
            }
            if (canHitBuilding) continue;
            int stopD = (atkRange <= 1) ? 2 : atkRange;
            if (enemyBaseB && arena::distance(u->pos, ctx.enemyBasePos) <= stopD)
                continue;
            if (ctx.hasBaseField) moveAlongField(u, ui, ctx.fBase, speed);
            else moveGreedy(u, ui, ctx.enemyBasePos, speed, false);
        } else {
            // Rally near home.
            if (arena::distance(u->pos, ctx.basePos) <= 4) continue;
            if (ctx.hasBaseField) moveAlongField(u, ui, ctx.fBase, speed);
            else moveGreedy(u, ui, ctx.basePos, speed, false);
        }
    }
}
