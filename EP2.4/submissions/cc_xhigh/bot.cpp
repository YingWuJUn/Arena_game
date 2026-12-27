#include "arena_sdk.hpp"
#include <vector>
#include <array>
#include <queue>
#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

using namespace arena;

namespace {

struct KnownBld { int id, team, pos, kind, hp, lastRound; };

struct StaticState {
    int lastRound = -1;
    int me = -1;
    bool initDone = false;
    std::unordered_map<int, KnownBld> enemyBlds;
    std::vector<int> scoutWaypoints;
    int waypointIdx = 0;
    int lastBaseHp = -1;
    int baseAlarmUntil = -1;
    int lastBeaconRound = -100;
    int goalSite = -1;
    std::unordered_map<int, int> guardSticky;
};

StaticState S;

void resetState(const Obs& o) {
    S = StaticState();
    S.me = o.me;
    S.initDone = true;
    for (int y = 4; y < 50; y += 8) {
        for (int x = 4; x < 50; x += 8) {
            int p = y * 50 + x;
            if (walkableTerrain(o.tiles[p])) S.scoutWaypoints.push_back(p);
        }
    }
    for (auto& s : o.sites) {
        S.scoutWaypoints.push_back(s.pos);
        if (s.second >= 0) S.scoutWaypoints.push_back(s.second);
    }
}

int effRange(int kind, int mask) {
    int r = ranges[kind];
    if ((kind == Archer || kind == Rider || kind == Gunner || kind == Tower || kind == Castle) && (mask & (1 << Powder))) r++;
    return r;
}

bool isRangedKind(int k) {
    return k == Archer || k == Rider || k == Gunner || k == Ballista || k == Trebuchet;
}

void bfsSeeds(const std::vector<int>& seeds, const std::vector<uint8_t>& passable, std::array<int, 2500>& dist) {
    dist.fill(999999);
    std::queue<int> q;
    for (int s : seeds) {
        if (valid(s) && passable[s] && dist[s] != 0) { dist[s] = 0; q.push(s); }
    }
    while (!q.empty()) {
        int u = q.front(); q.pop();
        int nd = dist[u] + 1;
        for (int v : neighbors(u)) {
            if (passable[v] && dist[v] > nd) { dist[v] = nd; q.push(v); }
        }
    }
}

} // namespace

void act(const Obs& o, Commands& c) {
    if (!S.initDone || o.round <= S.lastRound || o.me != S.me) resetState(o);
    S.lastRound = o.round;

    std::unordered_set<int> seenEB;
    for (auto& b : o.buildings) {
        if (b.team != o.me && b.hp > 0) {
            S.enemyBlds[b.id] = {b.id, b.team, b.pos, b.kind, b.hp, o.round};
            seenEB.insert(b.id);
        }
    }
    std::vector<uint8_t> vis(2500, 0);
    for (int v : o.visible) if (valid(v)) vis[v] = 1;
    for (auto it = S.enemyBlds.begin(); it != S.enemyBlds.end(); ) {
        if (!seenEB.count(it->first) && vis[it->second.pos]) it = S.enemyBlds.erase(it);
        else ++it;
    }

    std::vector<Unit> myUnits, enemyUnits;
    std::vector<Building> myBlds, enemyBldsVis;
    std::vector<uint8_t> enemyAt(2500, 0), friendAt(2500, 0);
    for (auto& u : o.units) {
        if (u.team == o.me) { myUnits.push_back(u); friendAt[u.pos] = 1; }
        else { enemyUnits.push_back(u); enemyAt[u.pos] = 1; }
    }
    int basePos = (o.me < (int)o.bases.size() ? o.bases[o.me] : -1);
    int myBaseHp = -1;
    int myCastlesDone = 0, myAcadDone = 0, myColDone = 0;
    int myBarracksTot = 0, myCastleTot = 0, myAcadTot = 0, myColTot = 0, myTowerTot = 0;
    for (auto& b : o.buildings) {
        if (b.team == o.me && b.hp > 0) {
            myBlds.push_back(b);
            if (b.kind == Base) {
                if (basePos < 0) basePos = b.pos;
                if (o.me < (int)o.bases.size() && distance(b.pos, o.bases[o.me]) == 0) { basePos = b.pos; myBaseHp = b.hp; }
                else if (myBaseHp < 0) myBaseHp = b.hp;
            }
            if (b.kind == Barracks) myBarracksTot++;
            if (b.kind == Castle) { myCastleTot++; if (!b.left) myCastlesDone++; }
            if (b.kind == Academy) { myAcadTot++; if (!b.left) myAcadDone++; }
            if (b.kind == Collector) { myColTot++; if (!b.left) myColDone++; }
            if (b.kind == Tower) myTowerTot++;
        } else if (b.team != o.me && b.hp > 0) {
            enemyBldsVis.push_back(b);
        }
    }
    if (basePos < 0 && !myBlds.empty()) basePos = myBlds[0].pos;

    if (myBaseHp >= 0) {
        if (S.lastBaseHp >= 0 && myBaseHp < S.lastBaseHp) S.baseAlarmUntil = o.round + 25;
        S.lastBaseHp = myBaseHp;
    }
    bool baseAlarm = (o.round <= S.baseAlarmUntil);

    int earlyHomeThreats = 0;
    for (auto& e : enemyUnits) {
        if (basePos >= 0 && distance(e.pos, basePos) <= 14) earlyHomeThreats++;
    }

    std::vector<uint8_t> passable(2500, 0), stopTile(2500, 0);
    for (int p = 0; p < 2500; ++p) {
        passable[p] = walkableTerrain(o.tiles[p]) ? 1 : 0;
        char t = o.tiles[p];
        stopTile[p] = (t == '~' || t == 'T') ? 1 : 0;
    }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (o.alive[i]) {
            passable[o.bases[i]] = 0;
            for (int nb : neighbors(o.bases[i])) passable[nb] = 0;
        }
    }
    for (auto& b : o.buildings) {
        if (b.hp <= 0) continue;
        if (b.kind == Wall) {
            if (b.team == o.me && !b.left) { passable[b.pos] = 1; stopTile[b.pos] = 1; }
            else passable[b.pos] = 0;
            continue;
        }
        passable[b.pos] = 0;
        if (radius(b.kind)) for (int nb : neighbors(b.pos)) passable[nb] = 0;
    }

    std::vector<Building> queuedBlds;
    std::unordered_set<int> queuedOres;
    int activeCols = 0;
    for (auto& b : myBlds) if (b.kind == Collector) {
        queuedOres.insert(b.ore);
        bool aliveOre = true;
        for (auto& om : o.ores) if (om.pos == b.ore) { if (om.left == 0) aliveOre = false; break; }
        if (aliveOre) activeCols++;
    }

    auto rawCanBuild = [&](int k, int p, int ore) -> bool {
        if (k <= Base || !o.unlocked(k) || !valid(p)) return false;
        const int r = radius(k) ? 1 : 0;
        auto land = [&](int i) { return o.tiles[i] == '.' || o.tiles[i] == '^'; };
        if (!land(p) || (r && (neighbors(p).size() != 6 || !std::all_of(neighbors(p).begin(), neighbors(p).end(), land)))) return false;
        for (auto& s : o.sites) if (distance(p, s.pos) <= 1 + r || (s.second >= 0 && distance(p, s.second) <= 1 + r)) return false;
        if (k == Collector) {
            if (!valid(ore) || distance(p, ore) != 1) return false;
            if (std::none_of(o.ores.begin(), o.ores.end(), [&](auto& m) { return m.pos == ore && m.left != 0 && m.owner < 0; })) return false;
        } else if (ore != -1) return false;
        for (auto& u : o.units) if (distance(p, u.pos) <= r) return false;
        bool inRange = false;
        for (auto& b : o.buildings) {
            if (b.hp <= 0) continue;
            int rb = radius(b.kind) ? 1 : 0;
            const int gap = distance(p, b.pos) - r - rb;
            if (gap <= (r || rb ? 1 : 0) || (k == Collector && ore == b.ore)) return false;
            if (b.team != o.me) { if (gap <= (b.kind == Wall ? 3 : 9)) return false; }
            else if (!b.left && extends(b.kind) && gap <= 5) inRange = true;
        }
        return inRange;
    };

    auto localCanBuild = [&](int k, int p, int ore) -> bool {
        if (!rawCanBuild(k, p, ore)) return false;
        if (k == Collector && queuedOres.count(ore)) return false;
        int rk = radius(k) ? 1 : 0;
        for (auto& qb : queuedBlds) {
            int rq = radius(qb.kind) ? 1 : 0;
            int gap = distance(p, qb.pos) - rk - rq;
            if (gap <= (rk || rq ? 1 : 0)) return false;
        }
        return true;
    };

    int plannedMoney = o.money;
    int plannedPop = o.pop;
    auto doBuild = [&](int k, int p, int ore = -1) -> bool {
        if (plannedMoney < prices[k]) return false;
        if (!localCanBuild(k, p, ore)) return false;
        if (!o.can_build(k, p, ore)) return false;
        c.build(k, p, ore);
        plannedMoney -= prices[k];
        Building qb{}; qb.kind = k; qb.pos = p; qb.ore = ore;
        queuedBlds.push_back(qb);
        if (k == Collector) queuedOres.insert(ore);
        return true;
    };

    auto findSpot = [&](int kind, int anchor, int dMin, int dMax) -> int {
        int bestP = -1, bestSc = -999999;
        if (anchor < 0) return -1;
        int ax = anchor % 50, ay = anchor / 50;
        int R = dMax + 2;
        for (int y = std::max(0, ay - R); y <= std::min(49, ay + R); ++y) {
            for (int x = std::max(0, ax - R - 2); x <= std::min(49, ax + R + 2); ++x) {
                int p = y * 50 + x;
                if (!valid(p)) continue;
                int d = distance(p, anchor);
                if (d < dMin || d > dMax) continue;
                if (!localCanBuild(kind, p, -1)) continue;
                int sc = -distance(p, anchor);
                if (kind == Tower && o.tiles[p] == '^') sc += 15;
                for (auto& e : enemyBldsVis) if (distance(p, e.pos) < 16) sc -= 20;
                for (auto& u : enemyUnits) if (distance(p, u.pos) < 12) sc -= 15;
                if (sc > bestSc) { bestSc = sc; bestP = p; }
            }
        }
        return bestP;
    };

    auto findSpotAnywhere = [&](int kind, int maxDistFromBase) -> int {
        int bestP = -1, bestSc = -999999;
        for (auto& b : myBlds) {
            if (!extends(b.kind) || b.left != 0) continue;
            int cx = b.pos % 50, cy = b.pos / 50;
            for (int y = std::max(0, cy - 9); y <= std::min(49, cy + 9); ++y) {
                for (int x = std::max(0, cx - 11); x <= std::min(49, cx + 11); ++x) {
                    int p = y * 50 + x;
                    if (!valid(p)) continue;
                    if (basePos >= 0 && distance(p, basePos) > maxDistFromBase) continue;
                    if (!localCanBuild(kind, p, -1)) continue;
                    int sc = -(basePos >= 0 ? distance(p, basePos) : 0) * 2 - distance(p, b.pos);
                    if (kind == Tower && o.tiles[p] == '^') sc += 20;
                    for (auto& u : enemyUnits) if (distance(p, u.pos) < 12) sc -= 15;
                    if (sc > bestSc) { bestSc = sc; bestP = p; }
                }
            }
        }
        return bestP;
    };

    auto buildCollectorDirect = [&](int maxOreDist) -> bool {
        int bestOre = -1, bestSpot = -1, bestSc = -999999;
        for (auto& om : o.ores) {
            int op = om.pos;
            if (om.left == 0 || (om.owner != -1 && om.owner != -2)) continue;
            if (queuedOres.count(op)) continue;
            int d = basePos >= 0 ? distance(op, basePos) : 99;
            if (d > maxOreDist) continue;
            bool unsafe = false;
            for (auto& e : enemyUnits) if (distance(e.pos, op) <= 8) { unsafe = true; break; }
            if (unsafe) continue;
            int bestP = -1, bestLocalSc = -999999;
            for (int nb : neighbors(op)) {
                if (!localCanBuild(Collector, nb, op)) continue;
                int sc = -(basePos >= 0 ? distance(nb, basePos) : 0);
                if (sc > bestLocalSc) { bestLocalSc = sc; bestP = nb; }
            }
            if (bestP < 0) continue;
            int sc = -d * 3 + (o.tiles[op] == '*' ? 25 : 0);
            if (sc > bestSc) { bestSc = sc; bestOre = op; bestSpot = bestP; }
        }
        if (bestOre >= 0) return doBuild(Collector, bestSpot, bestOre);
        return false;
    };

    auto buildChainBeaconStep = [&](int maxOreDist) -> bool {
        int bestOp = -1, bestOpScore = -999999;
        for (auto& om : o.ores) {
            int op = om.pos;
            if (om.left == 0 || (om.owner != -1 && om.owner != -2)) continue;
            if (queuedOres.count(op)) continue;
            int d = basePos >= 0 ? distance(op, basePos) : 99;
            if (d > maxOreDist) continue;
            bool hasB = false;
            for (auto& b : myBlds) if (b.kind == Beacon && distance(b.pos, op) <= 4) hasB = true;
            for (auto& qb : queuedBlds) if (qb.kind == Beacon && distance(qb.pos, op) <= 4) hasB = true;
            if (hasB) continue;
            int eNear = 0;
            for (auto& e : enemyUnits) if (distance(e.pos, op) <= 8) eNear++;
            if (eNear >= 2) continue;
            int sc = -d * 3 + (o.tiles[op] == '*' ? 20 : 0) - eNear * 15;
            if (sc > bestOpScore) { bestOpScore = sc; bestOp = op; }
        }
        if (bestOp < 0) return false;
        int bestP = -1, bestD = 99999;
        for (auto& b : myBlds) {
            if (!extends(b.kind) || b.left != 0) continue;
            int cx = b.pos % 50, cy = b.pos / 50;
            for (int y = std::max(0, cy - 6); y <= std::min(49, cy + 6); ++y) {
                for (int x = std::max(0, cx - 8); x <= std::min(49, cx + 8); ++x) {
                    int p = y * 50 + x;
                    if (!valid(p)) continue;
                    int d = distance(p, bestOp);
                    if (d >= bestD) continue;
                    if (!localCanBuild(Beacon, p, -1)) continue;
                    bestD = d; bestP = p;
                }
            }
        }
        if (bestP >= 0) return doBuild(Beacon, bestP);
        return false;
    };

    int inProgNonCol = 0;
    for (auto& b : myBlds) if (b.left > 0 && b.kind != Collector) inProgNonCol++;

    if (myBarracksTot == 0) {
        int p = findSpotAnywhere(Barracks, 10);
        if (p >= 0) doBuild(Barracks, p);
    } else if (myBarracksTot < 2 && inProgNonCol < 3 && plannedMoney >= 65) {
        int p = findSpot(Barracks, basePos, 2, 12);
        if (p >= 0) doBuild(Barracks, p);
    }

    int mType = 0, mCost = 0, mTech = -1;
    if (o.age == 1 && o.upgrade == 0 && myBarracksTot >= 2 && o.round >= 25) { mType = 1; mCost = 280; }
    else if (o.age >= 2 && myCastleTot == 0) { mType = 2; mCost = 260; }
    else if (o.age == 2 && o.upgrade == 0 && myCastlesDone >= 1) { mType = 3; mCost = 520; }
    else if (o.age >= 3 && myAcadTot == 0) { mType = 4; mCost = 180; }
    else if (o.age >= 3 && o.research < 0 && myAcadDone > 0 && !(o.mask & (1 << Powder))) { mType = 5; mCost = tech_price(Powder); mTech = Powder; }
    else if (o.age >= 3 && o.research < 0 && myAcadDone > 0 && !(o.mask & (1 << Veterans))) { mType = 5; mCost = tech_price(Veterans); mTech = Veterans; }
    else if (o.age >= 3 && o.research < 0 && myAcadDone > 0 && !(o.mask & (1 << Mining))) { mType = 5; mCost = tech_price(Mining); mTech = Mining; }

    int reserveMoney = 0;
    bool milestoneSave = false;
    if (mType > 0) {
        int mSpot = -1;
        if (mType == 2) mSpot = findSpot(Castle, basePos, 3, 12);
        if (mType == 4) mSpot = findSpot(Academy, basePos, 3, 11);
        bool canExecute = (plannedMoney >= mCost);
        if (mType == 2 || mType == 4) canExecute = canExecute && (mSpot >= 0);
        if (canExecute) {
            if (mType == 1 || mType == 3) { c.upgrade(); plannedMoney -= mCost; }
            else if (mType == 2 || mType == 4) { doBuild(mType == 2 ? Castle : Academy, mSpot); }
            else if (mType == 5) { c.research(mTech); plannedMoney -= mCost; }
            reserveMoney = 0;
        } else {
            reserveMoney = mCost;
            milestoneSave = true;
            int nonScoutCnt = 0;
            for (auto& u : myUnits) if (u.kind != Scout) nonScoutCnt++;
            if (baseAlarm && o.money > 180) { reserveMoney = 0; }
            else if (o.money >= 450 && nonScoutCnt < 15) { reserveMoney = std::min(reserveMoney, 120); }
        }
    } else {
        reserveMoney = 70;
    }

    int targetCols = (o.age == 1 ? 4 : (o.age == 2 ? 6 : 8));
    int targetBarracks = (o.age == 1 ? 2 : (o.age == 2 ? 4 : 5));
    if (!milestoneSave && activeCols >= 4 && (o.age >= 2 || myColDone >= 3)) {
        reserveMoney = 0;
    }

    int bFloor = milestoneSave ? reserveMoney : 0;
    if ((myBarracksTot < targetBarracks || (o.cap - o.pop <= 6 && o.pop > 14)) && myBarracksTot < 7 && inProgNonCol < 3) {
        if (plannedMoney >= 65 + bFloor) {
            int p = findSpotAnywhere(Barracks, 20);
            if (p >= 0) doBuild(Barracks, p);
        }
    }
    if (activeCols < targetCols && (earlyHomeThreats == 0 || activeCols < 2)) {
        int cFloor = (milestoneSave ? (activeCols < 4 ? reserveMoney / 2 : reserveMoney) : 0);
        if (plannedMoney >= 70 + cFloor) {
            if (!buildCollectorDirect(28) && o.round - S.lastBeaconRound >= 10 && plannedMoney >= 55 + cFloor) {
                if (buildChainBeaconStep(30)) S.lastBeaconRound = o.round;
            }
        }
    }
    if (earlyHomeThreats == 0 && plannedMoney >= 110 + bFloor + 20) {
        if (myTowerTot < (o.age >= 2 ? 2 : 1)) {
            int p = findSpotAnywhere(Tower, 12);
            if (p >= 0) doBuild(Tower, p);
        }
    }
    if (!milestoneSave && o.money > 650 && o.cap < 100 && myCastleTot < 3 && inProgNonCol < 2 && plannedMoney >= 260 + 100) {
        int p = findSpotAnywhere(Castle, 16);
        if (p >= 0) doBuild(Castle, p);
    }

    // Aim towers / castles / bases
    for (auto& b : myBlds) {
        if (b.left > 0 || b.hp <= 0) continue;
        if (!(b.kind == Tower || b.kind == Castle || (b.kind == Base && o.age >= 2))) continue;
        int trng = effRange(b.kind, o.mask);
        int bestT = -1, bestSc = -999999;
        for (auto& e : enemyUnits) {
            if (distance(b.pos, e.pos) <= trng) {
                int sc = 200 - e.hp + combatPower(b.kind, o.mask);
                if (e.hp <= combatPower(b.kind, o.mask)) sc += 300;
                if (e.kind == Trebuchet || e.kind == Ballista || e.kind == Knight) sc += 30;
                if (sc > bestSc) { bestSc = sc; bestT = e.id; }
            }
        }
        if (bestT >= 0) c.attack(b.id, bestT);
    }

    // ===== Training =====
    int totalArmy = 0, totalTreb = 0, totalMedic = 0, totalScout = 0;
    for (auto& u : myUnits) {
        if (u.kind == Trebuchet) totalTreb++;
        else if (u.kind == Medic) totalMedic++;
        else if (u.kind == Scout) totalScout++;
        if (u.kind != Scout) totalArmy++;
    }
    int eKn = 0, eArc = 0, eSp = 0, eRider = 0;
    for (auto& e : enemyUnits) {
        if (e.kind == Knight) eKn++;
        else if (e.kind == Archer) eArc++;
        else if (e.kind == Spear) eSp++;
        else if (e.kind == Rider) eRider++;
    }

    std::vector<int> prodBlds;
    for (int i = 0; i < (int)myBlds.size(); ++i) {
        auto& b = myBlds[i];
        if (b.left == 0 && b.hp > 0 && (b.kind == Barracks || b.kind == Castle) && b.queue < 4) prodBlds.push_back(i);
    }
    int maxTrainOrders = std::min(60, (int)prodBlds.size() * 3);
    int trainedThisTurn = 0;
    std::vector<int> localQ(prodBlds.size(), 0);
    for (size_t i = 0; i < prodBlds.size(); ++i) localQ[i] = myBlds[prodBlds[i]].queue;

    bool progressTrain = true;
    int passNum = 0;
    while (progressTrain && trainedThisTurn < maxTrainOrders && passNum < 4) {
        progressTrain = false;
        passNum++;
        for (size_t pi = 0; pi < prodBlds.size(); ++pi) {
            if (trainedThisTurn >= maxTrainOrders || plannedPop >= o.cap) break;
            auto& b = myBlds[prodBlds[pi]];
            int q = localQ[pi];
            if (q >= 4) continue;
            int seed = (b.id * 17 + o.round * 11 + q * 7 + pi * 5) % 100;
            bool powder = (o.mask & (1 << Powder)) != 0;
            int pick = -1;
            if (totalScout == 0 && o.round < 90 && o.upgrade == 0 && totalArmy >= 2 && seed < 25) {
                pick = Scout;
            } else if (o.age == 1) {
                if (seed < 35) pick = Spear;
                else if (seed < 70) pick = Archer;
                else if (seed < 88) pick = Shield;
                else if (totalMedic < 1 && totalArmy >= 6) pick = Medic;
                else pick = Spear;
            } else if (o.age == 2) {
                int wKn = (b.kind == Castle ? 52 : 40);
                if (seed < wKn) pick = Knight;
                else if (seed < wKn + 22) pick = Spear;
                else if (seed < wKn + 44) pick = Archer;
                else if (totalMedic < 3 && totalArmy >= 10) pick = Medic;
                else pick = Knight;
            } else {
                if (b.kind == Castle && totalTreb < 4 && seed < 30) pick = Trebuchet;
                else if (powder && seed < 45) pick = Gunner;
                else if (seed < 76) pick = Knight;
                else if (seed < 90) pick = Spear;
                else if (powder) pick = Gunner;
                else if (totalMedic < 2) pick = Medic;
                else pick = Spear;
            }
            if (pick < 0 || !o.unlocked(pick)) pick = o.unlocked(Knight) ? Knight : (o.unlocked(Shield) ? Shield : Spear);
            int cands[4] = {pick, Archer, Spear, Shield};
            int chosen = -1;
            for (int ci = 0; ci < 4; ++ci) {
                int cand = cands[ci];
                if (!o.unlocked(cand)) continue;
                if (ci > 0 && cand == pick) continue;
                if (plannedMoney >= prices[cand] + reserveMoney) { chosen = cand; break; }
            }
            if (chosen < 0) continue;
            c.train(b.id, chosen);
            plannedMoney -= prices[chosen];
            plannedPop += weight(chosen);
            localQ[pi]++;
            trainedThisTurn++;
            progressTrain = true;
            totalArmy++;
            if (chosen == Scout) totalScout++;
            if (chosen == Trebuchet) totalTreb++;
            if (chosen == Ballista) {}
            if (chosen == Medic) totalMedic++;
        }
    }

    // ===== Micro =====
    auto ringSeeds = [&](int center, int rMin, int rMax) -> std::vector<int> {
        std::vector<int> seeds;
        if (center < 0 || center >= 2500) return seeds;
        int cx = center % 50, cy = center / 50;
        for (int y = std::max(0, cy - rMax - 1); y <= std::min(49, cy + rMax + 1); ++y) {
            for (int x = std::max(0, cx - rMax - 2); x <= std::min(49, cx + rMax + 2); ++x) {
                int p = y * 50 + x;
                if (!valid(p)) continue;
                int d = distance(p, center);
                if (d >= rMin && d <= rMax && passable[p]) seeds.push_back(p);
            }
        }
        return seeds;
    };
    auto siteDist = [&](const Site& s, int p) -> int {
        int d = distance(p, s.pos);
        if (s.second >= 0) d = std::min(d, distance(p, s.second));
        return d;
    };

    std::vector<std::array<int, 2500>> fieldPool;
    fieldPool.reserve(256);
    struct FC { int c, r0, r1; int idx; };
    std::vector<FC> fcList;
    auto getField = [&](int center, int r0, int r1) -> const std::array<int, 2500>& {
        for (auto& fc : fcList) if (fc.c == center && fc.r0 == r0 && fc.r1 == r1) return fieldPool[fc.idx];
        fieldPool.push_back({});
        auto seeds = ringSeeds(center, r0, r1);
        bfsSeeds(seeds, passable, fieldPool.back());
        fcList.push_back({center, r0, r1, (int)fieldPool.size() - 1});
        return fieldPool.back();
    };

    auto chooseAttack = [&](int kind, int mask, int p, int readyVal) -> int {
        if (kind == Medic || kind == Scout) return -1;
        if ((kind == Gunner || kind == Trebuchet) && readyVal > 0) return -1;
        int rng = effRange(kind, mask);
        int minR = (kind == Trebuchet ? 4 : 1);
        int bestId = -1, bestSc = -999999;
        for (auto& e : enemyUnits) {
            if (e.hp <= 0) continue;
            int d = distance(p, e.pos);
            if (d > rng || d < minR) continue;
            int dmg = counterDamage(kind, e.kind, combatPower(kind, mask));
            int sc = 150 - e.hp + dmg * 2;
            if (e.hp <= dmg) sc += 250;
            if (e.kind == Trebuchet) sc += 130;
            else if (e.kind == Ballista || e.kind == Cannon) sc += 110;
            else if (e.kind == Gunner) sc += 60;
            else if (e.kind == Archer) sc += 35;
            if (kind == Spear && (e.kind == Knight || e.kind == Rider)) sc += 50;
            if (kind == Shield && (e.kind == Archer || e.kind == Rider)) sc += 40;
            if (sc > bestSc) { bestSc = sc; bestId = e.id; }
        }
        for (auto& eb : enemyBldsVis) {
            if (eb.hp <= 0) continue;
            int d = distance(p, eb.pos);
            if (radius(eb.kind)) d = std::max(1, d - 1);
            if (d > rng || d < minR) continue;
            int sc = -100;
            if (kind == Sapper || kind == Trebuchet || kind == Ballista) sc = 200 - eb.hp / 40;
            else if (kind != Archer && kind != Rider) sc = 30 - eb.hp / 120;
            if (eb.kind == Base) sc += 60;
            if (eb.kind == Tower || eb.kind == Castle) sc += ((kind == Trebuchet || kind == Ballista || kind == Sapper) ? 25 : -20);
            if (eb.kind == Wall) sc -= 80;
            if (sc > bestSc) { bestSc = sc; bestId = eb.id; }
        }
        return bestId;
    };

    std::vector<uint8_t> used1(2500, 0), usedFinal(2500, 0);
    std::vector<uint8_t> staticOcc = friendAt;
    int cmdCount = 0;
    auto markStay = [&](int p) { staticOcc[p] = 1; };

    auto doMove = [&](Unit& u, const std::array<int, 2500>& field, int goalPos) -> bool {
        int pos = u.pos, kind = u.kind;
        if (field[pos] == 0) return false;
        auto stepOk = [&](int p) -> bool {
            return valid(p) && passable[p] && !enemyAt[p] && !staticOcc[p] && !used1[p] && !usedFinal[p];
        };
        auto penalty = [&](int p) -> double {
            double pen = stopTile[p] ? 5.0 : 0.0;
            if (o.tiles[p] == '^') pen -= 2.0;
            if (kind != Knight && kind != Sapper) {
                for (auto& e : enemyUnits) {
                    int d = distance(p, e.pos);
                    if (d == 1) pen += (isRangedKind(kind) || kind == Medic ? 10.0 : 3.0);
                    if (kind == Scout && d <= 2) pen += 4.0;
                }
            }
            return pen;
        };
        int curF = field[pos];
        bool fieldOk = (curF < 999999);
        int best1 = -1, best2 = -1;
        double bestSc = 1e18;
        for (int n1 : neighbors(pos)) {
            if (!stepOk(n1)) continue;
            double sc;
            if (fieldOk) { int f1 = field[n1]; if (f1 >= 999999) continue; sc = f1 * 10.0; }
            else sc = distance(n1, goalPos) * 10.0;
            sc += penalty(n1);
            if (sc < bestSc) { bestSc = sc; best1 = n1; best2 = -1; }
            if (fast(kind) && !stopTile[n1]) {
                for (int n2 : neighbors(n1)) {
                    if (!stepOk(n2) || n2 == pos) continue;
                    double sc2;
                    if (fieldOk) { int f2 = field[n2]; if (f2 >= 999999) continue; sc2 = f2 * 10.0; }
                    else sc2 = distance(n2, goalPos) * 10.0;
                    sc2 += penalty(n2) - 1.5;
                    if (sc2 < bestSc) { bestSc = sc2; best1 = n1; best2 = n2; }
                }
            }
        }
        if (best1 < 0) return false;
        int finalDest = best2 >= 0 ? best2 : best1;
        used1[best1] = 1; usedFinal[finalDest] = 1;
        staticOcc[pos] = 0; staticOcc[finalDest] = 1;
        if (kind == Knight || kind == Rider) {
            int tAfter = -1;
            if (!(kind == Rider && best2 >= 0)) tAfter = chooseAttack(kind, o.mask, finalDest, u.ready);
            if (tAfter >= 0) { c.step_attack(u.id, best1, tAfter, best2); cmdCount += 2; }
            else { c.step(u.id, best1, best2); cmdCount++; }
        } else {
            c.step(u.id, best1, best2);
            cmdCount++;
        }
        return true;
    };

    std::vector<int> homeThreats;
    for (int i = 0; i < (int)enemyUnits.size(); ++i) {
        auto& e = enemyUnits[i];
        int db = basePos >= 0 ? distance(e.pos, basePos) : 999;
        bool nearB = false;
        for (auto& b : myBlds) {
            if (b.kind == Wall) continue;
            if (distance(e.pos, b.pos) <= 7) { nearB = true; break; }
        }
        if (db <= 15 || nearB) homeThreats.push_back(i);
    }

    int targetBldPos = -1, bestTBD = 999999;
    for (auto& kv : S.enemyBlds) {
        const auto& eb = kv.second;
        if (eb.kind == Wall) continue;
        int d = basePos >= 0 ? distance(eb.pos, basePos) : 0;
        if (eb.kind == Base) d -= 20;
        if (d < bestTBD) { bestTBD = d; targetBldPos = eb.pos; }
    }
    for (auto& eb : enemyBldsVis) {
        if (eb.kind == Wall) continue;
        int d = basePos >= 0 ? distance(eb.pos, basePos) : 0;
        if (d < bestTBD) { bestTBD = d; targetBldPos = eb.pos; }
    }
    int enemyBasePos = -1, bestEBD = 999999;
    for (size_t i = 0; i < o.bases.size(); ++i) {
        if (int(i) == o.me) continue;
        if (i < o.alive.size() && !o.alive[i]) continue;
        bool ours = false;
        for (auto& b : myBlds) if (b.kind == Base && b.pos == o.bases[i]) ours = true;
        if (ours) continue;
        int d = basePos >= 0 ? distance(o.bases[i], basePos) : 0;
        if (d < bestEBD) { bestEBD = d; enemyBasePos = o.bases[i]; }
    }
    int pushTargetPos = targetBldPos >= 0 ? targetBldPos : enemyBasePos;

    int nSites = (int)o.sites.size();
    std::vector<std::array<int, 2500>> siteFields(nSites);
    for (int si = 0; si < nSites; ++si) {
        const auto& st = o.sites[si];
        auto seeds = ringSeeds(st.pos, 0, 2);
        if (st.second >= 0) { auto s2 = ringSeeds(st.second, 0, 2); seeds.insert(seeds.end(), s2.begin(), s2.end()); }
        bfsSeeds(seeds, passable, siteFields[si]);
    }

    // Sticky garrisons on owned shrines (3 per shrine, never wander off unless base emergency)
    std::unordered_map<int, int> aliveU;
    for (size_t i = 0; i < myUnits.size(); ++i) aliveU[myUnits[i].id] = (int)i;
    for (auto it = S.guardSticky.begin(); it != S.guardSticky.end(); ) {
        if (!aliveU.count(it->first)) { it = S.guardSticky.erase(it); continue; }
        int si = it->second;
        if (si < 0 || si >= nSites || o.sites[si].owner != o.me) {
            it = S.guardSticky.erase(it); continue;
        }
        ++it;
    }
    std::vector<int> unitSite(myUnits.size(), -1);
    std::vector<int> gCount(nSites, 0);
    for (size_t i = 0; i < myUnits.size(); ++i) {
        auto it = S.guardSticky.find(myUnits[i].id);
        if (it != S.guardSticky.end()) { unitSite[i] = it->second; gCount[it->second]++; }
    }
    int wantGuardsPerSite = (totalArmy >= 20 ? 3 : 2);
    for (int si = 0; si < nSites; ++si) {
        const auto& st = o.sites[si];
        if (st.owner != o.me) continue;
        for (int k = gCount[si]; k < wantGuardsPerSite; ++k) {
            int bestI = -1, bestD = 999999;
            for (int i = 0; i < (int)myUnits.size(); ++i) {
                if (unitSite[i] >= 0) continue;
                int kd = myUnits[i].kind;
                if (kd == Scout || kd == Medic || kd == Trebuchet || kd == Ballista) continue;
                int d = siteDist(st, myUnits[i].pos);
                if (d < bestD) { bestD = d; bestI = (int)i; }
            }
            if (bestI < 0 || bestD > 22) break;
            unitSite[bestI] = si;
            S.guardSticky[myUnits[bestI].id] = si;
            gCount[si]++;
        }
    }

    // Sticky strategic goal site for main army
    auto siteNeeds = [&](int idx) -> bool {
        if (idx < 0 || idx >= nSites) return false;
        const auto& st = o.sites[idx];
        int eNear = 0;
        for (auto& e : enemyUnits) if (siteDist(st, e.pos) <= 4) eNear++;
        return (st.owner != o.me || eNear > 0);
    };
    int goalSite = S.goalSite;
    if (!siteNeeds(goalSite)) {
        goalSite = -1;
        int bestSiteScore = -999999;
        for (int si = 0; si < nSites; ++si) {
            if (!siteNeeds(si)) continue;
            const auto& st = o.sites[si];
            int eNear = 0;
            for (auto& e : enemyUnits) if (siteDist(st, e.pos) <= 4) eNear++;
            int sc = (st.owner != o.me ? 100 : 30) + (eNear > 0 ? 20 : 0) - eNear * 4;
            if (basePos >= 0) sc -= distance(st.pos, basePos) * 4;
            if (sc > bestSiteScore) { bestSiteScore = sc; goalSite = si; }
        }
        S.goalSite = goalSite;
    }

    int sx = 0, sy = 0, scnt = 0;
    for (auto& u : myUnits) { if (u.kind == Scout) continue; sx += u.pos % 50; sy += u.pos / 50; scnt++; }
    int acx = scnt ? sx / scnt : (basePos >= 0 ? basePos % 50 : 25);
    int acy = scnt ? sy / scnt : (basePos >= 0 ? basePos / 50 : 25);
    int armyCenterPos = std::max(0, std::min(49, acy)) * 50 + std::max(0, std::min(49, acx));

    std::vector<int> orderIdx(myUnits.size());
    for (size_t i = 0; i < myUnits.size(); ++i) orderIdx[i] = (int)i;
    std::stable_sort(orderIdx.begin(), orderIdx.end(), [&](int a, int b) { return myUnits[a].kind > myUnits[b].kind; });

    for (int ui : orderIdx) {
        if (cmdCount > 480) break;
        auto& u = myUnits[ui];
        int pos = u.pos, kind = u.kind;
        int rng = effRange(kind, o.mask);
        bool setupOk = (kind == Ballista ? u.stationary >= 1 : (kind == Trebuchet ? u.stationary >= 2 : true));
        int tgt = -1;
        if (setupOk && kind != Medic && kind != Scout) tgt = chooseAttack(kind, o.mask, pos, u.ready);

        if (kind == Medic) {
            bool hurt = false;
            for (auto& f : myUnits) {
                if (f.kind == Ballista || f.kind == Trebuchet || f.kind == Medic) continue;
                if (f.hp < health[f.kind] && distance(pos, f.pos) <= 2) { hurt = true; break; }
            }
            if (hurt) { c.hold(u.id); markStay(pos); cmdCount++; continue; }
            if (distance(pos, armyCenterPos) > 3 && doMove(u, getField(armyCenterPos, 0, 2), armyCenterPos)) continue;
            c.hold(u.id); markStay(pos); cmdCount++; continue;
        }

        if (kind == Trebuchet || kind == Ballista) {
            int sTgt = -1, sd = 999999;
            for (auto& eb : enemyBldsVis) { if (eb.kind == Wall) continue; int d = distance(pos, eb.pos); if (d < sd) { sd = d; sTgt = eb.pos; } }
            if (sTgt < 0) {
                for (auto& kv : S.enemyBlds) { if (kv.second.kind == Wall) continue; int d = distance(pos, kv.second.pos); if (d < sd) { sd = d; sTgt = kv.second.pos; } }
            }
            if (sTgt < 0) sTgt = enemyBasePos;
            int minBand = (kind == Trebuchet ? 6 : 3), sRng = (kind == Trebuchet ? 9 : 6);
            if (sTgt >= 0) {
                int curDD = distance(pos, sTgt);
                if (curDD >= minBand && curDD <= sRng) {
                    if (tgt >= 0) c.attack(u.id, tgt); else { c.hold(u.id); markStay(pos); }
                    cmdCount++; continue;
                }
                if (doMove(u, getField(sTgt, minBand, sRng - 1), sTgt)) continue;
            }
            if (tgt >= 0) c.attack(u.id, tgt); else { c.hold(u.id); markStay(pos); }
            cmdCount++; continue;
        }

        if (kind == Gunner && u.ready > 0) {
            bool inR = false;
            for (auto& e : enemyUnits) if (distance(pos, e.pos) <= rng) inR = true;
            if (inR) { c.hold(u.id); markStay(pos); cmdCount++; continue; }
        }

        int urgentShrine = -1;
        if (unitSite[ui] >= 0) urgentShrine = unitSite[ui];
        else if (goalSite >= 0) {
            int sd = siteDist(o.sites[goalSite], pos);
            if (sd <= 10) urgentShrine = goalSite;
        }
        if (urgentShrine >= 0 && siteDist(o.sites[urgentShrine], pos) > 2 && siteDist(o.sites[urgentShrine], pos) <= 9) {
            if (doMove(u, siteFields[urgentShrine], o.sites[urgentShrine].pos)) continue;
        }

        if (kind == Scout) {
            if (!S.scoutWaypoints.empty()) {
                int wp = S.scoutWaypoints[S.waypointIdx % S.scoutWaypoints.size()];
                if (distance(pos, wp) <= 3) { S.waypointIdx = (S.waypointIdx + 1) % (int)S.scoutWaypoints.size(); wp = S.scoutWaypoints[S.waypointIdx]; }
                if (doMove(u, getField(wp, 0, 2), wp)) continue;
            }
            c.hold(u.id); markStay(pos); cmdCount++; continue;
        }

        // Garrison role
        if (unitSite[ui] >= 0) {
            const auto& st = o.sites[unitSite[ui]];
            if (siteDist(st, pos) <= 2) {
                if (tgt >= 0) c.attack(u.id, tgt); else { c.hold(u.id); markStay(pos); }
                cmdCount++; continue;
            }
            if (doMove(u, siteFields[unitSite[ui]], st.pos)) continue;
            c.hold(u.id); markStay(pos); cmdCount++; continue;
        }

        // Main army
        if (!homeThreats.empty() || baseAlarm) {
            if (tgt >= 0) { c.attack(u.id, tgt); cmdCount++; continue; }
            int nearE = -1, nd = 999999;
            for (int ei : homeThreats) { int d = distance(pos, enemyUnits[ei].pos); if (d < nd) { nd = d; nearE = enemyUnits[ei].pos; } }
            if (nearE >= 0) {
                int gr = (rng >= 2 ? std::max(2, rng - 1) : 1);
                int r0 = (rng >= 2 ? gr : 1);
                if (doMove(u, getField(nearE, r0, std::max(r0, gr)), nearE)) continue;
            }
            if (basePos >= 0 && distance(pos, basePos) > 7 && doMove(u, getField(basePos, 3, 6), basePos)) continue;
            c.hold(u.id); markStay(pos); cmdCount++; continue;
        }

        if (goalSite >= 0) {
            if (siteDist(o.sites[goalSite], pos) <= 2) {
                if (tgt >= 0) c.attack(u.id, tgt); else { c.hold(u.id); markStay(pos); }
                cmdCount++; continue;
            }
            if (doMove(u, siteFields[goalSite], o.sites[goalSite].pos)) continue;
        }
        // When all shrines secured and no push target nearby, patrol around base/shrines instead of deep overextension
        if (tgt >= 0) { c.attack(u.id, tgt); cmdCount++; continue; }
        if (pushTargetPos >= 0) {
            int rMin = (rng >= 2 ? std::max(2, rng - 1) : 1);
            int rMax = (rng >= 2 ? rng : 2);
            if (doMove(u, getField(pushTargetPos, rMin, std::max(rMin, rMax)), pushTargetPos)) continue;
        }
        c.hold(u.id); markStay(pos); cmdCount++;
    }

    c.think("V11");
}
