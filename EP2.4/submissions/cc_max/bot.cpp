#include "arena_sdk.hpp"
#include <queue>
#include <unordered_map>

using namespace arena;

namespace {

struct OreInfo { int pos = -1, left = 800, owner = -2; };
struct BuildPlan { int kind = -1, pos = -1, ore = -1; };

static std::unordered_map<int, OreInfo> oreMap;

struct World {
    const Obs* o = nullptr;
    bool pass[2500], stopTile[2500];
    int occ[2500], reservedDest[2500];
    int flowGoals[20], flowDist[20][2500], nFlows = 0;
    std::vector<const Unit*> enemies;
    std::vector<const Building*> ownB, enemyB;
    std::vector<int> ownUnits;
    std::vector<BuildPlan> planned;
    int simMoney = 0, simPop = 0, mainBase = -1;

    void init(const Obs& obs) {
        o = &obs;
        for (int i = 0; i < 2500; ++i) {
            pass[i] = walkableTerrain(o->tiles[i]);
            stopTile[i] = (o->tiles[i] == '~' || o->tiles[i] == 'T');
            occ[i] = 0; reservedDest[i] = 0;
        }
        mainBase = -1;
        for (size_t i = 0; i < o->bases.size() && i < o->alive.size(); ++i) {
            int b = o->bases[i];
            if (o->alive[i]) {
                pass[b] = false;
                for (int n : neighbors(b)) pass[n] = false;
            }
            if ((int)i == o->me && o->alive[i]) mainBase = b;
        }
        enemies.clear(); ownB.clear(); enemyB.clear(); ownUnits.clear(); planned.clear();
        simMoney = o->money; simPop = o->pop;
        for (auto& u : o->units) {
            if (valid(u.pos)) occ[u.pos]++;
            if (u.team == o->me) ownUnits.push_back(u.id); else enemies.push_back(&u);
        }
        for (auto& b : o->buildings) {
            int r = radius(b.kind);
            bool ownWallOpen = (b.kind == Wall && b.team == o->me && !b.left);
            if (!ownWallOpen) {
                pass[b.pos] = false;
                if (r > 0) for (int n : neighbors(b.pos)) pass[n] = false;
            }
            if (b.kind == Wall && !b.left) stopTile[b.pos] = true;
            if (b.team == o->me) ownB.push_back(&b); else enemyB.push_back(&b);
        }
        for (int i = 0; i < 20; ++i) flowGoals[i] = -1;
        nFlows = 0;
    }

    const Unit* findUnit(int id) const {
        for (auto& u : o->units) if (u.id == id) return &u;
        return nullptr;
    }

    int getFlow(int goal) {
        if (!valid(goal)) return -1;
        for (int i = 0; i < nFlows; ++i) if (flowGoals[i] == goal) return i;
        if (nFlows >= 20) return -1;
        int idx = nFlows++;
        flowGoals[idx] = goal;
        for (int i = 0; i < 2500; ++i) flowDist[idx][i] = 1000000;
        std::queue<int> q;
        bool blockedGoal = !pass[goal];
        if (!blockedGoal) { flowDist[idx][goal] = 0; q.push(goal); }
        int seedR = blockedGoal ? 3 : 2;
        for (int dy = -seedR; dy <= seedR; ++dy) {
            for (int dx = -seedR; dx <= seedR; ++dx) {
                int sp = (goal / 50 + dy) * 50 + (goal % 50 + dx);
                if (!valid(sp) || distance(sp, goal) > seedR || !pass[sp]) continue;
                int sd = distance(sp, goal);
                if (sd < flowDist[idx][sp]) { flowDist[idx][sp] = sd; q.push(sp); }
            }
        }
        while (!q.empty()) {
            int p = q.front(); q.pop();
            int nd = flowDist[idx][p] + 1;
            for (int n : neighbors(p)) {
                if (!pass[n]) continue;
                if (flowDist[idx][n] > nd) { flowDist[idx][n] = nd; q.push(n); }
            }
        }
        return idx;
    }

    bool oreReserved(int orePos) const {
        for (auto& b : planned) if (b.kind == Collector && b.ore == orePos) return true;
        return false;
    }

    int effRange(int kind) const {
        int r = ranges[kind];
        if (o->mask & (1 << Powder)) {
            if (kind == Archer || kind == Rider || kind == Gunner || kind == Tower || kind == Castle) r += 1;
        }
        return r;
    }
};

bool planFits(World& w, int k, int p) {
    int r = radius(k);
    for (auto& b : w.planned) {
        int rb = radius(b.kind);
        int lim = (r > 0 || rb > 0) ? 1 : 0;
        if (distance(p, b.pos) - r - rb <= lim) return false;
    }
    return true;
}

bool addBuild(World& w, arena::Commands& c, int k, int p, int ore) {
    if (p < 0 || w.simMoney < prices[k] || !planFits(w, k, p)) return false;
    w.planned.push_back({k, p, ore});
    w.simMoney -= prices[k];
    c.build(k, p, ore);
    return true;
}

int findBuildingSpot(World& w, int k, int anchor, int minD, int maxD, int idealD) {
    if (anchor < 0) anchor = w.mainBase;
    if (anchor < 0) return -1;
    std::vector<std::pair<int,int>> cands;
    for (int p = 0; p < 2500; ++p) {
        char t = w.o->tiles[p];
        if (t != '.' && t != '^') continue;
        int d = distance(p, anchor);
        if (d < minD || d > maxD) continue;
        if (!planFits(w, k, p)) continue;
        int score = std::abs(d - idealD) * 5 + (t == '^' ? -4 : 0) + w.occ[p] * 8;
        for (int n : neighbors(p)) if (w.o->tiles[n] == '$' || w.o->tiles[n] == '*') score += 3;
        cands.push_back({score, p});
    }
    std::sort(cands.begin(), cands.end());
    for (size_t i = 0; i < cands.size(); ++i) {
        if (w.o->can_build(k, cands[i].second, -1)) return cands[i].second;
    }
    // Fallback: search near other finished own extending buildings for extension availability.
    int tried = 0;
    for (auto b : w.ownB) {
        if (b->left != 0 || !extends(b->kind) || b->pos == anchor) continue;
        if (++tried > 10) break;
        for (int p : neighbors(b->pos)) {
            if (!valid(p) || (w.o->tiles[p] != '.' && w.o->tiles[p] != '^')) continue;
            for (int q : neighbors(p)) {
                if (!valid(q) || (w.o->tiles[q] != '.' && w.o->tiles[q] != '^')) continue;
                if (!planFits(w, k, q)) continue;
                if (w.o->can_build(k, q, -1)) return q;
            }
        }
    }
    return -1;
}

int findCollectorSpot(World& w, int orePos) {
    if (w.oreReserved(orePos)) return -1;
    int bestP = -1, bestScore = 100000000;
    for (int p : neighbors(orePos)) {
        if (w.o->tiles[p] != '.' && w.o->tiles[p] != '^') continue;
        if (!planFits(w, Collector, p)) continue;
        if (!w.o->can_build(Collector, p, orePos)) continue;
        int score = (w.mainBase >= 0 ? distance(p, w.mainBase) : 10) + w.occ[p] * 10;
        for (auto e : w.enemies) {
            int d = distance(p, e->pos);
            if (d < 12) score += (12 - d) * 5;
        }
        if (score < bestScore) { bestScore = score; bestP = p; }
    }
    return bestP;
}

int nearestPassable(World& w, int p) {
    if (valid(p) && w.pass[p]) return p;
    for (int rad = 1; rad <= 6; ++rad) {
        int best = -1, bd = 99999;
        for (int y = std::max(0, p/50 - rad); y <= std::min(49, p/50 + rad); ++y)
            for (int x = std::max(0, p%50 - rad); x <= std::min(49, p%50 + rad); ++x) {
                int q = y * 50 + x;
                if (w.pass[q] && distance(q, p) < bd) { bd = distance(q, p); best = q; }
            }
        if (best >= 0) return best;
    }
    return p;
}

int stepTowardTile(World& w, int from, int to, int steps) {
    int cur = from;
    for (int i = 0; i < steps; ++i) {
        int best = cur, bd = distance(cur, to);
        for (int n : neighbors(cur)) {
            if (!w.pass[n]) continue;
            int d = distance(n, to);
            if (d < bd) { bd = d; best = n; }
        }
        if (best == cur) break;
        cur = best;
    }
    return cur;
}

int estimateDamage(int kind, int targetKind, bool isBldg, int mask) {
    int p = combatPower(kind, mask);
    if (isBldg) {
        if (kind == Archer || kind == Rider) p /= 2;
        else if (kind == Gunner) p = p * 3 / 4;
        else if (kind == Sapper) p = 54;
        else if (kind == Ballista) p = (mask & (1 << Powder)) ? 100 : 84;
        else if (kind == Trebuchet) p = 210;
        return p;
    }
    return counterDamage(kind, targetKind, p);
}

void updateMemory(World& w) {
    for (auto& o : w.o->ores) {
        if (!valid(o.pos)) continue;
        auto& oi = oreMap[o.pos];
        oi.pos = o.pos;
        if (o.owner != -2 || oi.owner == -2) { oi.left = o.left; oi.owner = o.owner; }
    }
    for (auto b : w.ownB) if (b->kind == Collector) { auto& oi = oreMap[b->ore]; oi.pos = b->ore; oi.owner = w.o->me; }
    for (auto b : w.enemyB) if (b->kind == Collector) { auto& oi = oreMap[b->ore]; oi.pos = b->ore; oi.owner = b->team; }
}

struct EconomyStats {
    int barracks = 0, barracksBuilding = 0, castle = 0, castleBuilding = 0;
    int collector = 0, collectorBuilding = 0, tower = 0, academy = 0, workshop = 0;
    int activeCollectors = 0;
    void count(World& w) {
        for (auto b : w.ownB) {
            if (b->kind == Barracks) { if (b->left == 0) barracks++; else barracksBuilding++; }
            if (b->kind == Castle) { if (b->left == 0) castle++; else castleBuilding++; }
            if (b->kind == Collector) {
                collector++;
                if (b->left > 0) collectorBuilding++;
                else {
                    bool oreOk = true;
                    for (auto& o : w.o->ores) if (o.pos == b->ore && o.left == 0) oreOk = false;
                    if (oreOk) activeCollectors++;
                }
            }
            if (b->kind == Tower && b->left == 0) tower++;
            if (b->kind == Academy && b->left == 0) academy++;
            if (b->kind == Workshop && b->left == 0) workshop++;
        }
    }
};

int enemyUnitCountNear(World& w, int pos, int rad) {
    int n = 0;
    for (auto e : w.enemies) if (distance(e->pos, pos) <= rad) n++;
    return n;
}

int nearestEnemyUnitPos(World& w, int pos, int maxD) {
    int best = -1, bd = maxD + 1;
    for (auto e : w.enemies) { int d = distance(pos, e->pos); if (d < bd) { bd = d; best = e->pos; } }
    return best;
}

const Unit* bestUnitTarget(World& w, const Unit* u) {
    int r = w.effRange(u->kind);
    const Unit* best = nullptr;
    int bestScore = -100000000;
    int myPower = combatPower(u->kind, w.o->mask);
    for (auto e : w.enemies) {
        int d = distance(u->pos, e->pos);
        if (d > r || d == 0) continue;
        if (u->kind == Trebuchet && d < 4) continue;
        int dmg = estimateDamage(u->kind, e->kind, false, w.o->mask);
        int score = dmg * 10 - e->hp * 2;
        if (dmg >= e->hp) score += 1500;
        if (dmg > myPower) score += 250;
        if (e->kind == Archer || e->kind == Gunner || e->kind == Ballista || e->kind == Trebuchet || e->kind == Medic) score += 120;
        score -= d * 15;
        if (score > bestScore) { bestScore = score; best = e; }
    }
    return best;
}

const Building* bestBldgTarget(World& w, const Unit* u) {
    int r = w.effRange(u->kind);
    const Building* best = nullptr;
    int bestScore = -100000000;
    for (auto b : w.enemyB) {
        int d = distance(u->pos, b->pos);
        int lim = r + (radius(b->kind) ? 1 : 0);
        if (d > lim || d == 0) continue;
        if (u->kind == Trebuchet && d < 4) continue;
        int score = 500 - b->hp / 4 - d * 10;
        if (b->kind == Base) score += 350 - b->hp / 5;
        else if (b->kind == Tower || b->kind == Castle || b->kind == Cannon) score += 220;
        else if (b->kind == Collector) score -= 60;
        if (u->kind == Sapper || u->kind == Ballista || u->kind == Trebuchet) score += 500;
        if (score > bestScore) { bestScore = score; best = b; }
    }
    return best;
}

const Building* bestSiegeBuilding(World& w, const Unit* u, int maxD) {
    const Building* best = nullptr;
    int bestSc = 100000000;
    for (auto b : w.enemyB) {
        int d = distance(u->pos, b->pos);
        if (d > maxD) continue;
        int sc = d * 10;
        if (b->kind == Base) sc -= 120;
        else if (b->kind == Castle || b->kind == Tower || b->kind == Cannon) sc -= 80;
        else if (b->kind == Collector) sc += 60;
        if (sc < bestSc) { bestSc = sc; best = b; }
    }
    return best;
}

const Unit* bestLocalFoe(World& w, const Unit* u, int maxD, int anchor = -1, int maxAnchorDist = 999) {
    const Unit* best = nullptr;
    int bestSc = -1000000;
    int myP = combatPower(u->kind, w.o->mask);
    for (auto e : w.enemies) {
        int d = distance(u->pos, e->pos);
        if (d > maxD) continue;
        if (anchor >= 0 && distance(e->pos, anchor) > maxAnchorDist) continue;
        int dmg = estimateDamage(u->kind, e->kind, false, w.o->mask);
        int sc = dmg * 12 - e->hp * 2 - d * 45;
        if (dmg >= e->hp) sc += 800;
        if (dmg > myP) sc += 180;
        if (e->kind == Archer || e->kind == Gunner || e->kind == Ballista) sc += 60;
        if (sc > bestSc) { bestSc = sc; best = e; }
    }
    return best;
}

int strictStepToward(World& w, const Unit* u, int targetPos, int keepNear = -1, int keepRad = 2) {
    int curD = distance(u->pos, targetPos);
    int bestN = -1, bestScore = 100000000;
    for (int n : neighbors(u->pos)) {
        if (!w.pass[n] || w.occ[n] > 0 || w.reservedDest[n]) continue;
        int d = distance(n, targetPos);
        if (d >= curD) continue;
        if (keepNear >= 0 && distance(n, keepNear) > keepRad) continue;
        char t = w.o->tiles[n];
        int sc = d * 20 + (t == '~' || t == 'T' ? 4 : 0) + ((n * 31 + u->id * 7) % 9);
        if (sc < bestScore) { bestScore = sc; bestN = n; }
    }
    return bestN;
}

int flowStepToward(World& w, const Unit* u, int goal, int flowIdx) {
    if (flowIdx >= 0 && flowIdx < w.nFlows) {
        int curF = w.flowDist[flowIdx][u->pos];
        int bestN = -1, bestF = curF;
        for (int n : neighbors(u->pos)) {
            if (!w.pass[n] || w.occ[n] > 0 || w.reservedDest[n]) continue;
            int f = w.flowDist[flowIdx][n];
            if (f < bestF || (f == bestF && bestN >= 0 && ((n * 17 + u->id) % 13) < ((bestN * 17 + u->id) % 13))) {
                if (f <= bestF) { bestF = f; bestN = n; }
            }
        }
        if (bestN >= 0) return bestN;
    }
    return strictStepToward(w, u, goal);
}

} // namespace

namespace {

int chooseTrainKind(World& w, const Building* b) {
    int counts[21] = {}, ec[21] = {};
    for (int id : w.ownUnits) { auto u = w.findUnit(id); if (u) counts[u->kind]++; }
    for (auto e : w.enemies) ec[e->kind]++;
    int wgt[21] = {};
    int cavThreat = ec[Knight] + ec[Rider] * 2;
    int archThreat = ec[Archer] * 2 + ec[Rider] + ec[Gunner];
    int front = counts[Spear] + counts[Shield] + counts[Knight];
    int back = counts[Archer] + counts[Gunner] + counts[Rider];

    wgt[Spear] = 20 + std::min(35, cavThreat * 4);
    wgt[Shield] = 22 + std::min(30, archThreat * 2);
    wgt[Archer] = 24 + std::min(20, (ec[Spear] + ec[Sapper]) * 2);
    if (front * 2 < back) { wgt[Spear] += 15; wgt[Shield] += 20; wgt[Archer] /= 2; }
    wgt[Sapper] = 4;
    if (counts[Scout] < 1 && w.o->round < 90) wgt[Scout] = 4;
    if (counts[Medic] < 4 && w.o->pop > 20) wgt[Medic] = 8;

    if (w.o->unlocked(Knight)) {
        wgt[Knight] = 34 + std::min(28, (ec[Archer] + ec[Shield] + ec[Gunner] + ec[Ballista]) * 2);
        if (cavThreat > 20 && ec[Spear] > 10) wgt[Knight] = 20;
    }
    if (w.o->unlocked(Rider)) wgt[Rider] = 14 + std::min(12, ec[Spear]);
    if (w.o->unlocked(Ballista)) wgt[Ballista] = counts[Ballista] < 4 ? 13 : (counts[Ballista] < 6 ? 4 : 0);
    if (w.o->unlocked(Gunner)) {
        wgt[Gunner] = 45 + std::min(25, (ec[Spear] + ec[Shield] + ec[Sapper]) * 2);
        wgt[Archer] /= 3;
    }
    if (w.o->unlocked(Trebuchet)) wgt[Trebuchet] = (counts[Trebuchet] < 3 && b->kind == Castle) ? 16 : 0;
    if (w.o->age == 1) { wgt[Knight] = wgt[Rider] = wgt[Ballista] = wgt[Gunner] = wgt[Trebuchet] = 0; }
    if (b->kind == Castle && w.o->age >= 2) {
        wgt[Scout] = 0; wgt[Medic] /= 2; wgt[Sapper] = 0;
        if (w.o->unlocked(Knight)) wgt[Knight] += 12;
        if (w.o->unlocked(Gunner)) wgt[Gunner] += 12;
    }
    int sum = 0;
    for (int k = Spear; k <= Trebuchet; ++k) {
        if (!w.o->unlocked(k) || w.simMoney < prices[k]) wgt[k] = 0;
        sum += wgt[k];
    }
    if (sum == 0) {
        if (w.o->unlocked(Archer) && w.simMoney >= prices[Archer]) return Archer;
        if (w.o->unlocked(Shield) && w.simMoney >= prices[Shield]) return Shield;
        if (w.o->unlocked(Spear) && w.simMoney >= prices[Spear]) return Spear;
        return -1;
    }
    int h = std::abs(b->id * 73 + b->queue * 37 + w.o->round * 13 + (b->pos % 97) * 7) % sum;
    for (int k = 0; k <= Trebuchet; ++k) { h -= wgt[k]; if (h < 0) return k; }
    return -1;
}

bool goalPosCheck(int p) { return p >= 0 && p < 2500; }

bool urgentDef(World& w, int baseAnchor) {
    return baseAnchor >= 0 && enemyUnitCountNear(w, baseAnchor, 9) >= 3;
}

static int spotCooldown[25];
static int earlyTrainSpent = 0;
static bool waveActive = false;

void macroFort(World& w, arena::Commands& c) {
    EconomyStats es; es.count(w);
    int baseAnchor = w.mainBase >= 0 ? w.mainBase : (w.ownB.empty() ? -1 : w.ownB[0]->pos);
    if (baseAnchor < 0) return;
    int rNow = w.o->round;
    if (rNow <= 1) {
        earlyTrainSpent = 0; waveActive = false;
        for (int i = 0; i < 25; ++i) spotCooldown[i] = 0;
    }

    if (es.barracks + es.barracksBuilding == 0) {
        int p = findBuildingSpot(w, Barracks, baseAnchor, 4, 11, 6);
        if (p >= 0 && addBuild(w, c, Barracks, p, -1)) es.barracksBuilding++;
        else spotCooldown[Barracks] = rNow + 10;
    }

    // Placeable free ores near our extending buildings.
    std::vector<int> placeableOres;
    if (spotCooldown[Collector] <= rNow) {
        std::vector<std::pair<int,int>> cands;
        for (auto& kv : oreMap) {
            if (kv.second.owner != -1 || w.oreReserved(kv.first)) continue;
            bool ownHere = false;
            for (auto b : w.ownB) if (b->kind == Collector && b->ore == kv.first) ownHere = true;
            if (ownHere) continue;
            int nearB = 999;
            for (auto b : w.ownB) if (b->left == 0 && extends(b->kind)) nearB = std::min(nearB, distance(b->pos, kv.first));
            if (nearB > 14) continue;
            cands.push_back({nearB * 4 - (w.o->tiles[kv.first] == '*' ? 20 : 0), kv.first});
        }
        std::sort(cands.begin(), cands.end());
        for (size_t i = 0; i < cands.size() && i < 12; ++i)
            if (findCollectorSpot(w, cands[i].second) >= 0) placeableOres.push_back(cands[i].second);
    }
    auto placeOneCol = [&]() {
        for (int opos : placeableOres) {
            int p = findCollectorSpot(w, opos);
            if (p >= 0 && addBuild(w, c, Collector, p, opos)) return true;
        }
        spotCooldown[Collector] = rNow + 30;
        return false;
    };

    if (w.o->age == 1 && w.o->upgrade == 0 && es.collector + es.collectorBuilding == 0 && w.simMoney >= 70 && !placeableOres.empty()) {
        if (placeOneCol()) { es.collectorBuilding++; placeableOres.clear(); }
    }

    int fieldN = 0;
    for (auto& u : w.o->units) if (u.team == w.o->me && u.kind != Scout) fieldN++;

    // Milestones: Age2, Castle, Age3 (not before 28 field units or round 200).
    int mLock = 0, mKind = -1;
    if (w.o->age == 1 && w.o->upgrade == 0 && es.barracks + es.barracksBuilding >= 1) { mLock = 280; mKind = 1; }
    else if (w.o->age >= 2 && es.castle + es.castleBuilding < 2 && es.barracks >= 2 && (es.castle >= 1 ? fieldN >= 18 : fieldN >= 14)) { mLock = prices[Castle]; mKind = 2; }
    else if (w.o->age == 2 && w.o->upgrade == 0 && es.castle >= 1 && (fieldN >= 30 || rNow >= 215)) { mLock = 520; mKind = 3; }
    else if (w.o->age >= 3 && es.academy >= 1 && w.o->research < 0 && !(w.o->mask & (1 << Powder))) { mLock = tech_price(Powder); mKind = 4; }
    else if (w.o->age >= 3 && es.academy >= 1 && w.o->research < 0 && !(w.o->mask & (1 << Mining)) && es.activeCollectors >= 3) { mLock = tech_price(Mining); mKind = 6; }
    else if (w.o->age >= 3 && es.academy >= 1 && w.o->research < 0 && !(w.o->mask & (1 << Veterans)) && rNow < 560) { mLock = tech_price(Veterans); mKind = 5; }

    if (mKind == 1 && w.simMoney >= 280) { c.upgrade(); w.simMoney -= 280; mLock = 0; mKind = -1; }
    else if (mKind == 3 && w.simMoney >= 520) { c.upgrade(); w.simMoney -= 520; mLock = 0; mKind = -1; }
    else if ((mKind == 4 || mKind == 5 || mKind == 6) && w.o->research < 0) {
        int tech = mKind == 4 ? Powder : (mKind == 6 ? Mining : Veterans);
        if (w.simMoney >= tech_price(tech)) { c.research(tech); w.simMoney -= tech_price(tech); mLock = 0; mKind = -1; }
    }
    if (mKind == 2 && w.simMoney >= prices[Castle]) {
        int p = findBuildingSpot(w, Castle, baseAnchor, 3, 10, 5);
        if (p >= 0 && addBuild(w, c, Castle, p, -1)) { es.castleBuilding++; mLock = 0; mKind = -1; }
        else { spotCooldown[Castle] = rNow + 20; mLock = 0; mKind = -1; }
    }

    // Single next-infrastructure item reserve (never deadlocks on unplaceable items).
    int barrTarget = (w.o->age == 1) ? (w.o->upgrade > 0 ? 2 : 1) : (w.o->age == 2 ? 3 : 4);
    if (w.o->pop >= w.o->cap - 5 && es.barracks < 5 && w.o->age >= 2) barrTarget = std::max(barrTarget, es.barracks + 1);
    int colTarget = (w.o->age == 1 && w.o->upgrade == 0) ? 1 : (w.o->age == 1 ? 3 : (w.o->age == 2 ? 4 : 5));

    int infraKind = -1;
    if (w.o->age >= 3 && es.academy == 0 && spotCooldown[Academy] <= rNow) infraKind = Academy;
    else if (es.barracks + es.barracksBuilding < barrTarget && es.barracks >= 1 && spotCooldown[Barracks] <= rNow) infraKind = Barracks;
    else if (es.activeCollectors + es.collectorBuilding < colTarget && es.collectorBuilding == 0 && !placeableOres.empty()) infraKind = Collector;
    else if (w.o->age >= 2 && es.tower < 2 && spotCooldown[Tower] <= rNow) infraKind = Tower;

    auto tryInfra = [&](int k, int anchor, int mnD, int mxD, int idD, int ore) -> bool {
        int p = (k == Collector) ? -1 : findBuildingSpot(w, k, anchor, mnD, mxD, idD);
        if (k == Collector) return placeOneCol();
        if (p >= 0 && addBuild(w, c, k, p, ore)) return true;
        spotCooldown[k] = rNow + 20;
        return false;
    };

    auto wantInfraKind = [&]() -> int {
        if (w.o->age >= 3 && es.academy == 0 && spotCooldown[Academy] <= rNow) return Academy;
        if (es.barracks + es.barracksBuilding < barrTarget && es.barracks >= 1 && spotCooldown[Barracks] <= rNow) return Barracks;
        if (es.activeCollectors + es.collectorBuilding < colTarget && es.collectorBuilding == 0 && !placeableOres.empty() && spotCooldown[Collector] <= rNow) return Collector;
        if (w.o->age >= 2 && es.tower < 2 && spotCooldown[Tower] <= rNow) return Tower;
        if (es.barracks + es.barracksBuilding < barrTarget && spotCooldown[Barracks] <= rNow) return Barracks;
        return -1;
    };
    infraKind = wantInfraKind();
    int infraLock = (infraKind >= 0) ? prices[infraKind] : 0;
    // Build when threshold (price + mLock) reached; training floor keeps money at >= threshold.
    int lockFloor = (infraKind >= 0) ? (prices[infraKind] + mLock) : mLock;
    if (infraKind >= 0 && w.simMoney >= lockFloor) {
        if (tryInfra(infraKind, baseAnchor, 4, 14, 7, -1)) {
            lockFloor = mLock; // one infra build per round; recompute for training below
            int nextK = wantInfraKind();
            if (nextK >= 0 && !(nextK == infraKind && spotCooldown[infraKind] > rNow)) {
                bool sameStillNeeded = true;
                // Re-evaluate via helper by checking rough counts; keep simple floor = mLock + next price if still wanted.
                if (nextK == infraKind) sameStillNeeded = (infraKind == Collector ? true : true);
            }
            // Recompute next infra reserve cleanly using current es updates below.
        }
    }
    // Recompute remaining infra lock after placement for training.
    {
        int nextInfra = -1;
        if (w.o->age >= 3 && es.academy == 0 && spotCooldown[Academy] <= rNow) nextInfra = Academy;
        else if (es.barracks + es.barracksBuilding < barrTarget && spotCooldown[Barracks] <= rNow && (es.barracks >= 1 || w.o->upgrade > 0)) nextInfra = Barracks;
        else if (es.activeCollectors + es.collectorBuilding < colTarget && es.collectorBuilding == 0 && !placeableOres.empty() && spotCooldown[Collector] <= rNow) nextInfra = Collector;
        else if (w.o->age >= 2 && es.tower < 2 && spotCooldown[Tower] <= rNow) nextInfra = Tower;
        lockFloor = (nextInfra >= 0) ? (prices[nextInfra] + mLock) : mLock;
    }

    // Surplus extra castles for cap and defense.
    if (w.o->age >= 2 && es.castle + es.castleBuilding < 3 && w.simMoney >= 260 + lockFloor + 300) {
        int p = findBuildingSpot(w, Castle, baseAnchor, 5, 12, 8);
        if (p >= 0) addBuild(w, c, Castle, p, -1);
    }
    // Non-locked techs from surplus.
    if (w.o->age >= 3 && es.academy >= 1 && w.o->research < 0 && lockFloor == 0) {
        if (!(w.o->mask & (1 << Mining)) && es.activeCollectors >= 3 && w.simMoney >= 200) { c.research(Mining); w.simMoney -= 180; }
        else if (!(w.o->mask & (1 << Veterans)) && w.simMoney >= 340) { c.research(Veterans); w.simMoney -= 300; }
    }

    // Budgeted continuous training: keeps producing units even while saving for milestones.
    static int trainBudget = 0;
    if (rNow <= 1) trainBudget = 0;
    int shMineC = 0;
    for (auto& s : w.o->sites) if (s.owner == w.o->me) shMineC++;
    int incomeEst = (w.o->age == 1 ? 5 : (w.o->age == 2 ? 8 : 12)) + es.activeCollectors * 2 + shMineC * 2;
    int spendRate = 24;
    if (mKind == 1) spendRate = std::max(4, incomeEst - 6);
    else if (mKind == 2) spendRate = std::max(7, incomeEst - 11);
    else if (mKind == 3) spendRate = std::max(9, incomeEst - 16);
    else if (mKind == 4 || mKind == 5 || mKind == 6) spendRate = std::max(8, incomeEst / 2);
    int capB = (mKind >= 0) ? 45 : 110;
    trainBudget = std::min(capB, trainBudget + spendRate);

    for (auto b : w.ownB) {
        if (b->left != 0 || (b->kind != Barracks && b->kind != Castle)) continue;
        int q = b->queue;
        for (int add = 0; add < 5 && q < 5; ++add) {
            if (w.simPop >= w.o->cap) break;
            int k = chooseTrainKind(w, b);
            if (k < 0) break;
            int cost = prices[k];
            bool earlyOk = (w.o->age == 1 && mKind == 1 && earlyTrainSpent < 80 && (k == Spear || k == Shield || k == Archer) && w.simMoney >= cost);
            bool normalOk = (w.simMoney - cost >= lockFloor);
            bool creditOk = (!normalOk && !earlyOk && trainBudget >= cost && w.simMoney >= cost + 20);
            if (!earlyOk && !normalOk && !creditOk) {
                // Cheap unit if credit remains but expensive kind chosen.
                if (mKind >= 1 && trainBudget >= 25 && w.simMoney >= 45) {
                    int ck = (trainBudget >= 30 && w.simMoney >= 50) ? Shield : Spear;
                    if (w.simPop + 1 <= w.o->cap) {
                        c.train(b->id, ck); w.simMoney -= prices[ck]; w.simPop += 1; trainBudget -= prices[ck]; q++; continue;
                    }
                }
                break;
            }
            if (w.simMoney < cost || w.simPop + weight(k) > w.o->cap) break;
            c.train(b->id, k);
            w.simMoney -= cost; w.simPop += weight(k); q++;
            if (earlyOk) earlyTrainSpent += cost;
            else if (creditOk) trainBudget -= cost;
        }
    }
}

void microFort(World& w, arena::Commands& c) {
    int rNow = w.o->round;
    int baseAnchor = w.mainBase >= 0 ? w.mainBase : (w.ownB.empty() ? -1 : w.ownB[0]->pos);

    int attackBase = -1, bestBSc = 100000000;
    for (size_t i = 0; i < w.o->bases.size() && i < w.o->alive.size(); ++i) {
        if ((int)i == w.o->me || !w.o->alive[i]) continue;
        int bp = w.o->bases[i];
        int d = baseAnchor >= 0 ? distance(bp, baseAnchor) : 20;
        int def = 0; for (auto e : w.enemies) if (distance(e->pos, bp) < 10) def++;
        int sc = d * 3 + def * 12;
        if (sc < bestBSc) { bestBSc = sc; attackBase = bp; }
    }

    // Rally point 5 tiles from base toward attack direction; tight defensive ball.
    int rallyPos = baseAnchor;
    if (baseAnchor >= 0 && attackBase >= 0) rallyPos = nearestPassable(w, stepTowardTile(w, baseAnchor, attackBase, 5));

    int homeThreats = 0, closeHomeThreats = 0;
    for (auto e : w.enemies) {
        if (e->kind == Scout || baseAnchor < 0) continue;
        int d = distance(e->pos, baseAnchor);
        if (d <= 15) homeThreats++;
        if (d <= 11) closeHomeThreats++;
    }

    int fieldN = 0;
    for (int id : w.ownUnits) { auto u = w.findUnit(id); if (u && u->kind != Scout) fieldN++; }
    bool isFFA = ((int)w.o->alive.size() >= 4);

    if (!waveActive) {
        if (fieldN >= (isFFA ? 32 : 36) && closeHomeThreats <= 2 && homeThreats <= 4 && attackBase >= 0) waveActive = true;
    } else {
        if (fieldN <= 18 || closeHomeThreats >= 4) waveActive = false;
    }

    int tshC[8] = {};
    for (auto& s : w.o->sites) if (s.owner >= 0 && s.owner < 8) tshC[s.owner]++;
    int myShC = tshC[w.o->me], maxOShC = 0;
    for (int t = 0; t < 8; ++t) if (t != w.o->me) maxOShC = std::max(maxOShC, tshC[t]);

    // Shrine objective selection (includes enemy-held shrines so we can actually take them).
    static int lockedShIdx = -2, lockedShUntil = 0;
    if (rNow <= 1) { lockedShIdx = -2; lockedShUntil = 0; }
    auto shNeeds = [&](int i) {
        if (i < 0 || i >= (int)w.o->sites.size()) return false;
        auto& s = w.o->sites[i];
        return s.owner != w.o->me || enemyUnitCountNear(w, s.pos, 4) > 0;
    };
    int targetSh = -1, bestShSc = 100000000;
    for (size_t i = 0; i < w.o->sites.size(); ++i) {
        if (!shNeeds((int)i)) continue;
        auto& s = w.o->sites[i];
        int en = enemyUnitCountNear(w, s.pos, 4);
        int d = baseAnchor >= 0 ? distance(s.pos, baseAnchor) : 20;
        int sc = d * 2 + en * 16 + (s.owner == w.o->me ? -70 : 0) - (s.owner == -1 ? 15 : 0);
        if (sc < bestShSc) { bestShSc = sc; targetSh = (int)i; }
    }
    if (targetSh >= 0) {
        if (!shNeeds(lockedShIdx) || rNow >= lockedShUntil || (targetSh != lockedShIdx && bestShSc + 20 < bestShSc)) {
            if (!shNeeds(lockedShIdx) || rNow >= lockedShUntil) { lockedShIdx = targetSh; lockedShUntil = rNow + 35; }
        }
        if (shNeeds(lockedShIdx)) targetSh = lockedShIdx;
    } else lockedShIdx = -1;

    bool wrathNeed = (myShC < maxOShC && rNow > 250);
    int armyGoal = attackBase;
    bool goalIsShrine = false, goalShIdx = -1;
    if (closeHomeThreats >= 2 || closeHomeThreats >= 1 && homeThreats >= 4) {
        // Defend home: converge on threat centroid rather than far shrines.
        armyGoal = rallyPos;
    } else if (targetSh >= 0 && (!waveActive || wrathNeed || myShC == 0) && fieldN >= 10) {
        // Only go for shrines that are not too far or suicidal to reach with current group.
        int enAtSh = enemyUnitCountNear(w, w.o->sites[targetSh].pos, 4);
        if (enAtSh <= fieldN || enAtSh <= 4) { armyGoal = w.o->sites[targetSh].pos; goalIsShrine = true; goalShIdx = targetSh; }
        else armyGoal = rallyPos;
    } else {
        armyGoal = attackBase;
    }

    int fGoal = armyGoal >= 0 ? w.getFlow(armyGoal) : -1;
    int fRally = rallyPos >= 0 ? w.getFlow(rallyPos) : -1;

    // Pick a shared focus enemy near armyGoal or our army to concentrate fire.
    int focusId = -1, bestFocusSc = -1000000;
    for (auto e : w.enemies) {
        int dG = armyGoal >= 0 ? distance(e->pos, armyGoal) : 99;
        if (dG > 14 && homeThreats == 0) continue;
        int attackers = 0;
        for (int id : w.ownUnits) { auto u = w.findUnit(id); if (u && u->kind != Medic && distance(u->pos, e->pos) <= w.effRange(u->kind) + 1) attackers++; }
        int sc = attackers * 100 - e->hp - dG * 8;
        if (sc > bestFocusSc) { bestFocusSc = sc; focusId = e->id; }
    }
    const Unit* focusUnit = nullptr;
    if (focusId >= 0) for (auto e : w.enemies) if (e->id == focusId) focusUnit = e;

    for (int uid : w.ownUnits) {
        const Unit* u = w.findUnit(uid);
        if (!u || !valid(u->pos)) continue;
        int k = u->kind;
        int myRng = w.effRange(k);
        bool canFire = (k == Gunner || k == Trebuchet) ? (u->ready == 0) : true;
        int needStat = (k == Trebuchet) ? 2 : (k == Ballista ? 1 : 0);
        bool setUp = (u->stationary >= needStat);

        if (k == Medic) {
            bool heal = false;
            for (auto& a : w.o->units) if (a.team == w.o->me && a.hp < health[a.kind] && a.id != u->id && distance(a.pos, u->pos) <= 2) heal = true;
            if (heal && nearestEnemyUnitPos(w, u->pos, 2) < 0) { c.hold(u->id); continue; }
        }

        if (k == Scout) {
            if (nearestEnemyUnitPos(w, u->pos, 2) >= 0) {
                int bn = -1, bs = -1;
                for (int n : neighbors(u->pos)) if (w.pass[n] && !w.occ[n]) {
                    int s = 999; for (auto e : w.enemies) s = std::min(s, distance(n, e->pos));
                    if (s > bs) { bs = s; bn = n; }
                }
                if (bn >= 0) { w.reservedDest[bn] = 1; c.step(u->id, bn); continue; }
            }
            int exG = -1, exD = 9999;
            if (rNow < 150) for (auto& kv : oreMap) if (kv.second.owner == -2) {
                int d = distance(u->pos, kv.first); if (d > 2 && d < exD) { exD = d; exG = kv.first; }
            }
            if (exG < 0) exG = attackBase >= 0 ? stepTowardTile(w, attackBase, u->pos, 8) : rallyPos;
            if (exG >= 0) {
                int sn = flowStepToward(w, u, exG, exG == rallyPos ? fRally : -1);
                if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; }
            }
            c.hold(u->id); continue;
        }

        // Attack from current position with shared group focus target.
        const Unit* tu = bestUnitTarget(w, u);
        const Building* tb = bestBldgTarget(w, u);
        int nfD = 999; for (auto e : w.enemies) nfD = std::min(nfD, distance(u->pos, e->pos));
        if (k != Medic && canFire && setUp) {
            bool siege = (k == Sapper || k == Ballista || k == Trebuchet);
            if (focusUnit && k != Trebuchet && k != Ballista) {
                int df = distance(u->pos, focusUnit->pos);
                if (df <= myRng && df > 0 && !(k != Sapper && siege)) { c.attack(u->id, focusId); continue; }
            }
            if (tu && (!siege || nfD <= 2)) { c.attack(u->id, tu->id); continue; }
            if (tb && (siege || nfD > 5 || waveActive)) { c.attack(u->id, tb->id); continue; }
            if (tu) { c.attack(u->id, tu->id); continue; }
        }

        // Mechanical positioning.
        if (k == Ballista || k == Trebuchet) {
            const Building* sb = bestSiegeBuilding(w, u, 30);
            int sGoal = sb ? sb->pos : armyGoal;
            int r = w.effRange(k);
            int dG = sGoal >= 0 ? distance(u->pos, sGoal) : 99;
            if (sGoal >= 0 && dG <= r && dG >= (k == Trebuchet ? 4 : 1)) { c.hold(u->id); continue; }
            if (sGoal >= 0) {
                int sn = flowStepToward(w, u, sGoal, sGoal == armyGoal ? fGoal : -1);
                if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; }
            }
            c.hold(u->id); continue;
        }

        // Knight/Rider mobile strike.
        if (canFire && (k == Knight || k == Rider)) {
            int targetId = -1, firstP = -1, secondP = -1, bestTSc = -1000000;
            for (int n1 : neighbors(u->pos)) {
                if (!w.pass[n1] || w.occ[n1]) continue;
                for (auto e : w.enemies) {
                    int d1 = distance(n1, e->pos);
                    if (!((k == Rider) ? (d1 <= myRng && d1 >= 1) : (d1 == 1))) continue;
                    int sc = estimateDamage(k, e->kind, false, w.o->mask) * 10 - e->hp + 50;
                    if (sc > bestTSc) { bestTSc = sc; targetId = e->id; firstP = n1; secondP = -1; }
                }
                if (k == Knight && !w.stopTile[n1]) {
                    for (int n2 : neighbors(n1)) {
                        if (!w.pass[n2] || w.occ[n2]) continue;
                        for (auto e : w.enemies) if (distance(n2, e->pos) == 1) {
                            int sc = estimateDamage(k, e->kind, false, w.o->mask) * 10 - e->hp + 80;
                            if (sc > bestTSc) { bestTSc = sc; targetId = e->id; firstP = n1; secondP = n2; }
                        }
                    }
                }
            }
            if (targetId >= 0) {
                w.reservedDest[firstP] = 1;
                if (secondP >= 0) c.step_attack(u->id, firstP, targetId, secondP);
                else c.step_attack(u->id, firstP, targetId, -1);
                continue;
            }
        }

        // Shrine zone discipline: stay inside radius 2 to capture.
        if (goalIsShrine && armyGoal >= 0) {
            int dSh = distance(u->pos, armyGoal);
            if (dSh <= 2) {
                const Unit* foe = bestLocalFoe(w, u, 4, armyGoal, 4);
                if (foe && k != Medic) {
                    int sn = strictStepToward(w, u, foe->pos, armyGoal, 2);
                    if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; }
                }
                c.hold(u->id); continue;
            }
        }

        // Tight defense around rally/home when enemies are close: engage with a leash to home/rally.
        if (!waveActive && (homeThreats > 0 || goalIsShrine == false)) {
            int leashCenter = closeHomeThreats > 0 && baseAnchor >= 0 ? baseAnchor : rallyPos;
            int leashRad = closeHomeThreats > 0 ? 11 : 8;
            const Unit* foe = (focusUnit && distance(u->pos, focusUnit->pos) <= 9 && distance(focusUnit->pos, leashCenter) <= leashRad + 3) ? focusUnit : bestLocalFoe(w, u, 7, leashCenter, leashRad);
            if (foe && k != Medic) {
                int sn = strictStepToward(w, u, foe->pos);
                if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; }
            }
            // When safe and goal is rallyPos, hold formation near rally without dancing.
            if (!goalIsShrine && distance(u->pos, rallyPos) <= 4 && homeThreats == 0) { c.hold(u->id); continue; }
        }

        if (goalPosCheck(armyGoal)) {
            int sn = flowStepToward(w, u, armyGoal, fGoal);
            if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; }
        }
        c.hold(u->id);
    }

    for (auto b : w.ownB) {
        if (b->left != 0 || b->ready > 0) continue;
        if (b->kind == Tower || b->kind == Castle || (b->kind == Base && w.o->age >= 2)) {
            int r = w.effRange(b->kind);
            const Unit* best = nullptr; int bestScore = -100000;
            for (auto e : w.enemies) {
                int d = distance(b->pos, e->pos);
                if (d > r || d < 1) continue;
                int sc = 1000 - e->hp * 2 + estimateDamage(b->kind, e->kind, false, w.o->mask) * 5;
                if (e->kind == Sapper || e->kind == Knight || e->kind == Trebuchet || e->kind == Ballista) sc += 150;
                if (sc > bestScore) { bestScore = sc; best = e; }
            }
            if (best) c.attack(b->id, best->id);
        }
    }
}

} // namespace

namespace {

void macroV10(World& w, arena::Commands& c) {
    EconomyStats es; es.count(w);
    int baseAnchor = w.mainBase >= 0 ? w.mainBase : (w.ownB.empty() ? -1 : w.ownB[0]->pos);
    if (baseAnchor < 0) return;
    int rNow = w.o->round;
    static int earlySpent = 0;
    static int cdB = 0, cdC = 0, cdA = 0, cdT = 0;
    if (rNow <= 1) { earlySpent = 0; cdB = cdC = cdA = cdT = 0; }

    if (es.barracks + es.barracksBuilding == 0) {
        int p = findBuildingSpot(w, Barracks, baseAnchor, 4, 11, 6);
        if (p >= 0 && addBuild(w, c, Barracks, p, -1)) es.barracksBuilding++;
        else cdB = rNow + 10;
    }

    std::vector<int> freeOres;
    if (cdC <= rNow) {
        std::vector<std::pair<int,int>> cands;
        for (auto& kv : oreMap) {
            if (kv.second.owner != -1 || w.oreReserved(kv.first)) continue;
            bool ownHere = false;
            for (auto b : w.ownB) if (b->kind == Collector && b->ore == kv.first) ownHere = true;
            if (ownHere) continue;
            int nearB = 999;
            for (auto b : w.ownB) if (b->left == 0 && extends(b->kind)) nearB = std::min(nearB, distance(b->pos, kv.first));
            if (nearB > 14) continue;
            cands.push_back({nearB * 4, kv.first});
        }
        std::sort(cands.begin(), cands.end());
        for (size_t i = 0; i < cands.size() && i < 12; ++i)
            if (findCollectorSpot(w, cands[i].second) >= 0) freeOres.push_back(cands[i].second);
    }
    auto placeCol = [&]() {
        for (int opos : freeOres) {
            int p = findCollectorSpot(w, opos);
            if (p >= 0 && addBuild(w, c, Collector, p, opos)) return true;
        }
        cdC = rNow + 30; return false;
    };
    if (w.o->age == 1 && w.o->upgrade == 0 && es.collector + es.collectorBuilding == 0 && w.simMoney >= 70 && !freeOres.empty()) {
        if (placeCol()) es.collectorBuilding++;
    }

    int fieldN = 0;
    for (auto& u : w.o->units) if (u.team == w.o->me && u.kind != Scout) fieldN++;
    int totalCols = es.collector + es.collectorBuilding;
    int activeCols = es.activeCollectors;

    // Strict milestone lock (proven fast age2 at ~R70).
    bool rushOpen = false;
    int mLock = 0, mKind = -1;
    if (w.o->age == 1 && w.o->upgrade == 0 && es.barracks + es.barracksBuilding >= 1 && !rushOpen) { mLock = 280; mKind = 1; }
    else if (w.o->age >= 2 && es.castle + es.castleBuilding == 0 && es.barracks >= 2 && (fieldN >= 14 || rNow >= 95)) { mLock = prices[Castle]; mKind = 2; }
    else if (w.o->age == 2 && w.o->upgrade == 0 && es.castle >= 1 && (fieldN >= 24 || rNow >= 175)) { mLock = 520; mKind = 3; }
    else if (w.o->age >= 3 && es.academy >= 1 && w.o->research < 0 && !(w.o->mask & (1 << Powder))) { mLock = tech_price(Powder); mKind = 4; }
    else if (w.o->age >= 3 && es.academy >= 1 && w.o->research < 0 && !(w.o->mask & (1 << Mining)) && activeCols >= 3) { mLock = tech_price(Mining); mKind = 6; }
    else if (w.o->age >= 3 && es.academy >= 1 && w.o->research < 0 && !(w.o->mask & (1 << Veterans)) && rNow < 550) { mLock = tech_price(Veterans); mKind = 5; }

    if (mKind == 1 && w.simMoney >= 280) { c.upgrade(); w.simMoney -= 280; mLock = 0; mKind = -1; }
    else if (mKind == 3 && w.simMoney >= 520) { c.upgrade(); w.simMoney -= 520; mLock = 0; mKind = -1; }
    else if ((mKind == 4 || mKind == 5 || mKind == 6) && w.o->research < 0) {
        int tech = mKind == 4 ? Powder : (mKind == 6 ? Mining : Veterans);
        if (w.simMoney >= tech_price(tech)) { c.research(tech); w.simMoney -= tech_price(tech); mLock = 0; mKind = -1; }
    }
    if (mKind == 2 && w.simMoney >= prices[Castle]) {
        int p = findBuildingSpot(w, Castle, baseAnchor, 3, 11, 6);
        if (p >= 0 && addBuild(w, c, Castle, p, -1)) { es.castleBuilding++; mLock = 0; mKind = -1; }
        else { mLock = 0; mKind = -1; }
    }

    // Infrastructure next item.
    int barrTarget = (w.o->age == 1) ? (rushOpen || w.o->upgrade > 0 ? 2 : 1) : (w.o->age == 2 ? 3 : 4);
    if (w.o->pop >= w.o->cap - 5 && es.barracks < 5 && w.o->age >= 2) barrTarget = std::max(barrTarget, es.barracks + 1);
    int colTarget = (w.o->age == 1 && w.o->upgrade == 0) ? 1 : (w.o->age == 1 ? 3 : (w.o->age == 2 ? 4 : 5));

    auto nextInfra = [&]() -> int {
        if (es.barracks + es.barracksBuilding < barrTarget && es.barracks >= 1 && cdB <= rNow) return Barracks;
        if (w.o->age >= 3 && es.academy == 0 && cdA <= rNow) return Academy;
        if (activeCols + es.collectorBuilding < colTarget && es.collectorBuilding == 0 && !freeOres.empty() && cdC <= rNow) return Collector;
        if (w.o->age >= 2 && es.tower < 2 && cdT <= rNow) return Tower;
        return -1;
    };
    int iKind = nextInfra();
    int iLock = (iKind >= 0) ? prices[iKind] : 0;
    if (iKind >= 0 && w.simMoney - prices[iKind] >= mLock) {
        if (iKind == Collector) { if (placeCol()) { iKind = -1; iLock = 0; } }
        else {
            int p = findBuildingSpot(w, iKind, baseAnchor, 4, 13, 7);
            if (p >= 0 && addBuild(w, c, iKind, p, -1)) { iKind = -1; iLock = 0; if (p >= 0 && iKind == -1) {} }
            else {
                if (iKind == Barracks) cdB = rNow + 20;
                else if (iKind == Academy) cdA = rNow + 20;
                else if (iKind == Tower) cdT = rNow + 20;
            }
        }
    }
    // Compute remaining infra reserve after possible placement.
    iKind = nextInfra();
    iLock = (iKind >= 0) ? prices[iKind] : 0;
    int lockFloor = std::max(mLock, iLock);

    if (w.o->age >= 2 && es.castle + es.castleBuilding < 3 && w.simMoney >= 260 + lockFloor + 350) {
        int p = findBuildingSpot(w, Castle, baseAnchor, 5, 13, 8);
        if (p >= 0) addBuild(w, c, Castle, p, -1);
    }

    for (auto b : w.ownB) {
        if (b->left != 0 || (b->kind != Barracks && b->kind != Castle)) continue;
        int q = b->queue;
        for (int add = 0; add < 5 && q < 5; ++add) {
            if (w.simPop >= w.o->cap) break;
            int k = chooseTrainKind(w, b);
            if (k < 0) break;
            int cost = prices[k];
            bool earlyOk = (w.o->age == 1 && mKind == 1 && earlySpent < 85 && (k == Spear || k == Shield || k == Archer) && w.simMoney >= cost);
            if (!earlyOk && w.simMoney - cost < lockFloor) break;
            if (w.simMoney < cost || w.simPop + weight(k) > w.o->cap) break;
            c.train(b->id, k);
            w.simMoney -= cost; w.simPop += weight(k); q++;
            if (earlyOk) earlySpent += cost;
        }
    }
}

void microV10(World& w, arena::Commands& c) {
    int rNow = w.o->round;
    static bool wave = false;
    if (rNow <= 1) wave = false;
    int baseAnchor = w.mainBase >= 0 ? w.mainBase : (w.ownB.empty() ? -1 : w.ownB[0]->pos);

    int attackBase = -1, bestBD = 99999;
    for (size_t i = 0; i < w.o->bases.size() && i < w.o->alive.size(); ++i) {
        if ((int)i == w.o->me || !w.o->alive[i]) continue;
        int d = distance(w.o->bases[i], baseAnchor);
        if (d < bestBD) { bestBD = d; attackBase = w.o->bases[i]; }
    }

    int homeThreats = 0, closeHomeThreats = 0, tx = 0, ty = 0, tn = 0;
    for (auto e : w.enemies) {
        if (e->kind == Scout || baseAnchor < 0) continue;
        int d = distance(e->pos, baseAnchor);
        if (d <= 15) { homeThreats++; tx += e->pos % 50; ty += e->pos / 50; tn++; }
        if (d <= 11) closeHomeThreats++;
    }
    int threatCenter = baseAnchor;
    if (tn > 0) {
        int cp = (ty / tn) * 50 + (tx / tn);
        if (valid(cp)) threatCenter = nearestPassable(w, cp);
    }

    int fieldN = 0;
    for (int id : w.ownUnits) { auto u = w.findUnit(id); if (u && u->kind != Scout) fieldN++; }

    // Wave logic: defend/mass near home until strong, then strike enemy base directly.
    if (!wave && fieldN >= 20 && closeHomeThreats <= 2 && attackBase >= 0) wave = true;
    if (wave && (fieldN <= 9 || closeHomeThreats >= 5)) wave = false;

    int rallyPos = baseAnchor;
    if (baseAnchor >= 0 && attackBase >= 0) rallyPos = nearestPassable(w, stepTowardTile(w, baseAnchor, attackBase, 5));

    int goalPos = rallyPos;
    bool pushBase = false, defHome = false;
    if (homeThreats >= 3) { goalPos = threatCenter; defHome = true; }
    else if (wave) { goalPos = attackBase; pushBase = true; }
    else { goalPos = rallyPos; }

    // Shrine opportunity: if we are in wave and passing, ignore shrines; if idle rally and an uncontested shrine is right next to rally, step on it.
    if (!pushBase && !defHome) {
        for (auto& s : w.o->sites) {
            if (s.owner != w.o->me && enemyUnitCountNear(w, s.pos, 4) == 0 && distance(s.pos, rallyPos) <= 5) { goalPos = s.pos; break; }
        }
    }

    int fGoal = goalPos >= 0 ? w.getFlow(goalPos) : -1;

    // Shared focus target for the group (enemy near goal or home threat with low hp & many attackers).
    int focusId = -1, bestFocSc = -1000000;
    const Unit* focusUnit = nullptr;
    for (auto e : w.enemies) {
        int dG = distance(e->pos, goalPos);
        if (dG > 12 && !defHome) continue;
        int sc = -e->hp - dG * 10;
        for (int id : w.ownUnits) { auto u = w.findUnit(id); if (u && distance(u->pos, e->pos) <= w.effRange(u->kind) + 1) sc += 60; }
        if (sc > bestFocSc) { bestFocSc = sc; focusId = e->id; focusUnit = e; }
    }

    for (int uid : w.ownUnits) {
        const Unit* u = w.findUnit(uid);
        if (!u || !valid(u->pos)) continue;
        int k = u->kind;
        int myRng = w.effRange(k);
        bool canFire = (k == Gunner || k == Trebuchet) ? (u->ready == 0) : true;
        int needStat = (k == Trebuchet) ? 2 : (k == Ballista ? 1 : 0);
        bool setUp = (u->stationary >= needStat);

        if (k == Medic) {
            bool heal = false;
            for (auto& a : w.o->units) if (a.team == w.o->me && a.hp < health[a.kind] && a.id != u->id && distance(a.pos, u->pos) <= 2) heal = true;
            if (heal && nearestEnemyUnitPos(w, u->pos, 2) < 0) { c.hold(u->id); continue; }
        }
        if (k == Scout) {
            if (nearestEnemyUnitPos(w, u->pos, 2) >= 0) {
                int bn = -1, bs = -1;
                for (int n : neighbors(u->pos)) if (w.pass[n] && !w.occ[n]) {
                    int s = 999; for (auto e : w.enemies) s = std::min(s, distance(n, e->pos));
                    if (s > bs) { bs = s; bn = n; }
                }
                if (bn >= 0) { w.reservedDest[bn] = 1; c.step(u->id, bn); continue; }
            }
            int exG = attackBase >= 0 ? stepTowardTile(w, attackBase, u->pos, 8) : goalPos;
            if (exG >= 0) { int sn = strictStepToward(w, u, exG); if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; } }
            c.hold(u->id); continue;
        }

        // Attack: focus group target when in range, else best unit, else building.
        const Unit* tu = bestUnitTarget(w, u);
        const Building* tb = bestBldgTarget(w, u);
        int nfD = 999; for (auto e : w.enemies) nfD = std::min(nfD, distance(u->pos, e->pos));
        if (k != Medic && canFire && setUp) {
            bool siege = (k == Sapper || k == Ballista || k == Trebuchet);
            if (focusUnit && (k != Trebuchet) && !siege) {
                int df = distance(u->pos, focusUnit->pos);
                if (df <= myRng && df > 0) { c.attack(u->id, focusId); continue; }
            }
            if (tu && (!siege || nfD <= 2)) { c.attack(u->id, tu->id); continue; }
            if (tb && (siege || !tu || pushBase)) { c.attack(u->id, tb->id); continue; }
            if (tu) { c.attack(u->id, tu->id); continue; }
        }

        // Siege advance/stop.
        if (k == Ballista || k == Trebuchet) {
            int sG = pushBase ? attackBase : (goalPos >= 0 ? goalPos : rallyPos);
            const Building* sb = bestSiegeBuilding(w, u, 30);
            if (sb && pushBase) sG = sb->pos;
            int dG = distance(u->pos, sG);
            if (sG >= 0 && dG <= w.effRange(k) && dG >= (k == Trebuchet ? 4 : 1)) { c.hold(u->id); continue; }
            if (sG >= 0) { int sn = flowStepToward(w, u, sG, sG == goalPos ? fGoal : w.getFlow(sG)); if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; } }
            c.hold(u->id); continue;
        }

        // Mobile Knight/Rider strike.
        if (canFire && (k == Knight || k == Rider)) {
            int targetId = -1, firstP = -1, secondP = -1, bestTSc = -1000000;
            for (int n1 : neighbors(u->pos)) {
                if (!w.pass[n1] || w.occ[n1]) continue;
                for (auto e : w.enemies) {
                    int d1 = distance(n1, e->pos);
                    if (!((k == Rider) ? (d1 <= myRng && d1 >= 1) : (d1 == 1))) continue;
                    int sc = estimateDamage(k, e->kind, false, w.o->mask) * 10 - e->hp + 50;
                    if (sc > bestTSc) { bestTSc = sc; targetId = e->id; firstP = n1; secondP = -1; }
                }
                if (k == Knight && !w.stopTile[n1]) {
                    for (int n2 : neighbors(n1)) {
                        if (!w.pass[n2] || w.occ[n2]) continue;
                        for (auto e : w.enemies) if (distance(n2, e->pos) == 1) {
                            int sc = estimateDamage(k, e->kind, false, w.o->mask) * 10 - e->hp + 80;
                            if (sc > bestTSc) { bestTSc = sc; targetId = e->id; firstP = n1; secondP = n2; }
                        }
                    }
                }
            }
            if (targetId >= 0) {
                w.reservedDest[firstP] = 1;
                if (secondP >= 0) c.step_attack(u->id, firstP, targetId, secondP);
                else c.step_attack(u->id, firstP, targetId, -1);
                continue;
            }
        }

        // Pursue focus/nearby enemy with sticky closeness, restricted to leashes.
        int leashCenter = goalPos;
        int leashRad = pushBase ? 999 : (defHome ? 14 : 8);
        const Unit* purs = nullptr;
        if (focusUnit && distance(u->pos, focusUnit->pos) <= (pushBase ? 7 : 8) && (leashCenter < 0 || distance(focusUnit->pos, leashCenter) <= leashRad)) purs = focusUnit;
        if (!purs) purs = bestLocalFoe(w, u, pushBase ? 6 : 5, leashCenter, leashRad);
        if (purs && k != Medic) {
            // Keep inside shrine zone if goal is small shrine tile and we're already within 2? (skip for base push)
            int sn = strictStepToward(w, u, purs->pos);
            if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; }
        }

        // Move to shared goal via flow without dancing.
        if (goalPos >= 0) {
            int dG = distance(u->pos, goalPos);
            if (!pushBase && !defHome && dG <= 3) { c.hold(u->id); continue; }
            int sn = flowStepToward(w, u, goalPos, fGoal);
            if (sn >= 0) { w.reservedDest[sn] = 1; c.step(u->id, sn); continue; }
        }
        c.hold(u->id);
    }

    for (auto b : w.ownB) {
        if (b->left != 0 || b->ready > 0) continue;
        if (b->kind == Tower || b->kind == Castle || (b->kind == Base && w.o->age >= 2)) {
            int r = w.effRange(b->kind);
            const Unit* best = nullptr; int bestScore = -100000;
            for (auto e : w.enemies) {
                int d = distance(b->pos, e->pos);
                if (d > r || d < 1) continue;
                int sc = 1000 - e->hp * 2 + estimateDamage(b->kind, e->kind, false, w.o->mask) * 5;
                if (e->kind == Sapper || e->kind == Knight || e->kind == Trebuchet || e->kind == Ballista) sc += 150;
                if (sc > bestScore) { bestScore = sc; best = e; }
            }
            if (best) c.attack(b->id, best->id);
        }
    }
}

} // namespace

namespace {

static int bfsFlow[64][2500];
static int bfsGoal[64];
static int bfsN = 0;
static bool bfsBuilt[64];
static std::queue<int> bfsQ;

int getBfs(World& w, int goal) {
    if (!valid(goal)) return -1;
    for (int i = 0; i < bfsN; ++i) if (bfsGoal[i] == goal) return i;
    if (bfsN >= 48 || w.o->elapsed_us() > 1800) return -1;
    int idx = bfsN++;
    bfsGoal[idx] = goal;
    int* dist = bfsFlow[idx];
    for (int i = 0; i < 2500; ++i) dist[i] = 1000000;
    while (!bfsQ.empty()) bfsQ.pop();
    // Seed passable cells around goal (outside base/building footprints).
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int sp = (goal / 50 + dy) * 50 + (goal % 50 + dx);
            if (!valid(sp) || distance(sp, goal) > 2 || !w.pass[sp]) continue;
            int sd = distance(sp, goal);
            if (sd < dist[sp]) { dist[sp] = sd; bfsQ.push(sp); }
        }
    }
    if (w.pass[goal] && dist[goal] > 0) { dist[goal] = 0; bfsQ.push(goal); }
    while (!bfsQ.empty()) {
        int p = bfsQ.front(); bfsQ.pop();
        int nd = dist[p] + 1;
        for (int n : neighbors(p)) {
            if (!w.pass[n]) continue;
            if (dist[n] > nd) { dist[n] = nd; bfsQ.push(n); }
        }
    }
    bfsBuilt[idx] = true;
    return idx;
}

struct TLock { int id = -1, until = 0; };
static std::unordered_map<int, TLock> tLocks;
bool closeToHomeSafe(int homeThreats) { return homeThreats <= 3; }

void microBFS(World& w, arena::Commands& c) {
    int rNow = w.o->round;
    bfsN = 0;
    if (rNow <= 1) tLocks.clear();

    int baseAnchor = w.mainBase >= 0 ? w.mainBase : (w.ownB.empty() ? -1 : w.ownB[0]->pos);
    bool isFFA = ((int)w.o->alive.size() >= 4);

    int homeThreats = 0, tx = 0, ty = 0;
    for (auto e : w.enemies) {
        if (e->kind == Scout || baseAnchor < 0) continue;
        if (distance(e->pos, baseAnchor) <= 14) { homeThreats++; tx += e->pos % 50; ty += e->pos / 50; }
    }
    int homeGoal = baseAnchor;
    if (homeThreats > 0 && valid((ty / homeThreats) * 50 + (tx / homeThreats))) homeGoal = nearestPassable(w, (ty / homeThreats) * 50 + (tx / homeThreats));

    int attackBase = -1, bestBD = 99999;
    for (size_t i = 0; i < w.o->bases.size() && i < w.o->alive.size(); ++i) {
        if ((int)i == w.o->me || !w.o->alive[i]) continue;
        int d = distance(w.o->bases[i], baseAnchor);
        if (d < bestBD) { bestBD = d; attackBase = w.o->bases[i]; }
    }

    // Strategic objective: shrines for income/wrath; push base when we have mass or shrines owned.
    int tsh[8] = {};
    for (auto& s : w.o->sites) if (s.owner >= 0 && s.owner < 8) tsh[s.owner]++;
    int mySh = tsh[w.o->me], maxOtherSh = 0;
    for (int t = 0; t < 8; ++t) if (t != w.o->me) maxOtherSh = std::max(maxOtherSh, tsh[t]);

    int fieldN = 0;
    for (int id : w.ownUnits) { auto u = w.findUnit(id); if (u && u->kind != Scout) fieldN++; }

    static int curSh = -2, curShUntil = 0;
    auto shNeed = [&](int i) {
        if (i < 0 || i >= (int)w.o->sites.size()) return false;
        auto& s = w.o->sites[i];
        return s.owner != w.o->me || enemyUnitCountNear(w, s.pos, 4) > 0;
    };
    int bestSh = -1, bestShSc = 1000000;
    for (size_t i = 0; i < w.o->sites.size(); ++i) {
        if (!shNeed((int)i)) continue;
        auto& s = w.o->sites[i];
        int d = distance(s.pos, baseAnchor);
        int en = enemyUnitCountNear(w, s.pos, 4);
        int sc = d * 3 + en * 15 - (s.owner == -1 ? 20 : 0) + (s.owner == w.o->me ? -50 : 0);
        if (sc < bestShSc) { bestShSc = sc; bestSh = (int)i; }
    }

    bool pushBaseMode = (fieldN >= 32 && mySh >= 1 && (rNow % 200 >= 90));
    int goalPos = -1, goalShIdx = -1;
    bool goalShrine = false, defMode = false;
    if (homeThreats >= 5 && baseAnchor >= 0) { goalPos = homeGoal; defMode = true; }
    else if (pushBaseMode && attackBase >= 0 && maxOtherSh == 0) { goalPos = attackBase; }
    else if (bestSh >= 0) {
        bool overmatched = (curSh >= 0 && curSh < (int)w.o->sites.size() && bestSh != curSh && enemyUnitCountNear(w, w.o->sites[curSh].pos, 4) > std::max(8, fieldN));
        if (bestSh == curSh || !shNeed(curSh) || rNow >= curShUntil || overmatched) { curSh = bestSh; curShUntil = rNow + 40; }
        int useIdx = shNeed(curSh) ? curSh : bestSh;
        goalPos = w.o->sites[useIdx].pos; goalShrine = true; goalShIdx = useIdx;
    } else { goalPos = attackBase; }

    int fGoal = goalPos >= 0 ? getBfs(w, goalPos) : -1;

    for (int uid : w.ownUnits) {
        if (w.o->elapsed_us() > 4500) { c.hold(uid); continue; }
        const Unit* u = w.findUnit(uid);
        if (!u || !valid(u->pos)) continue;
        int k = u->kind;
        int myRng = w.effRange(k);
        bool canFire = (k == Gunner || k == Trebuchet) ? (u->ready == 0) : true;
        int needStat = (k == Trebuchet) ? 2 : (k == Ballista ? 1 : 0);
        bool setUp = (u->stationary >= needStat);

        if (k == Medic) {
            bool heal = false;
            for (auto& a : w.o->units) if (a.team == w.o->me && a.hp < health[a.kind] && a.id != u->id && distance(a.pos, u->pos) <= 2) heal = true;
            if (heal && nearestEnemyUnitPos(w, u->pos, 3) < 0) { c.hold(u->id); continue; }
        }

        if (k == Scout) {
            if (nearestEnemyUnitPos(w, u->pos, 2) >= 0) {
                int bn = -1, bs = -1;
                for (int n : neighbors(u->pos)) if (w.pass[n] && !w.occ[n]) {
                    int s = 999; for (auto e : w.enemies) s = std::min(s, distance(n, e->pos));
                    if (s > bs) { bs = s; bn = n; }
                }
                if (bn >= 0) { w.reservedDest[bn] = 1; c.step(u->id, bn); continue; }
            }
            int exG = -1, exD = 9999;
            if (rNow < 150) for (auto& kv : oreMap) if (kv.second.owner == -2) { int d = distance(u->pos, kv.first); if (d > 2 && d < exD) { exD = d; exG = kv.first; } }
            if (exG < 0) exG = attackBase >= 0 ? stepTowardTile(w, attackBase, u->pos, 7) : goalPos;
            if (exG >= 0) {
                int fi = getBfs(w, exG);
                int bn = -1, bf = 1000000;
                for (int n : neighbors(u->pos)) if (w.pass[n] && !w.occ[n] && !w.reservedDest[n]) {
                    int f = (fi >= 0) ? bfsFlow[fi][n] : distance(n, exG);
                    if (f < bf) { bf = f; bn = n; }
                }
                if (bn >= 0) { w.reservedDest[bn] = 1; c.step(u->id, bn); continue; }
            }
            c.hold(u->id); continue;
        }

        // 1. Attack from current tile (stand and shoot).
        const Unit* tu = bestUnitTarget(w, u);
        const Building* tb = bestBldgTarget(w, u);
        if (k != Medic && canFire && setUp) {
            bool siege = (k == Sapper || k == Ballista || k == Trebuchet);
            if (tu && (!siege || !tb || tb->kind != Base)) {
                if (!siege || tu->kind != Scout) { c.attack(u->id, tu->id); continue; }
            }
            if (tb && (siege || !tu)) { c.attack(u->id, tb->id); continue; }
            if (tu) { c.attack(u->id, tu->id); continue; }
            if (tb) { c.attack(u->id, tb->id); continue; }
        }

        // 2. Knight/Rider mobile attack if it gets us a strike now.
        if (canFire && (k == Knight || k == Rider)) {
            int targetId = -1, firstP = -1, secondP = -1, bestTSc = -1000000;
            for (int n1 : neighbors(u->pos)) {
                if (!w.pass[n1] || w.occ[n1]) continue;
                for (auto e : w.enemies) {
                    int d1 = distance(n1, e->pos);
                    if (!((k == Rider) ? (d1 <= myRng && d1 >= 1) : (d1 == 1))) continue;
                    int sc = estimateDamage(k, e->kind, false, w.o->mask) * 10 - e->hp + 50;
                    if (sc > bestTSc) { bestTSc = sc; targetId = e->id; firstP = n1; secondP = -1; }
                }
                if (k == Knight && !w.stopTile[n1]) {
                    for (int n2 : neighbors(n1)) {
                        if (!w.pass[n2] || w.occ[n2]) continue;
                        for (auto e : w.enemies) if (distance(n2, e->pos) == 1) {
                            int sc = estimateDamage(k, e->kind, false, w.o->mask) * 10 - e->hp + 80;
                            if (sc > bestTSc) { bestTSc = sc; targetId = e->id; firstP = n1; secondP = n2; }
                        }
                    }
                }
            }
            if (targetId >= 0) {
                w.reservedDest[firstP] = 1;
                if (secondP >= 0) c.step_attack(u->id, firstP, targetId, secondP);
                else c.step_attack(u->id, firstP, targetId, -1);
                continue;
            }
        }

        // 3. Siege behavior: bombard from range, set up when in range.
        if (k == Ballista || k == Trebuchet) {
            const Building* sb = bestSiegeBuilding(w, u, 35);
            int sG = sb ? sb->pos : goalPos;
            int dG = sG >= 0 ? distance(u->pos, sG) : 99;
            int r = w.effRange(k);
            if (sG >= 0 && dG <= r && dG >= (k == Trebuchet ? 4 : 1)) { c.hold(u->id); continue; }
            if (sG >= 0) {
                int fi = getBfs(w, sG);
                int bn = -1, bf = 1000000;
                for (int n : neighbors(u->pos)) if (w.pass[n] && !w.occ[n] && !w.reservedDest[n]) {
                    int f = fi >= 0 ? bfsFlow[fi][n] : distance(n, sG);
                    if (f < bf) { bf = f; bn = n; }
                }
                if (bn >= 0) { w.reservedDest[bn] = 1; c.step(u->id, bn); continue; }
            }
            c.hold(u->id); continue;
        }

        // 4. Pursuit of nearest/sticky enemy using BFS path around obstacles (never stall holding out of range).
        TLock& lk = tLocks[uid];
        const Unit* purs = nullptr;
        if (lk.id >= 0 && rNow < lk.until) for (auto e : w.enemies) if (e->id == lk.id && distance(e->pos, u->pos) <= 13) purs = e;
        if (!purs) {
            int bestSc = -1000000;
            for (auto e : w.enemies) {
                int d = distance(u->pos, e->pos);
                if (d > 11) continue;
                int sc = -d * 100 + estimateDamage(k, e->kind, false, w.o->mask) * 5;
                if (sc > bestSc) { bestSc = sc; purs = e; }
            }
            if (purs) { lk.id = purs->id; lk.until = rNow + 10; } else lk.id = -1;
        }

        // Shrine zone: if inside zone and no enemy inside immediate zone, stay to capture.
        if (goalShrine && goalPos >= 0) {
            int dSh = distance(u->pos, goalPos);
            if (dSh <= 2) {
                if (!purs || distance(purs->pos, goalPos) > 4) { c.hold(u->id); continue; }
                // Step only within radius 2 toward purs.
                int bn = -1, bd = 99;
                for (int n : neighbors(u->pos)) {
                    if (!w.pass[n] || w.occ[n] || w.reservedDest[n] || distance(n, goalPos) > 2) continue;
                    int dp = distance(n, purs->pos);
                    if (dp < bd) { bd = dp; bn = n; }
                }
                if (bn >= 0) { w.reservedDest[bn] = 1; c.step(u->id, bn); continue; }
                c.hold(u->id); continue;
            }
        }

        int moveTarget = purs ? purs->pos : goalPos;
        if (goalShrine && goalPos >= 0 && distance(u->pos, goalPos) <= 9) {
            // Near target shrine: don't get baited away by skirmishers; enter capture zone and fight there.
            if (purs && distance(u->pos, purs->pos) > 4) moveTarget = goalPos;
        }
        if (moveTarget >= 0) {
            int fi = (purs && moveTarget == goalPos) ? fGoal : getBfs(w, moveTarget);
            int bn = -1, bScore = 100000000;
            for (int n : neighbors(u->pos)) {
                if (!w.pass[n] || w.occ[n] || w.reservedDest[n]) continue;
                int f = (fi >= 0) ? bfsFlow[fi][n] : distance(n, moveTarget);
                if (f >= 1000000) continue;
                int sc = f * 50 + ((n * 19 + u->id * 7) % 11);
                if (sc < bScore) { bScore = sc; bn = n; }
            }
            if (bn >= 0) { w.reservedDest[bn] = 1; c.step(u->id, bn); continue; }
        }
        c.hold(u->id);
    }

    for (auto b : w.ownB) {
        if (b->left != 0 || b->ready > 0) continue;
        if (b->kind == Tower || b->kind == Castle || (b->kind == Base && w.o->age >= 2)) {
            int r = w.effRange(b->kind);
            const Unit* best = nullptr; int bestScore = -100000;
            for (auto e : w.enemies) {
                int d = distance(b->pos, e->pos);
                if (d > r || d < 1) continue;
                int sc = 1000 - e->hp * 2 + estimateDamage(b->kind, e->kind, false, w.o->mask) * 5;
                if (sc > bestScore) { bestScore = sc; best = e; }
            }
            if (best) c.attack(b->id, best->id);
        }
    }
}

} // namespace

void act(const arena::Obs& o, arena::Commands& c) {
    if (o.round <= 1) {
        oreMap.clear();
        for (int p = 0; p < 2500; ++p) {
            if (o.tiles[p] == '$' || o.tiles[p] == '*') {
                OreInfo oi; oi.pos = p; oi.left = 800; oi.owner = -2;
                oreMap[p] = oi;
            }
        }
    }
    World w;
    w.init(o);
    updateMemory(w);
    macroV10(w, c);
    if ((int)c.orders.size() < 460) microBFS(w, c);
}
