#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <deque>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace arena;

namespace {
constexpr int N = 2500;
constexpr int BIG = 30000;
constexpr int MAX_ORDERS = 500;

struct Field {
    int target = -1;
    int seedR = 0;
    int rough = 0;
    int version = -1;
    std::vector<int16_t> d;
};

struct Pending {
    int kind = 0;
    int pos = -1;
    int ore = -1;
};

struct BotState {
    bool started = false;
    int me = -1;
    int base = -1;
    int walkVersion = 0;
    int walkHash = -1;
    int upgradeSince = -1;
    int upgradeFromAge = 0;
    int rot = 0;
    int techPhase = 0;
    int nextEcoRound = 0;
    int pickParity = 0;
    int startPop = 0;
    int siteCool[3] = {0, 0, 0};
    int lockMoney = 0;
    int lockCost = 0;
    bool pushing = false;
    int prevMoney = 0;
    int lastSpent = 0;
    std::deque<Field> fields;
    std::vector<int> mainSpots;
};

BotState S;

int gQueue[N];
bool gVis[N];
bool gWalk[N];
bool gLand[N];
bool gOcc[N];
bool gClaim[N];
char gTerrain[N];
std::unordered_map<int, int> gLastPos;
std::unordered_map<int, int> gSiteIntent;

int maxHpOf(int kind, int mask) {
    return veteranStat(kind, health[kind], mask);
}

bool isProdKind(int k) {
    return k == Barracks || k == Castle;
}

void rebuildWalk(const Obs& o) {
    for (int p = 0; p < N; ++p) {
        if (p < (int)o.tiles.size()) {
            char t = o.tiles[p];
            gTerrain[p] = t;
            gLand[p] = (t == '.' || t == '^');
            gWalk[p] = walkableTerrain(t);
        } else {
            gTerrain[p] = '#';
            gLand[p] = false;
            gWalk[p] = false;
        }
    }
    int hash = 17;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (!o.alive[i]) continue;
        int b = o.bases[i];
        if (valid(b)) {
            gWalk[b] = false;
            for (int nb : neighbors(b)) gWalk[nb] = false;
        }
        hash = hash * 131 + b * 7 + (int)i * 3 + 1;
    }
    for (const auto& b : o.buildings) {
        if (!valid(b.pos)) continue;
        if (radius(b.kind) > 0) {
            gWalk[b.pos] = false;
            for (int nb : neighbors(b.pos)) gWalk[nb] = false;
        } else {
            gWalk[b.pos] = false;
        }
        hash = hash * 131 + b.pos * 7 + b.kind * 13 + (b.left > 0 ? 5 : 0) + (b.team + 2) * 17;
    }
    if (hash != S.walkHash) {
        S.walkHash = hash;
        S.walkVersion++;
        S.fields.clear();
    }
}

Field* getField(int target, int seedR, int avoidRough = 0) {
    if (!valid(target)) return nullptr;
    for (auto& f : S.fields) {
        if (f.target == target && f.seedR == seedR && f.rough == avoidRough && f.version == S.walkVersion) return &f;
    }
    while (S.fields.size() >= 30) S.fields.pop_front();
    S.fields.emplace_back();
    Field& nf = S.fields.back();
    nf.target = target;
    nf.seedR = seedR;
    nf.rough = avoidRough;
    nf.version = S.walkVersion;
    nf.d.assign(N, (int16_t)BIG);
    auto passable = [&](int c) -> bool {
        if (avoidRough == 2) {
            return walkableTerrain(gTerrain[c]);
        }
        if (!gWalk[c]) return false;
        if (avoidRough && (gTerrain[c] == '~' || gTerrain[c] == 'T')) return false;
        return true;
    };
    int tail = 0;
    int sr = seedR;
    for (int attempt = 0; attempt < 6; ++attempt) {
        for (int c = 0; c < N; ++c) {
            if (passable(c) && distance(c, target) <= sr) {
                if (nf.d[c] != 0) {
                    nf.d[c] = 0;
                    gQueue[tail++] = c;
                }
            }
        }
        if (tail > 0) break;
        sr += 1;
    }
    int head = 0;
    while (head < tail) {
        int cur = gQueue[head++];
        int nd = (int)nf.d[cur] + 1;
        if (nd >= BIG) continue;
        for (int nb : neighbors(cur)) {
            if (!passable(nb)) continue;
            if (nf.d[nb] == BIG) {
                nf.d[nb] = (int16_t)nd;
                gQueue[tail++] = nb;
            }
        }
    }
    return &nf;
}

bool hasLOS(const Obs& o, int from, int to) {
    if (from == to) return true;
    if (distance(from, to) <= 1) return true;
    bool high = (from < (int)o.tiles.size() && o.tiles[from] == '^');
    int cur = from;
    int guard = 0;
    while (cur != to && guard < 90) {
        int best = -1;
        int bestD = BIG;
        for (int nb : neighbors(cur)) {
            int dd = distance(nb, to);
            if (dd < bestD) {
                bestD = dd;
                best = nb;
            }
        }
        if (best < 0) return false;
        cur = best;
        ++guard;
        if (cur == to) return true;
        char t = (cur < (int)o.tiles.size()) ? o.tiles[cur] : '#';
        if (t == '#') return false;
        if (t == 'T' && !high) return false;
    }
    return cur == to;
}

int chooseNext(Field* f, int pos, int steps, int lastPos, int& outP1, int& outP2) {
    outP1 = -1;
    outP2 = -1;
    if (!f || !valid(pos)) return 0;
    int cur = pos;
    int taken = 0;
    int prevPos = lastPos;
    for (int s = 0; s < steps; ++s) {
        int curV = (int)f->d[cur];
        int best = -1;
        int bestV = BIG;
        int eqBest = -1;
        int eqV = BIG;
        for (int nb : neighbors(cur)) {
            if (!gWalk[nb] || nb == pos) continue;
            if (gOcc[nb] || gClaim[nb]) continue;
            int v = (int)f->d[nb];
            if (v >= BIG) continue;
            if (v < curV) {
                if (v < bestV || (v == bestV && (best < 0 || nb < best))) {
                    bestV = v;
                    best = nb;
                }
            } else if (v == curV) {
                if (nb == prevPos) continue;
                if (v < eqV || (v == eqV && (eqBest < 0 || nb < eqBest))) {
                    eqV = v;
                    eqBest = nb;
                }
            }
        }
        int chosen = -1;
        if (best >= 0) chosen = best;
        else if (eqBest >= 0 && taken == 0) chosen = eqBest;
        if (chosen < 0) break;
        if (taken == 0) outP1 = chosen;
        else outP2 = chosen;
        gClaim[chosen] = true;
        cur = chosen;
        ++taken;
        if ((int)f->d[cur] == 0) break;
        if (gTerrain[cur] == '~' || gTerrain[cur] == 'T') break;
    }
    return taken;
}

}

void act(const Obs& o, Commands& c) {
    bool fresh = (!S.started || o.round <= 1 || S.me != o.me);
    if (fresh) {
        S.started = true;
        S.me = o.me;
        S.base = (o.me >= 0 && o.me < (int)o.bases.size()) ? o.bases[o.me] : -1;
        S.walkVersion = 0;
        S.walkHash = -1;
        S.fields.clear();
        S.upgradeSince = -1;
        S.upgradeFromAge = 0;
        S.rot = 0;
        S.nextEcoRound = 0;
        S.pickParity = 0;
        S.startPop = o.pop;
        S.siteCool[0] = S.siteCool[1] = S.siteCool[2] = 0;
        S.lockMoney = 0;
        S.lockCost = 0;
        S.pushing = false;
        S.prevMoney = o.money;
        S.lastSpent = 0;
        gLastPos.clear();
        gSiteIntent.clear();
        rebuildWalk(o);
        S.mainSpots.clear();
        for (int p = 0; p < N; ++p) {
            if (p >= (int)o.tiles.size()) break;
            if (!gLand[p] || neighbors(p).size() != 6) continue;
            bool ok = true;
            for (int nb : neighbors(p)) {
                if (!gLand[nb]) { ok = false; break; }
            }
            if (!ok) continue;
            for (const auto& s : o.sites) {
                if (distance(p, s.pos) <= 2) { ok = false; break; }
                if (s.second >= 0 && distance(p, s.second) <= 2) { ok = false; break; }
            }
            if (ok) S.mainSpots.push_back(p);
        }
        int bb = S.base;
        std::sort(S.mainSpots.begin(), S.mainSpots.end(), [bb](int x, int y) {
            int dx = distance(x, bb);
            int dy = distance(y, bb);
            if (dx != dy) return dx < dy;
            return x < y;
        });
        if (S.mainSpots.size() > 260) S.mainSpots.resize(260);
    } else {
        if (S.base < 0 && o.me >= 0 && o.me < (int)o.bases.size()) S.base = o.bases[o.me];
        rebuildWalk(o);
    }

    if (S.upgradeSince >= 0) {
        if (o.age != S.upgradeFromAge) S.upgradeSince = -1;
        else if (o.round - S.upgradeSince > 90) S.upgradeSince = -1;
    }

    for (int p = 0; p < N; ++p) gVis[p] = false;
    for (int p : o.visible) {
        if (p >= 0 && p < N) gVis[p] = true;
    }

    std::vector<const Unit*> ownU;
    std::vector<const Unit*> enemyU;
    std::vector<const Building*> ownB;
    std::vector<const Building*> enemyB;
    for (const auto& u : o.units) {
        if (u.team == o.me) ownU.push_back(&u);
        else if (u.hp > 0) enemyU.push_back(&u);
    }
    for (const auto& b : o.buildings) {
        if (b.team == o.me) ownB.push_back(&b);
        else if (b.hp > 0) enemyB.push_back(&b);
    }

    int nCol = 0, nBar = 0, nCastle = 0, nAcad = 0, nWork = 0, nTower = 0, nBeacon = 0;
    bool hasCastle = false, hasAcadDone = false;
    int baseHp = 0, baseMaxHp = 0;
    for (const auto* b : ownB) {
        if (b->hp <= 0) continue;
        if (b->kind == Collector) nCol++;
        else if (b->kind == Barracks) nBar++;
        else if (b->kind == Castle) { nCastle++; if (b->left == 0) hasCastle = true; }
        else if (b->kind == Academy) { nAcad++; if (b->left == 0) hasAcadDone = true; }
        else if (b->kind == Workshop) nWork++;
        else if (b->kind == Tower) nTower++;
        else if (b->kind == Beacon) nBeacon++;
        else if (b->kind == Base) { baseHp = b->hp; baseMaxHp = health[Base]; }
    }
    bool hasAcad = nAcad > 0;
    int fastOwn = 0;
    for (const auto* u : ownU) {
        if (u->kind == Scout || u->kind == Rider || u->kind == Knight) fastOwn++;
    }
    for (const auto* b : ownB) {
        if (b->hp <= 0 || b->left != 0) continue;
        if (!isProdKind(b->kind)) continue;
        if (b->training == Scout || b->training == Rider || b->training == Knight) fastOwn++;
    }

    bool enemyNearBase = false;
    int nearestEnemyBaseDist = BIG;
    if (S.base >= 0) {
        for (const auto* e : enemyU) {
            int d = distance(e->pos, S.base);
            if (d < nearestEnemyBaseDist) nearestEnemyBaseDist = d;
            if (d <= 12) enemyNearBase = true;
        }
    }
    bool baseDire = (nearestEnemyBaseDist <= 6) ||
                    (baseMaxHp > 0 && baseHp * 10 < baseMaxHp * 3 && nearestEnemyBaseDist <= 12);
    int eCav = 0, eArch = 0, eGun = 0, eMech = 0, eTank = 0, eInf = 0;
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 0) {
            for (const auto& u : o.units) {
                if (u.team == o.me) continue;
                switch (u.kind) {
                    case Knight: eCav += 2; break;
                    case Rider: eCav += 1; eArch += 1; break;
                    case Scout: eCav += 1; break;
                    case Archer: eArch += 2; break;
                    case Gunner: eGun += 2; break;
                    case Ballista: eMech += 2; break;
                    case Trebuchet: eMech += 2; break;
                    case Shield: eTank += 2; break;
                    case Medic: eTank += 1; break;
                    case Spear: eInf += 1; break;
                    case Sapper: eInf += 2; break;
                    default: break;
                }
            }
        } else {
            for (const auto& m : o.last_seen) {
                if (m.team == o.me) continue;
                if (o.round - m.round > 40) continue;
                switch (m.kind) {
                    case Knight: eCav += 2; break;
                    case Rider: eCav += 1; eArch += 1; break;
                    case Scout: eCav += 1; break;
                    case Archer: eArch += 2; break;
                    case Gunner: eGun += 2; break;
                    case Ballista: eMech += 2; break;
                    case Trebuchet: eMech += 2; break;
                    case Shield: eTank += 2; break;
                    case Medic: eTank += 1; break;
                    case Spear: eInf += 1; break;
                    case Sapper: eInf += 2; break;
                    default: break;
                }
            }
        }
    }
    int priorityKind = -1;
    {
        int vals[6] = {eCav, eArch, eGun, eMech, eTank, eInf};
        int best = 0;
        for (int i = 1; i < 6; ++i) if (vals[i] > vals[best]) best = i;
        int mx = vals[best];
        int second = 0;
        for (int i = 0; i < 6; ++i) if (i != best && vals[i] > second) second = vals[i];
        bool powderOn = (o.age >= 3 && (o.mask & (1 << Powder)));
        if (mx >= 2 && mx * 2 >= second * 3) {
            if (best == 0) priorityKind = Spear;
            else if (best == 1) priorityKind = Shield;
            else if (best == 2) priorityKind = Knight;
            else if (best == 3) priorityKind = (powderOn && eMech * 2 < mx * 3) ? Knight : Knight;
            else if (best == 4) priorityKind = powderOn ? Gunner : Knight;
            else priorityKind = powderOn ? Gunner : Archer;
        }
    }

    int age = o.age;
    bool busy = (S.upgradeSince >= 0);
    int nextTech = -1;
    if (age == 3 && o.research < 0) {
        int orderT[3];
        if (nCol >= 4) { orderT[0] = Mining; orderT[1] = Veterans; orderT[2] = Powder; }
        else { orderT[0] = Powder; orderT[1] = Veterans; orderT[2] = Mining; }
        for (int i = 0; i < 3; ++i) {
            int t = orderT[i];
            if ((o.mask & (1 << t)) == 0) { nextTech = t; break; }
        }
    }
    int nextTechPrice = (nextTech >= 0) ? tech_price(nextTech) : 0;

    int goalCost = 0;
    if (!busy && age == 1) {
        goalCost = 280;
    } else if (!busy && age == 2) {
        if (!hasCastle) {
            if (nBar >= 2 && (o.pop >= 12 || o.round >= 130)) goalCost = 260;
        } else {
            goalCost = 520;
        }
    } else if (age == 3) {
        if (!hasAcad) goalCost = 180;
        else if (o.research < 0 && nextTech >= 0) {
            if (o.mask == 0 || o.pop >= 16) goalCost = nextTechPrice;
        }
    }

    int money = o.money;
    int orders = 0;
    bool saving = false;
    if (!busy && goalCost > 0 && money < goalCost) saving = true;
    bool waitingAcad = (age == 3 && nAcad > 0 && !hasAcadDone && o.research < 0);
    if (waitingAcad && !enemyNearBase) saving = true;

    bool issuedUpgrade = false;
    if (!busy) {
        if (age == 1 && money >= 280) {
            c.upgrade();
            money -= 280;
            orders++;
            busy = true;
            issuedUpgrade = true;
            S.upgradeSince = o.round;
            S.upgradeFromAge = 1;
        } else if (age == 2 && hasCastle && money >= 520) {
            c.upgrade();
            money -= 520;
            orders++;
            busy = true;
            issuedUpgrade = true;
            S.upgradeSince = o.round;
            S.upgradeFromAge = 2;
        }
    }
    if (busy) saving = false;
    if (!saving) {
        S.lockMoney = 0;
        S.lockCost = -1;
    } else {
        if (S.lockCost != goalCost) {
            S.lockMoney = money;
            S.lockCost = goalCost;
        }
        int incUse = o.money - S.prevMoney + S.lastSpent;
        if (incUse < 1) incUse = 1;
        if (incUse > 80) incUse = 80;
        int pct = baseDire ? 45 : 82;
        int add = (incUse * pct) / 100;
        if (add < 1) add = 1;
        S.lockMoney += add;
        if (S.lockMoney > goalCost) S.lockMoney = goalCost;
        if (S.lockMoney > money) S.lockMoney = money;
    }

    bool issuedResearch = false;
    if (age == 3 && hasAcadDone && o.research < 0 && nextTech >= 0) {
        int price = tech_price(nextTech);
        if (price >= 0 && money >= price && o.can_research(nextTech)) {
            c.research(nextTech);
            money -= price;
            orders++;
            issuedResearch = true;
        }
    }

    std::vector<Pending> pending;
    auto pendingOk = [&](int kind, int pos, int ore) -> bool {
        int r = radius(kind);
        for (const auto& pb : pending) {
            int rr = radius(pb.kind);
            int gap = distance(pos, pb.pos) - r - rr;
            int lim = r ? r : rr;
            if (gap <= lim) return false;
            if (kind == Collector && pb.kind == Collector && ore == pb.ore) return false;
        }
        return true;
    };
    auto issueBuild = [&](int kind, int pos, int ore) -> bool {
        if (pos < 0 || !valid(pos)) return false;
        int pr = prices[kind];
        if (money < pr) return false;
        if (orders >= MAX_ORDERS) return false;
        if (!o.can_build(kind, pos, ore)) return false;
        if (!pendingOk(kind, pos, ore)) return false;
        c.build(kind, pos, ore);
        money -= pr;
        orders++;
        pending.push_back({kind, pos, ore});
        return true;
    };
    auto findAndBuildCollector = [&]() -> bool {
        if (money < prices[Collector]) return false;
        int bestQ = -1;
        int bestOre = -1;
        int bestScore = 1 << 30;
        for (const auto& ore : o.ores) {
            if (ore.left == 0) continue;
            if (ore.owner >= 0) continue;
            if (!valid(ore.pos)) continue;
            bool rich = (ore.pos < (int)o.tiles.size() && o.tiles[ore.pos] == '*');
            bool unknown = (ore.owner == -2);
            for (int q : neighbors(ore.pos)) {
                if (!gLand[q]) continue;
                if (!pendingOk(Collector, q, ore.pos)) continue;
                if (!o.can_build(Collector, q, ore.pos)) continue;
                int d = distance(q, S.base);
                int score = d * 10 + (rich ? -12 : 0) + (unknown ? 6 : 0);
                if (score < bestScore) {
                    bestScore = score;
                    bestQ = q;
                    bestOre = ore.pos;
                }
            }
        }
        if (bestQ >= 0) return issueBuild(Collector, bestQ, bestOre);
        return false;
    };
    auto findAndBuildBeacon = [&]() -> bool {
        if (money < prices[Beacon]) return false;
        int targetOre = -1;
        int targetDist = BIG;
        Field* reachF = getField(S.base, 2);
        for (const auto& ore : o.ores) {
            if (ore.left == 0) continue;
            if (ore.owner >= 0) continue;
            if (!valid(ore.pos)) continue;
            bool hasMine = false;
            for (const auto* b : ownB) {
                if (b->kind == Collector && b->ore == ore.pos) { hasMine = true; break; }
            }
            if (hasMine) continue;
            for (const auto& pb : pending) {
                if (pb.kind == Collector && pb.ore == ore.pos) { hasMine = true; break; }
            }
            if (hasMine) continue;
            bool landNb = false;
            int bestQd = BIG;
            for (int q : neighbors(ore.pos)) {
                if (gLand[q]) {
                    landNb = true;
                    if (reachF && reachF->d[q] < bestQd) bestQd = reachF->d[q];
                }
            }
            if (!landNb) continue;
            if (reachF && bestQd >= BIG) continue;
            int dBase = distance(ore.pos, S.base);
            if (dBase > 12) continue;
            if (dBase < targetDist) { targetDist = dBase; targetOre = ore.pos; }
        }
        if (targetOre < 0) return false;
        int curMin = BIG;
        for (const auto* b : ownB) {
            if (b->hp <= 0 || b->left != 0) continue;
            if (!extends(b->kind)) continue;
            int d = distance(b->pos, targetOre);
            if (d < curMin) curMin = d;
        }
        int bestP = -1;
        long long bestScore = (1LL << 60);
        for (int p = 0; p < N; ++p) {
            if (!gLand[p]) continue;
            int dOre = distance(p, targetOre);
            if (dOre < 2 || dOre > 12) continue;
            if (dOre >= curMin) continue;
            bool nearExt = false;
            for (const auto* b : ownB) {
                if (b->hp <= 0 || b->left != 0) continue;
                if (!extends(b->kind)) continue;
                int gap = distance(p, b->pos) - radius(b->kind);
                if (gap > 0 && gap <= 5) { nearExt = true; break; }
            }
            if (!nearExt) continue;
            bool feas = false;
            for (int q : neighbors(targetOre)) {
                if (!gLand[q]) continue;
                int dq = distance(q, p);
                if (dq >= 1 && dq <= 5) { feas = true; break; }
            }
            if (!feas) continue;
            if (!pendingOk(Beacon, p, -1)) continue;
            if (!o.can_build(Beacon, p, -1)) continue;
            long long score = (long long)dOre * 1000 + distance(p, S.base);
            if (score < bestScore) { bestScore = score; bestP = p; }
        }
        if (bestP >= 0) return issueBuild(Beacon, bestP, -1);
        return false;
    };
    auto findAndBuildMain = [&](int kind) -> bool {
        if (money < prices[kind]) return false;
        int best = -1;
        long long bestScore = (1LL << 60);
        for (int p : S.mainSpots) {
            if (!pendingOk(kind, p, -1)) continue;
            if (!o.can_build(kind, p, -1)) continue;
            long score;
            if (kind == Workshop) {
                int nearest = BIG;
                for (const auto* b : ownB) {
                    if (b->hp <= 0) continue;
                    if (b->kind == Barracks || b->kind == Castle) {
                        int d = distance(p, b->pos);
                        if (d < nearest) nearest = d;
                    }
                }
                score = (long)nearest * 100 + distance(p, S.base);
                if (nearest <= 4) { best = p; break; }
            } else {
                score = distance(p, S.base);
                if (best < 0 || score < bestScore) { bestScore = score; best = p; }
                break;
            }
            if (score < bestScore) { bestScore = score; best = p; }
        }
        if (best >= 0) return issueBuild(kind, best, -1);
        return false;
    };

    int tCol = 0, tBar = 0, tWork = 0, tCastle = 0, tAcad = 0;
    if (!saving) {
        if (age == 1) {
            if (busy) { tBar = 1; tCol = 0; }
        } else if (age == 2) {
            if (!hasCastle) {
                tBar = 2; tCol = 2; tCastle = 1;
            } else if (busy) {
                tBar = 3; tCol = nCol; tWork = 0;
            } else {
                tBar = 2; tCol = 2; tWork = 0;
            }
        } else {
            if (o.research >= 0 || issuedResearch || (hasAcadDone && nextTech < 0)) {
                tBar = 5; tCol = 8; tWork = 1;
            } else if (!hasAcad) {
                tAcad = 1;
            }
        }
    }
    if (baseDire) {
        tWork = 0;
        if (nCol < tCol) tCol = nCol;
        if (nBar < tBar) tBar = nBar;
    }
    if (!saving) {
        if (age == 3 && nAcad == 0 && tAcad > 0 && money >= prices[Academy]) {
            if (findAndBuildMain(Academy)) nAcad++;
        }
        if (nBar < tBar && money >= prices[Barracks]) {
            if (findAndBuildMain(Barracks)) nBar++;
        }
        if (tCastle > 0 && nCastle == 0 && nBar >= 2 && (o.pop >= 12 || o.round >= 130) && money >= prices[Castle]) {
            if (findAndBuildMain(Castle)) nCastle++;
        }
        if (!baseDire && age == 3 && tCastle == 0 && nCastle < 2 && nBar >= 3 && money >= prices[Castle] + 60) {
            if (findAndBuildMain(Castle)) nCastle++;
        }
        if (!baseDire && age == 3 && tCastle == 0 && nCastle >= 2 && nCastle < 3 && nBar >= 5 && money >= prices[Castle] + 200) {
            if (findAndBuildMain(Castle)) nCastle++;
        }
        bool needFastEarly = (age == 2 && !busy && !hasCastle && fastOwn < 3 && o.round < 100);
        if (!needFastEarly && o.round >= S.nextEcoRound) {
            bool builtEco = false;
            while (nCol < tCol && money >= prices[Collector]) {
                if (findAndBuildCollector()) { nCol++; builtEco = true; }
                else break;
            }
            if (!builtEco && nCol < tCol && money >= prices[Collector] && nBeacon < 2) {
                if (findAndBuildBeacon()) { nBeacon++; builtEco = true; }
            }
            if (builtEco) S.nextEcoRound = o.round + 6;
        }
        if (nWork < tWork && money >= prices[Workshop]) {
            if (findAndBuildMain(Workshop)) nWork++;
        }
    }

    int targetPop = 0;
    if (age == 1) {
        targetPop = busy ? 4 : 0;
    } else if (age == 2) {
        if (busy) targetPop = 16;
        else if (saving) {
            targetPop = baseDire ? 26 : 16;
            if (!hasCastle && fastOwn < 3 && o.round < 110) {
                int need = o.pop + (3 - fastOwn);
                if (targetPop < need) targetPop = need;
            }
        } else targetPop = 16;
    } else {
        if (saving) targetPop = baseDire ? 40 : 22;
        else targetPop = o.cap;
    }
    if (enemyNearBase && baseDire) {
        int urgent = (age >= 3) ? 40 : ((age == 2) ? 22 : 10);
        urgent = std::min(urgent, o.cap);
        if (targetPop < urgent) targetPop = urgent;
    } else if (enemyNearBase && !saving) {
        int urgent = (age >= 3) ? 36 : ((age == 2) ? 16 : 10);
        urgent = std::min(urgent, o.cap);
        if (targetPop < urgent) targetPop = urgent;
    }

    int virtualPop = o.pop;
    int fastCount = fastOwn;
    int nMedic = 0, nBallista = 0, nTreb = 0;
    for (const auto* u : ownU) {
        if (u->kind == Medic) nMedic++;
        else if (u->kind == Ballista) nBallista++;
        else if (u->kind == Trebuchet) nTreb++;
    }
    for (const auto* b : ownB) {
        if (b->hp <= 0 || b->left != 0) continue;
        if (!isProdKind(b->kind)) continue;
        if (b->training == Medic) nMedic++;
        else if (b->training == Ballista) nBallista++;
        else if (b->training == Trebuchet) nTreb++;
    }
    int spendAvail = money - S.lockMoney;
    if (!saving) spendAvail = money;
    if (spendAvail < 0) spendAvail = 0;
    auto pickKind = [&](int fastCnt) -> int {
        if (age == 1 && fastCnt < 1) {
            if (spendAvail >= prices[Scout]) return Scout;
            return -1;
        }
        if (age == 2 && fastCnt < 3) {
            if (spendAvail >= prices[Knight]) return Knight;
            if (fastCnt < 1 && spendAvail >= prices[Scout]) return Scout;
            return -1;
        }
        {
            int par = S.pickParity;
            S.pickParity++;
            int mod = 3;
            if (priorityKind == Spear || priorityKind == Shield || priorityKind == Archer) mod = 2;
            if (par % mod == 0 && priorityKind >= 0 && o.unlocked(priorityKind)) {
                int pc = prices[priorityKind];
                if (pc <= spendAvail) return priorityKind;
            }
        }
        static const int rot1[6] = {Spear, Shield, Archer, Spear, Archer, Shield};
        static const int rot2[12] = {Knight, Shield, Archer, Knight, Spear, Rider, Knight, Shield, Archer, Knight, Medic, Spear};
        static const int rot3n[12] = {Knight, Trebuchet, Spear, Ballista, Knight, Medic, Rider, Shield, Archer, Trebuchet, Knight, Spear};
        static const int rot3p[12] = {Gunner, Knight, Spear, Ballista, Trebuchet, Shield, Gunner, Knight, Medic, Ballista, Trebuchet, Gunner};
        const int* arr = rot1;
        int len = 6;
        if (age == 2) { arr = rot2; len = 12; }
        else if (age >= 3) {
            if (o.mask & (1 << Powder)) { arr = rot3p; len = 12; }
            else { arr = rot3n; len = 12; }
        }
        for (int attempt = 0; attempt < len; ++attempt) {
            int kind = arr[S.rot % len];
            if (!o.unlocked(kind)) { S.rot++; continue; }
            if (kind == Medic && nMedic >= 2) { S.rot++; continue; }
            if (kind == Ballista && nBallista >= 5) { S.rot++; continue; }
            if (kind == Trebuchet && nTreb >= 4) { S.rot++; continue; }
            int cost = prices[kind];
            if (cost <= spendAvail) { S.rot++; return kind; }
            if (kind == Trebuchet) return -1;
            S.rot++;
            if (cost > 100) continue;
        }
        return -1;
    };
    for (const auto* b : ownB) {
        if (b->hp <= 0) continue;
        if (b->left != 0) continue;
        if (!isProdKind(b->kind)) continue;
        if (virtualPop >= targetPop) break;
        if (spendAvail <= 0) break;
        int q = b->queue;
        int issuedHere = 0;
        while (q < 5 && virtualPop < targetPop && issuedHere < 5) {
            if (spendAvail <= 0) break;
            int kind = pickKind(fastCount);
            if (kind < 0) break;
            int cost = prices[kind];
            if (spendAvail < cost) break;
            int w = weight(kind);
            if (virtualPop + w > o.cap) break;
            if (orders >= MAX_ORDERS) break;
            c.train(b->id, kind);
            money -= cost;
            spendAvail -= cost;
            virtualPop += w;
            q++;
            issuedHere++;
            orders++;
            if (kind == Scout || kind == Rider || kind == Knight) fastCount++;
            else if (kind == Medic) nMedic++;
            else if (kind == Ballista) nBallista++;
            else if (kind == Trebuchet) nTreb++;
        }
    }

    for (int p = 0; p < N; ++p) { gOcc[p] = false; gClaim[p] = false; }
    for (const auto* u : ownU) if (valid(u->pos)) gOcc[u->pos] = true;
    for (const auto* e : enemyU) if (valid(e->pos)) gOcc[e->pos] = true;

    std::vector<int> eBasePos;
    for (int i = 0; i < (int)o.bases.size() && i < (int)o.alive.size(); ++i) {
        if (i == o.me || !o.alive[i]) continue;
        if (valid(o.bases[i])) eBasePos.push_back(o.bases[i]);
    }
    int primaryBase = -1;
    if (!eBasePos.empty()) {
        int bestD = BIG;
        for (int bp : eBasePos) {
            int ref = S.base;
            if (!valid(ref) && !ownU.empty()) ref = ownU[0]->pos;
            int d = distance(bp, ref);
            if (d < bestD) { bestD = d; primaryBase = bp; }
        }
    }

    std::vector<const Unit*> threats;
    if (S.base >= 0) {
        for (const auto* e : enemyU) {
            if (distance(e->pos, S.base) <= 6) threats.push_back(e);
        }
        std::sort(threats.begin(), threats.end(), [&](const Unit* a, const Unit* b) {
            return distance(a->pos, S.base) < distance(b->pos, S.base);
        });
    }
    int threatCount = (int)threats.size();
    int recallRadius = (threatCount >= 3 || (baseMaxHp > 0 && baseHp * 2 < baseMaxHp)) ? 30 : 16;

    int n = (int)ownU.size();
    std::vector<int> roleTarget(n, -1);
    std::vector<int> roleSeed(n, 0);
    std::vector<int> roleUnitId(n, -1);
    std::vector<char> assigned(n, 0);
    std::vector<char> roleMainPush(n, 0);

    if (!threats.empty() && S.base >= 0) {
        std::vector<int> cand;
        for (int i = 0; i < n; ++i) {
            const Unit* u = ownU[i];
            if (u->kind == Medic) continue;
            int db = distance(u->pos, S.base);
            if (db > recallRadius) continue;
            cand.push_back(i);
        }
        std::sort(cand.begin(), cand.end(), [&](int a, int b) {
            const Unit* ua = ownU[a];
            const Unit* ub = ownU[b];
            bool fa = (ua->kind == Scout || ua->kind == Rider || ua->kind == Knight);
            bool fb = (ub->kind == Scout || ub->kind == Rider || ub->kind == Knight);
            if (fa != fb) return !fa;
            int da = distance(ua->pos, S.base);
            int db = distance(ub->pos, S.base);
            if (da != db) return da < db;
            return a < b;
        });
        int defenseNeed = (int)threats.size() * 2 + 4;
        if (defenseNeed > (int)cand.size()) defenseNeed = (int)cand.size();
        for (int k = 0; k < defenseNeed; ++k) {
            int i = cand[k];
            int bestJ = -1;
            int bestD = BIG;
            for (int j = 0; j < (int)threats.size(); ++j) {
                int d = distance(ownU[i]->pos, threats[j]->pos);
                if (d < bestD) { bestD = d; bestJ = j; }
            }
            if (bestJ >= 0) {
                roleTarget[i] = threats[bestJ]->pos;
                roleSeed[i] = 0;
                roleUnitId[i] = threats[bestJ]->id;
                assigned[i] = 1;
            }
        }
    }

    int shrineAssigned = 0;
    int maxShrineUnits = 3 + n / 3;
    if (maxShrineUnits > 14) maxShrineUnits = 14;
    if (maxShrineUnits > n) maxShrineUnits = n;
    for (size_t si = 0; si < o.sites.size() && si < 3; ++si) {
        const Site& s = o.sites[si];
        int enemyNear = 0, enemyClose = 0;
        int threatPos = -1, threatId = -1, threatD = BIG;
        for (const auto* e : enemyU) {
            int d1 = distance(e->pos, s.pos);
            int d2 = (s.second >= 0) ? distance(e->pos, s.second) : BIG;
            int dd = std::min(d1, d2);
            if (dd <= 2) enemyNear++;
            if (dd <= 6) {
                enemyClose++;
                if (dd < threatD) { threatD = dd; threatPos = e->pos; threatId = e->id; }
            }
        }
        int ownClose = 0;
        for (int i = 0; i < n; ++i) {
            int d1 = distance(ownU[i]->pos, s.pos);
            int d2 = (s.second >= 0) ? distance(ownU[i]->pos, s.second) : BIG;
            if (std::min(d1, d2) <= 4) ownClose++;
        }
        int myD = (S.base >= 0) ? distance(s.pos, S.base) : BIG;
        int eD = BIG;
        for (int i = 0; i < (int)o.bases.size() && i < (int)o.alive.size(); ++i) {
            if (i == o.me || !o.alive[i]) continue;
            int d = distance(s.pos, o.bases[i]);
            if (d < eD) eD = d;
        }
        bool favored = (myD <= eD + 2);
        bool allowRemote = !saving || (s.owner == -1 && enemyNear == 0);
        int want = 0;
        if (s.owner == o.me) {
            want = 1;
            if (enemyClose > 0) want = 2;
            if (enemyNear > 0 || enemyClose >= 2) {
                int w2 = 1 + enemyNear * 2;
                if (enemyClose > w2) w2 = enemyClose;
                if (w2 > 6) w2 = 6;
                if (w2 > want) want = w2;
            }
            int cap = n - 3;
            if (cap < 1) cap = 1;
            if (want > cap) want = cap;
        } else if (s.owner == -1) {
            want = (n >= 4) ? 2 : 1;
            if (enemyNear > 0) {
                want = 2 + enemyNear;
                if (want > 4) want = 4;
                if (n < want) want = (n >= 2) ? (n - 1) : 1;
            } else if (enemyClose > 0) {
                want = (n >= 7) ? 3 : 2;
                if (n < want) want = 2;
            }
        } else {
            if (enemyNear == 0 && enemyClose == 0) {
                want = (n >= 8) ? 1 : 0;
            } else if (enemyNear > 0) {
                want = 2 + enemyNear;
                if (want > 6) want = 6;
                if (n < 12 || n < want * 2) want = 0;
            } else {
                want = (n >= 10) ? 1 : 0;
                if (n < want * 2) want = 0;
            }
        }
        if (ownClose > 0 && want < 1) want = 1;
        if (want > 6) want = 6;
        if (want == 0) continue;
        bool chase = (threatPos >= 0 && (threatD <= 3 || (n >= 10 && enemyClose <= 2)));
        int siteAssignedHere = 0;
        {
            std::vector<int> cand;
            for (int i = 0; i < n; ++i) {
                if (assigned[i]) continue;
                const Unit* u = ownU[i];
                if (u->kind == Medic) continue;
                int d1 = distance(u->pos, s.pos);
                int d2 = (s.second >= 0) ? distance(u->pos, s.second) : BIG;
                bool intentHere = false;
                auto iit = gSiteIntent.find(u->id);
                if (iit != gSiteIntent.end() && iit->second == (int)si) intentHere = true;
                if (std::min(d1, d2) <= 4 || intentHere) cand.push_back(i);
            }
            std::sort(cand.begin(), cand.end(), [&](int a, int b) {
                int da = std::min(distance(ownU[a]->pos, s.pos), (s.second >= 0) ? distance(ownU[a]->pos, s.second) : BIG);
                int dbv = std::min(distance(ownU[b]->pos, s.pos), (s.second >= 0) ? distance(ownU[b]->pos, s.second) : BIG);
                if (da != dbv) return da < dbv;
                return a < b;
            });
            for (int idx : cand) {
                if (siteAssignedHere >= want) break;
                if (shrineAssigned >= maxShrineUnits) break;
                if (chase) {
                    roleTarget[idx] = threatPos;
                    roleSeed[idx] = 0;
                    roleUnitId[idx] = threatId;
                } else {
                    roleTarget[idx] = s.pos;
                    roleSeed[idx] = 1;
                    roleUnitId[idx] = -1;
                }
                assigned[idx] = 1;
                siteAssignedHere++;
                shrineAssigned++;
            }
        }
        bool remoteBlocked = (!allowRemote) || (s.owner != o.me && o.round < S.siteCool[si]);
        while (!remoteBlocked && siteAssignedHere < want && shrineAssigned < maxShrineUnits) {
            int best = -1;
            int bestScore = BIG;
            for (int i = 0; i < n; ++i) {
                if (assigned[i]) continue;
                const Unit* u = ownU[i];
                if (u->kind == Medic || u->kind == Ballista || u->kind == Trebuchet) continue;
                int d = distance(u->pos, s.pos);
                if (s.second >= 0) d = std::min(d, distance(u->pos, s.second));
                int score = d * 4;
                if (s.owner == o.me) {
                    if (u->kind == Knight) score -= 20;
                    else if (u->kind == Shield) score -= 14;
                    else if (u->kind == Rider || u->kind == Gunner) score -= 10;
                    else if (u->kind == Archer) score -= 6;
                    else if (u->kind == Scout) score += 10;
                } else if (s.owner == -1) {
                    if (u->kind == Scout || u->kind == Rider) score -= 20;
                    else if (u->kind == Knight) score -= 10;
                } else {
                    if (u->kind == Knight) score -= 24;
                    else if (u->kind == Rider) score -= 14;
                    else if (u->kind == Shield) score -= 8;
                    else if (u->kind == Archer) score -= 4;
                    else if (u->kind == Scout) score += 6;
                }
                if (score < bestScore) { bestScore = score; best = i; }
            }
            if (best < 0) break;
            if (chase) {
                roleTarget[best] = threatPos;
                roleSeed[best] = 0;
                roleUnitId[best] = threatId;
            } else {
                roleTarget[best] = s.pos;
                roleSeed[best] = 1;
                roleUnitId[best] = -1;
            }
            gSiteIntent[ownU[best]->id] = (int)si;
            if (s.owner != o.me) {
                if (s.owner == -1) S.siteCool[si] = o.round + 12;
                else S.siteCool[si] = o.round + 30;
            }
            assigned[best] = 1;
            siteAssignedHere++;
            shrineAssigned++;
        }
    }

    bool pushMode = false;
    if (age >= 3 && primaryBase >= 0) {
        if (!S.pushing) {
            if ((n >= 15 && !(baseMaxHp > 0 && baseHp * 10 < baseMaxHp * 4)) || n >= 22) S.pushing = true;
        } else {
            if (n <= 8 || (baseMaxHp > 0 && baseHp * 100 < baseMaxHp * 25)) S.pushing = false;
        }
        pushMode = S.pushing;
    } else {
        S.pushing = false;
    }
    int guardWant = 0;
    if (pushMode) {
        guardWant = n / 8;
        if (guardWant < 1) guardWant = 1;
        if (guardWant > 3) guardWant = 3;
    }
    for (int g = 0; g < guardWant; ++g) {
        if (S.base < 0) break;
        int best = -1;
        int bestD = BIG;
        for (int i = 0; i < n; ++i) {
            if (assigned[i]) continue;
            const Unit* u = ownU[i];
            if (u->kind == Medic || u->kind == Ballista || u->kind == Trebuchet) continue;
            int d = distance(u->pos, S.base);
            if (d < bestD) { bestD = d; best = i; }
        }
        if (best < 0) break;
        roleTarget[best] = S.base;
        roleSeed[best] = 2;
        roleUnitId[best] = -1;
        assigned[best] = 1;
    }

    for (int i = 0; i < n; ++i) {
        if (assigned[i]) continue;
        const Unit* u = ownU[i];
        if (u->kind == Medic) continue;
        if (pushMode) {
            int eng = ranges[u->kind] + 2;
            if (eng < 4) eng = 4;
            if (eng > 7) eng = 7;
            const Unit* bestE = nullptr;
            int bestD = BIG;
            for (const auto* e : enemyU) {
                int d = distance(u->pos, e->pos);
                if (d <= eng && d < bestD) { bestD = d; bestE = e; }
            }
            if (bestE != nullptr) {
                roleTarget[i] = bestE->pos;
                roleSeed[i] = 0;
                roleUnitId[i] = bestE->id;
            } else {
                roleTarget[i] = primaryBase;
                roleSeed[i] = 2;
                roleUnitId[i] = -1;
                roleMainPush[i] = 1;
            }
        } else if (S.base >= 0) {
            roleTarget[i] = S.base;
            roleSeed[i] = 4;
            roleUnitId[i] = -1;
        }
    }

    double avgPushDist = 0.0;
    int pushCount = 0;
    if (primaryBase >= 0) {
        for (int i = 0; i < n; ++i) {
            if (roleMainPush[i]) {
                avgPushDist += distance(ownU[i]->pos, primaryBase);
                pushCount++;
            }
        }
        if (pushCount > 0) avgPushDist /= pushCount;
    }
    for (int i = 0; i < n; ++i) {
        const Unit* u = ownU[i];
        int kind = u->kind;
        int pos = u->pos;
        if (!valid(pos)) continue;
        int lastPos = -1;
        {
            auto it = gLastPos.find(u->id);
            if (it != gLastPos.end()) lastPos = it->second;
        }
        gLastPos[u->id] = pos;
        int rng = ranges[kind];
        if ((o.mask & (1 << Powder)) && (kind == Archer || kind == Rider || kind == Gunner)) rng++;
        if (kind == Medic) {
            bool healNow = false;
            const Unit* nearDmg = nullptr;
            int nearDmgD = BIG;
            for (int j = 0; j < n; ++j) {
                const Unit* a = ownU[j];
                int mh = maxHpOf(a->kind, o.mask);
                if (a->hp < mh) {
                    int d = distance(pos, a->pos);
                    if (d <= 2) healNow = true;
                    if (d < nearDmgD) { nearDmgD = d; nearDmg = a; }
                }
            }
            if (healNow) continue;
            int tgt = -1;
            int sr = 2;
            if (nearDmg != nullptr && nearDmgD <= 10) {
                tgt = nearDmg->pos;
                sr = 2;
            } else {
                int bestD = BIG;
                for (int j = 0; j < n; ++j) {
                    if (j == i) continue;
                    const Unit* a = ownU[j];
                    if (a->kind == Medic) continue;
                    int d = distance(pos, a->pos);
                    if (d < bestD) { bestD = d; tgt = a->pos; }
                }
                sr = 3;
                if (tgt < 0) tgt = primaryBase;
            }
            if (tgt >= 0 && distance(pos, tgt) > sr) {
                Field* f = getField(tgt, sr, 1);
                if (!f || (int)f->d[pos] >= BIG) {
                    Field* g = getField(tgt, sr, 0);
                    if (g && (int)g->d[pos] < BIG) f = g;
                    else {
                        Field* a = getField(tgt, sr, 2);
                        if (a) f = a;
                    }
                }
                if (f) {
                    int p1 = -1, p2 = -1;
                    int st = chooseNext(f, pos, 1, lastPos, p1, p2);
                    if (st > 0 && p1 >= 0 && orders < MAX_ORDERS) {
                        c.step(u->id, p1);
                        orders++;
                    }
                }
            }
            continue;
        }
        bool inRange = false;
        for (const auto* e : enemyU) {
            if (distance(pos, e->pos) <= rng) {
                if (rng <= 1 || hasLOS(o, pos, e->pos)) { inRange = true; break; }
            }
        }
        if (!inRange) {
            for (const auto* b : enemyB) {
                if (b->hp <= 0) continue;
                int eff = distance(pos, b->pos) - radius(b->kind);
                if (eff <= rng) {
                    if (rng <= 1 || hasLOS(o, pos, b->pos)) { inRange = true; break; }
                }
            }
        }
        if (!inRange && primaryBase >= 0 && gVis[primaryBase]) {
            if (distance(pos, primaryBase) - 1 <= rng && (rng <= 1 || hasLOS(o, pos, primaryBase))) inRange = true;
        }
        if (inRange) {
            if (orders < 400) {
                if (kind == Trebuchet || kind == Ballista || kind == Sapper || kind == Knight || kind == Shield || kind == Spear) {
                    const Building* siegeT = nullptr;
                    if (kind == Trebuchet || kind == Ballista || kind == Sapper) {
                        int bestEff = BIG;
                        for (const auto* b : enemyB) {
                            if (b->hp <= 0) continue;
                            if (b->kind != Base) continue;
                            int eff = distance(pos, b->pos) - radius(b->kind);
                            if (eff <= rng && (rng <= 1 || hasLOS(o, pos, b->pos))) {
                                if (eff < bestEff) { bestEff = eff; siegeT = b; }
                            }
                        }
                    }
                    if (siegeT != nullptr) {
                        c.attack(u->id, siegeT->id);
                        orders++;
                        continue;
                    }
                }
                const Unit* bestT = nullptr;
                int bestScore = -100000;
                for (const auto* e : enemyU) {
                    if (distance(pos, e->pos) > rng) continue;
                    if (rng > 1 && !hasLOS(o, pos, e->pos)) continue;
                    int tw = 2;
                    switch (e->kind) {
                        case Ballista: case Trebuchet: tw = 10; break;
                        case Gunner: tw = 8; break;
                        case Medic: tw = 6; break;
                        case Archer: tw = 5; break;
                        case Rider: case Knight: tw = 4; break;
                        case Shield: case Spear: tw = 3; break;
                        default: tw = 2; break;
                    }
                    if (counterDamage(kind, e->kind, 100) > 100) tw += 8;
                    int sc = tw * 100 - e->hp / 2;
                    if (sc > bestScore) { bestScore = sc; bestT = e; }
                }
                if (bestT != nullptr) {
                    c.attack(u->id, bestT->id);
                    orders++;
                }
            }
            continue;
        }

        int moveTgt = roleTarget[i];
        int moveSeed = roleSeed[i];
        int moveEid = roleUnitId[i];
        bool aggroOverride = false;
        if (moveEid < 0) {
            int aggro = rng + 3;
            if (rng <= 1) aggro = 6;
            if (kind == Knight) aggro = 7;
            if (kind == Ballista || kind == Trebuchet) aggro = rng + 1;
            if (aggro > 10) aggro = 10;
            const Unit* bestE = nullptr;
            int bestD = BIG;
            for (const auto* e : enemyU) {
                int d = distance(pos, e->pos);
                if (d <= aggro && d < bestD) { bestD = d; bestE = e; }
            }
            if (bestE != nullptr) {
                moveTgt = bestE->pos;
                moveSeed = 0;
                moveEid = bestE->id;
                aggroOverride = true;
            } else {
                const Building* bestB = nullptr;
                int bestEff = BIG;
                for (const auto* b : enemyB) {
                    if (b->hp <= 0) continue;
                    int eff = distance(pos, b->pos) - radius(b->kind);
                    if (eff <= aggro && eff < bestEff) { bestEff = eff; bestB = b; }
                }
                if (bestB != nullptr) {
                    moveTgt = bestB->pos;
                    moveSeed = radius(bestB->kind) + 1;
                    aggroOverride = true;
                }
            }
        }
        if (!aggroOverride && roleMainPush[i] && pushCount > 1 && primaryBase >= 0) {
            int dT = distance(pos, primaryBase);
            if (dT > 10 && (double)dT + 5.0 < avgPushDist) continue;
        }

        int enemyId = moveEid;
        const Unit* tgtE = nullptr;
        if (enemyId >= 0) {
            for (const auto* e : enemyU) if (e->id == enemyId) { tgtE = e; break; }
        }
        if (tgtE != nullptr && (kind == Knight || kind == Rider)) {
            int d = distance(pos, tgtE->pos);
            if (kind == Rider && d <= rng + 1) {
                int best = -1;
                int bestD = BIG;
                for (int nb : neighbors(pos)) {
                    if (!gWalk[nb] || gOcc[nb] || gClaim[nb]) continue;
                    int dd = distance(nb, tgtE->pos);
                    if (dd <= rng && dd < bestD) { bestD = dd; best = nb; }
                }
                if (best >= 0 && hasLOS(o, best, tgtE->pos)) {
                    gClaim[best] = true;
                    if (orders + 2 <= MAX_ORDERS) {
                        c.step_attack(u->id, best, tgtE->id);
                        orders += 2;
                        continue;
                    }
                }
            } else if (kind == Knight && d >= 2 && d <= 3) {
                int p1 = -1, p2 = -1;
                int cur = pos;
                for (int s = 0; s < 2; ++s) {
                    int best = -1;
                    int bestD = BIG;
                    for (int nb : neighbors(cur)) {
                        if (!gWalk[nb] || gOcc[nb] || gClaim[nb]) continue;
                        if (nb == pos) continue;
                        int dd = distance(nb, tgtE->pos);
                        if (dd < bestD) { bestD = dd; best = nb; }
                    }
                    if (best < 0) break;
                    if (s == 0) p1 = best; else p2 = best;
                    if (bestD <= 1) break;
                    cur = best;
                }
                int endPos = (p2 >= 0) ? p2 : p1;
                if (endPos >= 0 && distance(endPos, tgtE->pos) <= 1) {
                    char tt = (endPos < (int)o.tiles.size()) ? o.tiles[endPos] : '#';
                    if (tt != '~' && tt != 'T') {
                        gClaim[p1] = true;
                        if (p2 >= 0) gClaim[p2] = true;
                        if (orders + 2 <= MAX_ORDERS) {
                            if (p2 >= 0) c.step_attack(u->id, p1, tgtE->id, p2);
                            else c.step_attack(u->id, p1, tgtE->id);
                            orders += 2;
                            continue;
                        }
                    }
                }
            }
        }

        int tgt = moveTgt;
        int sr = moveSeed;
        if (tgt < 0 || !valid(tgt)) continue;
        Field* f = getField(tgt, sr, 1);
        if (!f || (int)f->d[pos] >= BIG) {
            Field* g = getField(tgt, sr, 0);
            if (g && (int)g->d[pos] < BIG) f = g;
            else {
                Field* a = getField(tgt, sr, 2);
                if (a) f = a;
            }
        }
        if (!f) continue;
        if ((int)f->d[pos] == 0) continue;
        int speed = fast(kind) ? 2 : 1;
        int p1 = -1, p2 = -1;
        int st = chooseNext(f, pos, speed, lastPos, p1, p2);
        if (st > 0 && p1 >= 0 && orders < MAX_ORDERS) {
            if (st >= 2 && p2 >= 0) c.step(u->id, p1, p2);
            else c.step(u->id, p1);
            orders++;
        }
    }
    S.prevMoney = o.money;
    S.lastSpent = o.money - money;
    if (S.lastSpent < 0) S.lastSpent = 0;
}
