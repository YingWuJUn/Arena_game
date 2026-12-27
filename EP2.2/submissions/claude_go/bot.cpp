#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <vector>
#include <string>
using namespace arena;

namespace {

struct US { int id, kind, pos, hp, ready, stationary; };
struct BS { int id, kind, pos, hp, left, queue, ore; };

std::array<int, 2500> cellBlock{};
std::array<int, 2500> oreBlock{};
std::vector<Order> lastOrders;
int trainSeq = 0;
int lastBaseHp = -1;
int lastBaseHitRound = -10000;
int lastBigHitRound = -10000;

inline int unitRange(int kind, int mask) {
    int r = ranges[kind];
    if ((mask & (1 << Powder)) && (kind == Archer || kind == Rider || kind == Gunner || kind == Tower || kind == Castle)) r++;
    return r;
}
inline int maxHpOf(int kind, int mask) { return veteranStat(kind, health[kind], mask); }
inline bool landTile(char ch) { return ch == '.' || ch == '^'; }
inline bool hazardTile(char ch) { return ch == '~' || ch == 'T'; }

int nearestEnemyBaseIdx(const Obs& o, int from) {
    int best = -1, bd = 1000000000;
    for (int i = 0; i < (int)o.bases.size() && i < (int)o.alive.size(); ++i) {
        if (i == o.me || !o.alive[i]) continue;
        int d = distance(from, o.bases[i]);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

int targetScore(int uk, int ek, int ehp, int d, int mask) {
    int sc = d * 10;
    int pw = combatPower(uk, mask);
    if (pw > 0) {
        int dmg = counterDamage(uk, ek, pw);
        if (dmg > pw) sc -= 16;
    }
    int epw = attackPower[ek];
    if (epw > 0) {
        int edmg = counterDamage(ek, uk, epw);
        if (edmg > epw) sc += 20;
    }
    if (ek == Medic) sc -= 14;
    if (ehp * 100 < health[ek] * 45) sc -= 6;
    return sc;
}

}

void act(const Obs& o, Commands& c) {
    const int me = o.me;
    const int myBase = o.bases.empty() ? -1 : o.bases[me];
    bool ffa = (o.bases.size() >= 3);
    if (o.round <= 1) {
        cellBlock.fill(0);
        oreBlock.fill(0);
        lastOrders.clear();
        trainSeq = 0;
        lastBaseHp = -1;
        lastBaseHitRound = -10000;
        lastBigHitRound = -10000;
    }
    for (const auto& iss : o.issues) {
        if (iss.reason == Problem::Superseded || iss.reason == Problem::Stopped) continue;
        if (iss.index < 0 || iss.index >= (int)lastOrders.size()) continue;
        const Order& od = lastOrders[iss.index];
        if (od.op == 4) {
            if (od.b >= 0 && od.b < 2500) cellBlock[od.b] = std::max(cellBlock[od.b], o.round + 12);
            if (od.c >= 0 && od.c < 2500) oreBlock[od.c] = std::max(oreBlock[od.c], o.round + 4);
        } else if (od.op == 1) {
            if (od.b >= 0 && od.b < 2500) cellBlock[od.b] = std::max(cellBlock[od.b], o.round + 2);
            if (od.c >= 0 && od.c < 2500) cellBlock[od.c] = std::max(cellBlock[od.c], o.round + 2);
        }
    }
    std::vector<US> mu, eu;
    for (const auto& u : o.units) {
        if (u.hp <= 0) continue;
        if (u.team == me) mu.push_back({u.id, u.kind, u.pos, u.hp, u.ready, u.stationary});
        else eu.push_back({u.id, u.kind, u.pos, u.hp, u.ready, u.stationary});
    }
    std::vector<BS> mb, eb;
    for (const auto& b : o.buildings) {
        if (b.hp <= 0) continue;
        if (b.team == me) mb.push_back({b.id, b.kind, b.pos, b.hp, b.left, b.queue, b.ore});
        else eb.push_back({b.id, b.kind, b.pos, b.hp, b.left, b.queue, b.ore});
    }
    int cnt[24] = {0}, pend[24] = {0};
    for (const auto& b : mb) {
        if (b.kind >= 0 && b.kind < 24) {
            if (b.left > 0) pend[b.kind]++; else cnt[b.kind]++;
        }
    }
    int money = o.money;
    int pop = o.pop;
    int cap = o.cap;
    bool upgradeBusy = (o.upgrade != 0);
    int myBaseHp = -1;
    for (const auto& b : mb) if (b.kind == Base) { myBaseHp = b.hp; break; }
    if (myBaseHp < 0) myBaseHp = (o.age == 1) ? 1800 : (o.age == 2 ? 2400 : 3200);
    if (lastBaseHp < 0) lastBaseHp = myBaseHp;
    int baseDmgNow = (lastBaseHp > myBaseHp) ? (lastBaseHp - myBaseHp) : 0;
    if (myBaseHp < lastBaseHp) lastBaseHitRound = o.round;
    if (baseDmgNow >= 40) lastBigHitRound = o.round;
    lastBaseHp = myBaseHp;
    int defDist = 1000000000, defUid = -1, defPos = -1, enemyNearCnt = 0, enemyHpNear = 0;
    for (const auto& e : eu) {
        int d = distance(e.pos, myBase);
        if (d <= 12) { enemyNearCnt++; enemyHpNear += e.hp; }
        if (d < defDist) { defDist = d; defUid = e.id; defPos = e.pos; }
    }
    bool defense = ((defDist <= 8 && enemyHpNear >= 150) || (enemyNearCnt >= 2 && defDist <= 10) || ((o.round - lastBaseHitRound) <= 3));
    bool economyDefense = ((o.round - lastBaseHitRound) <= 3) || (defDist <= 5 && enemyHpNear >= 150);

    std::vector<std::pair<int,int>> newlyBuilt;
    auto conflictsNew = [&](int p, int kind) -> bool {
        int r1 = radius(kind) ? 1 : 0;
        for (const auto& nb : newlyBuilt) {
            int r2 = nb.second;
            int gap = distance(p, nb.first) - r1 - r2;
            int lim = (r1 > 0 || r2 > 0) ? 1 : 0;
            if (gap <= lim) return true;
        }
        return false;
    };
    auto findSpot = [&](int kind) -> int {
        std::array<int, 2500> dep;
        dep.fill(-1);
        std::vector<int> q;
        q.reserve(1024);
        auto seed = [&](int p) {
            if (p >= 0 && p < 2500 && dep[p] < 0) { dep[p] = 0; q.push_back(p); }
        };
        seed(myBase);
        for (const auto& b : mb) if (b.left == 0 && extends(b.kind) && b.hp > 0) seed(b.pos);
        for (size_t qi = 0; qi < q.size(); ++qi) {
            int p = q[qi];
            if (dep[p] >= 7) continue;
            for (int nb : neighbors(p)) {
                if (dep[nb] < 0) { dep[nb] = dep[p] + 1; q.push_back(nb); }
            }
        }
        int best = -1, bestScore = 1000000000;
        int ebIdx = nearestEnemyBaseIdx(o, myBase);
        int ebPos = ebIdx >= 0 ? o.bases[ebIdx] : -1;
        for (int p : q) {
            if (!landTile(o.tiles[p])) continue;
            if (cellBlock[p] > o.round) continue;
            if (conflictsNew(p, kind)) continue;
            if (!o.can_build(kind, p)) continue;
            int score = 0;
            if (kind == Barracks) {
                int wsD = 1000;
                for (const auto& b : mb) if (b.kind == Workshop && b.left == 0) wsD = std::min(wsD, distance(p, b.pos));
                score = (wsD < 1000 ? wsD * 4 : 0) + distance(p, myBase) * 2;
            } else if (kind == Workshop) {
                int bkD = 1000;
                for (const auto& b : mb) if (b.kind == Barracks) bkD = std::min(bkD, distance(p, b.pos));
                score = (bkD < 1000 ? bkD * 4 : 0) + distance(p, myBase) * 2;
            } else if (kind == Castle || kind == Tower || kind == Cannon) {
                score = distance(p, myBase) * 3 + (ebPos >= 0 ? distance(p, ebPos) : 0);
            } else {
                score = distance(p, myBase) * 2;
            }
            if (score < bestScore) { bestScore = score; best = p; }
        }
        return best;
    };
    struct ColPick { int pos = -1, ore = -1; };
    auto findCollectorSpot = [&]() -> ColPick {
        ColPick best;
        int bestScore = 1000000000;
        for (const auto& ore : o.ores) {
            if (ore.owner >= 0) continue;
            if (ore.left == 0) continue;
            if (ore.pos < 0 || ore.pos >= 2500) continue;
            if (oreBlock[ore.pos] > o.round) continue;
            char och = o.tiles[ore.pos];
            if (och != '$' && och != '*') continue;
            for (int p : neighbors(ore.pos)) {
                if (!landTile(o.tiles[p])) continue;
                if (cellBlock[p] > o.round) continue;
                if (conflictsNew(p, Collector)) continue;
                if (!o.can_build(Collector, p, ore.pos)) continue;
                int score = (och == '*' ? 0 : 50) + distance(p, myBase) * 2;
                if (score < bestScore) { bestScore = score; best.pos = p; best.ore = ore.pos; }
            }
        }
        return best;
    };
    int armyTotal = o.pop;
    int targetArmy = 8 + 4 * (o.age - 1) + (cnt[Barracks] + pend[Barracks]) + (cnt[Castle] + pend[Castle]);
    if (targetArmy > cap - 1 && cap > 1) targetArmy = cap - 1;
    int targetArmyF = 8 + 4 * (o.age - 1) + (cnt[Barracks] + pend[Barracks]) + (cnt[Castle] + pend[Castle]);
    int armyNeed = ffa ? targetArmyF : ((o.age == 1) ? 8 : (o.age == 2 ? 12 : 14));
    const int techOrder[3] = {Veterans, Powder, Mining};
    auto pickTech = [&]() -> int {
        for (int t : techOrder) if (!(o.mask & (1 << t)) && t != o.research) return t;
        return -1;
    };
    bool researchIssued = false;
    if (o.age < 3 && !upgradeBusy && !economyDefense) {
        int ucost = (o.age == 1) ? 280 : 520;
        bool cond = (o.age == 1) ? (cnt[Barracks] >= 1) : (cnt[Castle] >= 1);
        if (cond && money >= ucost) {
            c.upgrade();
            money -= ucost;
            upgradeBusy = true;
        }
    }
    if (o.age >= 3 && o.research < 0 && cnt[Academy] >= 1 && !economyDefense) {
        int t = pickTech();
        if (t >= 0) {
            int tp = tech_price(t);
            if (tp > 0 && money >= tp && o.can_research(t)) {
                c.research(t);
                money -= tp;
                researchIssued = true;
            }
        }
    }
    if (o.age >= 2 && cnt[Castle] == 0 && pend[Castle] == 0 && money >= prices[Castle] && !economyDefense) {
        int p = findSpot(Castle);
        if (p >= 0) {
            c.build(Castle, p);
            money -= prices[Castle];
            pend[Castle]++;
            newlyBuilt.push_back({p, 1});
        }
    }
    if (o.age >= 3 && cnt[Academy] == 0 && pend[Academy] == 0 && money >= prices[Academy] && !economyDefense) {
        int p = findSpot(Academy);
        if (p >= 0) {
            c.build(Academy, p);
            money -= prices[Academy];
            pend[Academy]++;
            newlyBuilt.push_back({p, 1});
        }
    }
    int reserve = 0;
    if (o.age <= 1) reserve = upgradeBusy ? 260 : 280;
    else if (o.age == 2) reserve = upgradeBusy ? 180 : ((cnt[Castle] + pend[Castle] == 0) ? 260 : 520);
    else {
        if (cnt[Academy] == 0 && pend[Academy] == 0) reserve = 180;
        else if (o.research >= 0 || researchIssued) reserve = 0;
        else {
            int t = pickTech();
            reserve = (t >= 0) ? tech_price(t) : 0;
        }
    }
    auto nearGoal = (reserve > 0 && money < reserve && money + std::max(5, o.income) >= reserve);
    auto affordableOptional = [&](int cost) -> bool {
        if (money < cost) return false;
        return money - cost >= reserve;
    };
    int targetBk = (o.age == 1) ? 2 : (o.age == 2 ? 3 : 5);
    int optArmyReq = armyNeed;
    int nCol = cnt[Collector] + pend[Collector];
    bool buyCol = false;
    if (nCol < 5 && money >= prices[Collector] && !nearGoal && !economyDefense) buyCol = true;
    else if (nCol < 8 && affordableOptional(prices[Collector]) && !economyDefense && armyTotal >= optArmyReq) buyCol = true;
    if (buyCol) {
        ColPick cp = findCollectorSpot();
        if (cp.pos >= 0) {
            c.build(Collector, cp.pos, cp.ore);
            money -= prices[Collector];
            pend[Collector]++;
            newlyBuilt.push_back({cp.pos, 0});
        }
    }
    int nBk = cnt[Barracks] + pend[Barracks];
    if (nBk < targetBk && money >= prices[Barracks] && !nearGoal && !economyDefense) {
        int p = findSpot(Barracks);
        if (p >= 0) {
            c.build(Barracks, p);
            money -= prices[Barracks];
            pend[Barracks]++;
            newlyBuilt.push_back({p, 1});
        }
    }
    int nWs = cnt[Workshop] + pend[Workshop];
    if (nWs < 1 && cnt[Barracks] >= 1 && affordableOptional(prices[Workshop]) && !economyDefense && armyTotal >= optArmyReq) {
        int p = findSpot(Workshop);
        if (p >= 0) {
            c.build(Workshop, p);
            money -= prices[Workshop];
            pend[Workshop]++;
            newlyBuilt.push_back({p, 1});
        }
    }
    int nCs = cnt[Castle] + pend[Castle];
    int targetCs = (o.age >= 3) ? 2 : 1;
    if (nCs < targetCs && o.age >= 2 && affordableOptional(prices[Castle]) && !economyDefense && armyTotal >= optArmyReq) {
        int p = findSpot(Castle);
        if (p >= 0) {
            c.build(Castle, p);
            money -= prices[Castle];
            pend[Castle]++;
            newlyBuilt.push_back({p, 1});
        }
    }
    int infraNeed = 1000000000;
    {
        int nCol2 = cnt[Collector] + pend[Collector];
        int nBk2 = cnt[Barracks] + pend[Barracks];
        int nWs2 = cnt[Workshop] + pend[Workshop];
        if (nCol2 < 5) infraNeed = std::min(infraNeed, prices[Collector]);
        if (nBk2 < targetBk) infraNeed = std::min(infraNeed, prices[Barracks]);
    }
    int scoutAlive = 0, medicAlive = 0;
    for (const auto& u : mu) {
        if (u.kind == Scout) scoutAlive++;
        if (u.kind == Medic) medicAlive++;
    }
    std::vector<int> trainers;
    for (int i = 0; i < (int)mb.size(); ++i) {
        const BS& b = mb[i];
        if (b.left != 0 || b.hp <= 0) continue;
        if (b.kind != Barracks && b.kind != Castle) continue;
        if (b.queue >= 5) continue;
        trainers.push_back(i);
    }
    auto trainerScore = [&](int i) -> int {
        const BS& b = mb[i];
        int sc = (b.kind == Castle) ? 0 : 20;
        for (const auto& w : mb) {
            if (w.kind == Workshop && w.left == 0 && w.hp > 0) {
                int gap = distance(b.pos, w.pos) - radius(b.kind) - radius(w.kind);
                if (gap <= 3) { sc -= 15; break; }
            }
        }
        sc += b.queue * 2;
        return sc;
    };
    std::sort(trainers.begin(), trainers.end(), [&](int a, int b) { return trainerScore(a) < trainerScore(b); });
    bool techSaving = (o.age >= 3) && (cnt[Academy] == 0 || (o.research < 0 && pickTech() >= 0));
    int minArmy = (o.age == 1) ? 8 : (o.age == 2 ? 12 : 16);
    auto canTrainKind = [&](int kd) -> bool {
        if (!o.unlocked(kd)) return false;
        int pr = prices[kd];
        int wt = weight(kd);
        if (money < pr) return false;
        if (pop + wt > cap) return false;
        if (economyDefense) return true;
        if (kd == Scout && scoutAlive < 3) return true;
        if (money - pr >= reserve) return true;
        int bypassTarget = targetArmyF;
        if (!ffa && techSaving) bypassTarget = std::min(bypassTarget, 12);
        if (armyTotal < bypassTarget) {
            bool infraBlocked = (infraNeed < 1000000000 && money - pr < infraNeed);
            bool ng2 = (reserve > 0 && money < reserve && money + std::max(5, o.income) >= reserve);
            if (!infraBlocked && !ng2) return true;
        }
        return false;
    };
    static const int pat1[] = {Scout, Scout, Spear, Archer, Scout, Shield, Spear, Archer, Shield, Spear, Archer, Shield};
    static const int pat2[] = {Knight, Shield, Archer, Knight, Spear, Shield, Knight, Archer, Ballista, Spear, Shield, Archer};
    static const int pat3[] = {Knight, Shield, Gunner, Archer, Spear, Knight, Gunner, Shield, Ballista, Spear, Archer, Shield, Knight, Gunner};
    for (int bi : trainers) {
        if (money <= 0) break;
        const int* pat = (o.age <= 1) ? pat1 : (o.age == 2 ? pat2 : pat3);
        int plen = (o.age <= 1) ? 12 : (o.age == 2 ? 12 : 14);
        int pos = trainSeq % plen;
        int kd = pat[pos];
        if (scoutAlive < 2) kd = Scout;
        if (kd == Scout && scoutAlive >= 3) kd = Spear;
        if (!o.unlocked(kd)) {
            if (kd == Gunner || kd == Ballista || kd == Cannon || kd == Trebuchet) kd = (o.unlocked(Knight) ? Knight : Archer);
            else if (kd == Knight || kd == Rider) kd = Archer;
            else if (kd == Medic) kd = Archer;
        }
        if (!canTrainKind(kd) && economyDefense) {
            int fbs[3] = {Spear, Archer, Shield};
            for (int fb : fbs) if (canTrainKind(fb)) { kd = fb; break; }
        }
        if (!canTrainKind(kd)) continue;
        c.train(mb[bi].id, kd);
        money -= prices[kd];
        pop += weight(kd);
        armyTotal++;
        trainSeq++;
        if (kd == Scout) scoutAlive++;
        if (kd == Medic) medicAlive++;
    }
    // ---------- unit control ----------
    std::array<char, 2500> occ{};
    for (const auto& u : o.units) if (u.hp > 0) occ[u.pos] = 1;
    std::array<char, 2500> ownWall{};
    for (const auto& b : mb) if (b.kind == Wall && b.left == 0 && b.hp > 0) ownWall[b.pos] = 1;
    std::array<char, 2500> claim{};
    auto legalCell = [&](int q) -> bool {
        if (q < 0 || q >= 2500) return false;
        if (!o.walk(q)) return false;
        if (occ[q] || claim[q]) return false;
        if (ownWall[q]) return false;
        return true;
    };
    auto pickStep = [&](int from, int goal, int uid) -> int {
        int cur = distance(from, goal);
        int best = -1, bscore = 1000000000;
        int noise = (uid * 131 + o.round * 17) & 7;
        for (int q : neighbors(from)) {
            if (!legalCell(q)) continue;
            int d = distance(q, goal);
            int sc = d * 16;
            if (hazardTile(o.tiles[q])) sc += 24;
            if (d >= cur) sc += 48;
            sc += ((q * 7 + noise) & 7);
            if (sc < bscore) { bscore = sc; best = q; }
        }
        return best;
    };
    auto stepToward = [&](const US& u, int goalPos, int stopD, bool fastArmy) {
        if (distance(u.pos, goalPos) <= stopD) return;
        bool fast = (u.kind == Scout) || (fastArmy && (u.kind == Knight || u.kind == Rider));
        int q1 = pickStep(u.pos, goalPos, u.id);
        if (q1 < 0) return;
        int q2 = -1;
        if (fast && !hazardTile(o.tiles[q1]) && distance(q1, goalPos) > stopD) {
            claim[q1] = 1;
            int cand = pickStep(q1, goalPos, u.id);
            claim[q1] = 0;
            if (cand >= 0 && cand != u.pos) q2 = cand;
        }
        if (q2 >= 0) { c.step(u.id, q1, q2); claim[q1] = 1; claim[q2] = 1; }
        else { c.step(u.id, q1); claim[q1] = 1; }
    };
    auto doEngage = [&](const US& u, int tgtId, int tgtPos, int tgtRad, bool fastChase) {
        int rng = unitRange(u.kind, o.mask);
        int er = (u.kind == Trebuchet) ? 9 : rng;
        int stopD = tgtRad + er;
        int dcur = distance(u.pos, tgtPos);
        if (u.kind == Trebuchet && dcur < 4) {
            int best = -1, bscore = -1000000000;
            for (int q : neighbors(u.pos)) {
                if (!legalCell(q)) continue;
                int sc = distance(q, tgtPos) * 10;
                if (hazardTile(o.tiles[q])) sc -= 20;
                if (sc > bscore) { bscore = sc; best = q; }
            }
            if (best >= 0) { c.step(u.id, best); claim[best] = 1; }
            return;
        }
        if (dcur <= stopD) {
            if (tgtId >= 0) c.attack(u.id, tgtId);
            return;
        }
        bool fastK = (u.kind == Knight) && fastChase;
        bool fastR = (u.kind == Rider) && fastChase;
        bool fastS = (u.kind == Scout);
        if (fastR && tgtId >= 0) {
            int best = -1, bd = 1000000000;
            for (int q : neighbors(u.pos)) {
                if (!legalCell(q) || hazardTile(o.tiles[q])) continue;
                int dq = distance(q, tgtPos);
                if (dq <= stopD && dq < bd) { bd = dq; best = q; }
            }
            if (best >= 0) { c.step_attack(u.id, best, tgtId); claim[best] = 1; return; }
        }
        int q1 = pickStep(u.pos, tgtPos, u.id);
        if (q1 < 0) return;
        int q2 = -1;
        bool fast = fastK || fastR || fastS;
        if (fast && !hazardTile(o.tiles[q1]) && distance(q1, tgtPos) > stopD) {
            claim[q1] = 1;
            int cand = pickStep(q1, tgtPos, u.id);
            claim[q1] = 0;
            if (cand >= 0 && cand != u.pos) q2 = cand;
        }
        if (fastK && tgtId >= 0 && !hazardTile(o.tiles[q1])) {
            int fin = (q2 >= 0) ? q2 : q1;
            if (distance(fin, tgtPos) <= stopD) {
                c.step_attack(u.id, q1, tgtId, q2);
                claim[q1] = 1; if (q2 >= 0) claim[q2] = 1;
                return;
            }
        }
        if (q2 >= 0) { c.step(u.id, q1, q2); claim[q1] = 1; claim[q2] = 1; }
        else { c.step(u.id, q1); claim[q1] = 1; }
    };
    int obIdx = nearestEnemyBaseIdx(o, myBase);
    int obPos = (obIdx >= 0) ? o.bases[obIdx] : -1;
    int obId = -1;
    if (obPos >= 0) {
        for (const auto& b : eb) if (b.kind == Base && b.pos == obPos) obId = b.id;
    }
    int siteObj = -1, siteObjD = 1000000000, mySiteCount = 0;
    for (int s = 0; s < (int)o.sites.size(); ++s) {
        const Site& st = o.sites[s];
        if (st.owner == me) mySiteCount++;
        bool need = (st.owner != me);
        if (!need) {
            for (const auto& e : eu) {
                if (distance(e.pos, st.pos) <= 4 || (st.second >= 0 && distance(e.pos, st.second) <= 4)) { need = true; break; }
            }
        }
        if (!need) continue;
        int d = distance(myBase, st.pos);
        if (d < siteObjD) { siteObjD = d; siteObj = s; }
    }
    bool skipStage = false;
    if (!o.sites.empty()) {
        if (o.round >= 500 && mySiteCount <= 1) skipStage = true;
        if (siteObj >= 0 && o.sites[siteObj].owner == me) skipStage = true;
    }
    if (!ffa && siteObj >= 0 && o.round >= 550 && mySiteCount <= 1) {
        int enemySiteCnt = 0;
        for (const auto& st : o.sites) if (st.owner >= 0 && st.owner != me) enemySiteCnt++;
        if (enemySiteCnt >= 99) siteObj = -1;
    }
    std::vector<int> guardSite(mu.size(), -1);
    if (!o.sites.empty()) {
        std::vector<int> needs;
        for (int s = 0; s < (int)o.sites.size(); ++s) {
            const Site& st = o.sites[s];
            bool need = (st.owner != me);
            if (!need) {
                bool ownInside = false;
                for (const auto& a : mu) {
                    if (distance(a.pos, st.pos) <= 2 || (st.second >= 0 && distance(a.pos, st.second) <= 2)) { ownInside = true; break; }
                }
                if (!ownInside) need = true;
            }
            if (need) needs.push_back(s);
        }
        std::sort(needs.begin(), needs.end(), [&](int a, int b) {
            int ka = (o.sites[a].owner == me ? 1000 : 0) + distance(myBase, o.sites[a].pos);
            int kb = (o.sites[b].owner == me ? 1000 : 0) + distance(myBase, o.sites[b].pos);
            return ka < kb;
        });
        std::vector<char> used(mu.size(), 0);
        for (int s : needs) {
            const Site& st = o.sites[s];
            int besti = -1, bd = 1000000000;
            for (int i = 0; i < (int)mu.size(); ++i) {
                if (used[i] || mu[i].kind != Scout) continue;
                int d = distance(mu[i].pos, st.pos);
                if (st.second >= 0) d = std::min(d, distance(mu[i].pos, st.second));
                if (d < bd) { bd = d; besti = i; }
            }
            if (besti >= 0) { used[besti] = 1; guardSite[besti] = s; }
        }
    }
    int combatCount = 0;
    for (const auto& x : mu) if (x.kind != Scout && x.kind != Medic) combatCount++;
    for (int ui = 0; ui < (int)mu.size(); ++ui) {
        const US& u = mu[ui];
        int rng = unitRange(u.kind, o.mask);
        if (u.kind == Medic) {
            bool healNow = false;
            for (const auto& a : mu) {
                if (a.id != u.id && a.hp < maxHpOf(a.kind, o.mask) && distance(u.pos, a.pos) <= 2) { healNow = true; break; }
            }
            if (healNow) continue;
            int aid = -1, ad = 1000000000, apos = -1;
            for (const auto& a : mu) {
                if (a.id != u.id && a.hp < maxHpOf(a.kind, o.mask)) {
                    int d = distance(u.pos, a.pos);
                    if (d < ad) { ad = d; aid = a.id; apos = a.pos; }
                }
            }
            if (aid >= 0 && ad <= 12) { stepToward(u, apos, 2, true); continue; }
            if (defense && distance(u.pos, myBase) <= 18) { stepToward(u, myBase, 4, true); continue; }
            if (obPos >= 0) stepToward(u, obPos, 6, true);
            continue;
        }
        int gs = guardSite[ui];
        if (gs >= 0) {
            const Site& st = o.sites[gs];
            int anchor = st.pos;
            if (st.second >= 0 && distance(myBase, st.second) < distance(myBase, st.pos)) anchor = st.second;
            bool inside = distance(u.pos, st.pos) <= 2 || (st.second >= 0 && distance(u.pos, st.second) <= 2);
            if (!inside) { stepToward(u, anchor, 2, true); continue; }
            int tid = -1, td = 1000000000;
            for (const auto& e : eu) {
                int d = distance(u.pos, e.pos);
                if (d <= rng && d < td) { td = d; tid = e.id; }
            }
            if (tid >= 0) c.attack(u.id, tid);
            continue;
        }
        if (defense) {
            int tid = -1, tpos = -1, tsc = 1000000000;
            for (const auto& e : eu) {
                if (distance(e.pos, myBase) > 16) continue;
                int d = distance(u.pos, e.pos);
                int sc = targetScore(u.kind, e.kind, e.hp, d, o.mask);
                if (sc < tsc) { tsc = sc; tid = e.id; tpos = e.pos; }
            }
            if (tid < 0) {
                for (const auto& e : eu) {
                    int d = distance(u.pos, e.pos);
                    if (d > 12) continue;
                    int sc = targetScore(u.kind, e.kind, e.hp, d, o.mask);
                    if (sc < tsc) { tsc = sc; tid = e.id; tpos = e.pos; }
                }
            }
            if (tid >= 0) { doEngage(u, tid, tpos, 0, true); continue; }
        }
        if (defense) {
            if (distance(u.pos, myBase) > 4) stepToward(u, myBase, 4, true);
            continue;
        }
        int stageReq = 7 + 3 * (o.age - 1);
        if (!skipStage && combatCount < stageReq && obPos >= 0) {
            if (distance(u.pos, myBase) > 5) stepToward(u, myBase, 5, true);
            continue;
        }
        int aggro = 8;
        if (u.kind == Spear || u.kind == Shield || u.kind == Sapper || u.kind == Knight || u.kind == Scout) aggro = 10;
        else aggro = std::max(8, rng + 4);
        int tid = -1, tpos = -1, tsc = 1000000000;
        for (const auto& e : eu) {
            int d = distance(u.pos, e.pos);
            if (d > aggro) continue;
            int sc = targetScore(u.kind, e.kind, e.hp, d, o.mask);
            if (sc < tsc) { tsc = sc; tid = e.id; tpos = e.pos; }
        }
        if (tid >= 0) { doEngage(u, tid, tpos, 0, true); continue; }
        int bid = -1, bpos = -1, bgap = 1000000000, brad = 0;
        for (const auto& b : eb) {
            int gap = distance(u.pos, b.pos) - radius(b.kind);
            if (gap <= 12 && gap < bgap) { bgap = gap; bid = b.id; bpos = b.pos; brad = radius(b.kind) ? 1 : 0; }
        }
        if (bid >= 0) { doEngage(u, bid, bpos, brad, false); continue; }
        if (siteObj >= 0) {
            const Site& st = o.sites[siteObj];
            int anchor = st.pos;
            if (st.second >= 0 && distance(myBase, st.second) < distance(myBase, st.pos)) anchor = st.second;
            stepToward(u, anchor, 2, false);
            continue;
        }
        if (obPos >= 0) { doEngage(u, obId, obPos, 1, false); continue; }
    }
    lastOrders = c.orders;
}
