#include "arena_sdk.hpp"
#include <unordered_map>
#include <unordered_set>
#include <queue>
#include <cmath>
using namespace arena;
using std::vector; using std::unordered_map; using std::unordered_set; using std::queue;
using std::string; using std::to_string; using std::sort; using std::min; using std::max;
using std::pair; using std::abs; using std::move;

namespace {
const int INF = 1000000000;

bool isBio(int k) {
    return (k >= Spear && k <= Rider && k != Ballista) || k == Gunner;
}
int effRange(int k, int mask) {
    int r = ranges[k];
    if ((mask & (1 << Powder)) && (k == Archer || k == Rider || k == Gunner)) r++;
    return r;
}
int bDistWeight(int k) {
    switch (k) {
        case Base: return 100;
        case Castle: return 80;
        case Barracks: return 65;
        case Academy: return 55;
        case Collector: return 50;
        case Tower: return 35;
        case Workshop: return 30;
        default: return 10;
    }
}

struct BadTrainKey {
    int b, u;
    bool operator==(const BadTrainKey& o) const { return b == o.b && u == o.u; }
};
struct BadTrainHash {
    size_t operator()(const BadTrainKey& k) const { return (size_t)k.b * 131 + k.u; }
};

int g_lastRound = -1;
vector<Order> g_lastOrders;
unordered_set<BadTrainKey, BadTrainHash> g_badTrain;
int g_upgradeFailRound = -100;
double g_milWallet = 60.0;
int g_totalTrainIssued = 0;
int g_dbgReserve = -1;

struct PlannedBld { int pos, kind; };

struct Ctx {
    const Obs* o;
    Commands* c;
    vector<char> land;
    vector<char> open;
    vector<int> unitAt;
    vector<int> resAt;
    vector<int> bAt;
    unordered_map<long long, vector<int>> fields;
    vector<int> myBasePos;
    int primaryBase = -1;
    vector<PlannedBld> planned;
    unordered_set<int> plannedOre;
    int simMoney = 0;
    int simPop = 0;

    void init(const Obs& obs, Commands& cmd) {
        o = &obs; c = &cmd;
        land.assign(2500, 0); open.assign(2500, 0);
        unitAt.assign(2500, -1); resAt.assign(2500, -1); bAt.assign(2500, -1);
        simMoney = o->money; simPop = o->pop;
        for (int p = 0; p < 2500; p++) land[p] = walkableTerrain(o->tiles[p]) ? 1 : 0;
        for (auto& u : o->units) unitAt[u.pos] = u.id;
        for (auto& b : o->buildings) {
            int r = radius(b.kind);
            bool ownWall = (b.team == o->me && b.kind == Wall && b.left == 0);
            for (int y = max(0, b.pos / 50 - 3); y <= min(49, b.pos / 50 + 3); y++)
                for (int x = max(0, b.pos % 50 - 4); x <= min(49, b.pos % 50 + 4); x++) {
                    int p = y * 50 + x;
                    if (distance(p, b.pos) <= r) {
                        bAt[p] = b.id;
                        open[p] = ownWall ? 1 : 0;
                    }
                }
            if (b.team == o->me && b.kind == Base) {
                myBasePos.push_back(b.pos);
                if (primaryBase < 0) primaryBase = b.pos;
            }
        }
        for (size_t i = 0; i < o->bases.size(); i++) {
            if (i < o->alive.size() && !o->alive[i]) continue;
            int bp = o->bases[i];
            bool mine = false;
            for (int mb : myBasePos) if (mb == bp) mine = true;
            if (mine) continue;
            for (auto& nb : neighbors(bp)) open[nb] = 2;
            open[bp] = 2;
        }
        for (int p = 0; p < 2500; p++) if (land[p] && bAt[p] < 0 && open[p] != 2) open[p] = 1;
        for (int p = 0; p < 2500; p++) if (open[p] == 2) open[p] = 0;
        if (primaryBase < 0 && !myBasePos.empty()) primaryBase = myBasePos[0];
    }

    bool passable(int p) const { return p >= 0 && p < 2500 && land[p] && open[p]; }

    int minDistToMyBase(int p) const {
        int d = 9999;
        for (int b : myBasePos) d = min(d, distance(p, b));
        return d;
    }

    const vector<int>& getField(int c1, int c2, int ring) {
        long long key = (long long)c1 * 1000000LL + (long long)(c2 + 1) * 1000LL + ring;
        auto it = fields.find(key);
        if (it != fields.end()) return it->second;
        vector<int> dist(2500, INF);
        queue<int> q;
        for (int extra = 0; extra <= 8; extra++) {
            int rr = ring + extra;
            for (int y = max(0, c1 / 50 - rr - 2); y <= min(49, c1 / 50 + rr + 2); y++) {
                for (int x = max(0, c1 % 50 - rr - 2); x <= min(49, c1 % 50 + rr + 2); x++) {
                    int p = y * 50 + x;
                    if (!passable(p) || dist[p] == 0) continue;
                    if (distance(p, c1) <= rr || (c2 >= 0 && distance(p, c2) <= rr)) { dist[p] = 0; q.push(p); }
                }
            }
            if (!q.empty()) break;
        }
        while (!q.empty()) {
            int p = q.front(); q.pop();
            for (int n : neighbors(p)) {
                if (passable(n) && dist[n] == INF) { dist[n] = dist[p] + 1; q.push(n); }
            }
        }
        auto res = fields.emplace(key, std::move(dist));
        return res.first->second;
    }
};

int cellDanger(const Ctx& x, int p) {
    int d = 0;
    for (auto& e : x.o->units) if (e.team != x.o->me && distance(p, e.pos) <= 1) d++;
    return d;
}

bool tryMove(Ctx& x, const Unit& u, int c1, int c2, int ring) {
    if (c1 < 0 || c1 >= 2500) return false;
    if (distance(u.pos, c1) <= ring || (c2 >= 0 && distance(u.pos, c2) <= ring)) return false;
    const vector<int>& F = x.getField(c1, c2, ring);
    auto usable = [&](int p, bool allowOwn) {
        (void)allowOwn;
        if (!x.passable(p) || x.resAt[p] >= 0 || x.unitAt[p] >= 0) return false;
        return true;
    };
    auto scoreCell = [&](int p) {
        int s = (F[p] >= INF ? 2000000 : F[p] * 100);
        char t = x.o->tiles[p];
        if (t == '~') s += 360;
        else if (t == 'T') s += 300;
        if (u.kind != Knight && u.kind != Shield) s += cellDanger(x, p) * 35;
        return s;
    };
    int n1 = -1, best1 = INF;
    for (int n : neighbors(u.pos)) {
        if (!usable(n, true)) continue;
        int s = scoreCell(n);
        if (F[n] >= F[u.pos] && u.stationary < 2) s += 150;
        if (s < best1) { best1 = s; n1 = n; }
    }
    if (n1 < 0 && u.stationary >= 2) {
        int bestSwap = INF;
        for (int n : neighbors(u.pos)) {
            if (!x.passable(n) || x.resAt[n] >= 0) continue;
            int uid = x.unitAt[n];
            if (uid < 0) continue;
            bool own = false;
            for (auto& v : x.o->units) if (v.id == uid && v.team == x.o->me) { own = true; break; }
            if (!own) continue;
            int s = scoreCell(n);
            if (s < bestSwap) { bestSwap = s; n1 = n; }
        }
    }
    if (n1 < 0) return false;
    bool can2 = fast(u.kind) && F[n1] < F[u.pos] && x.o->tiles[n1] != '~' && x.o->tiles[n1] != 'T' && x.unitAt[n1] < 0;
    if (can2) {
        int n2 = -1, best2 = INF;
        for (int n : neighbors(n1)) {
            if (n == u.pos || !usable(n, false)) continue;
            if (F[n] >= F[n1] && u.stationary < 2) continue;
            int s = scoreCell(n);
            if (s < best2) { best2 = s; n2 = n; }
        }
        if (n2 >= 0 && F[n2] < F[u.pos]) {
            x.c->step(u.id, n1, n2);
            x.resAt[n1] = u.id; x.resAt[n2] = u.id;
            return true;
        }
    }
    x.c->step(u.id, n1);
    x.resAt[n1] = u.id;
    return true;
}

bool tryFlee(Ctx& x, const Unit& u) {
    int best = -1, bestScore = -INF;
    for (int n : neighbors(u.pos)) {
        if (!x.passable(n) || x.unitAt[n] >= 0 || x.resAt[n] >= 0) continue;
        int minE = 9999;
        for (auto& e : x.o->units) if (e.team != x.o->me) minE = min(minE, distance(n, e.pos));
        int s = min(minE, 8) * 100 - (x.o->tiles[n] == '~' ? 150 : 0);
        if (s > bestScore) { bestScore = s; best = n; }
    }
    if (best >= 0) {
        x.c->step(u.id, best);
        x.resAt[best] = u.id;
        return true;
    }
    return false;
}

bool plannedOK(Ctx& x, int kind, int p, int ore) {
    if (x.simMoney < prices[kind]) return false;
    if (!x.o->can_build(kind, p, ore)) return false;
    int r = radius(kind);
    for (auto& pb : x.planned) {
        int pr = radius(pb.kind);
        if (kind == Collector && pb.kind == Collector) {
            if (distance(p, pb.pos) < 2) return false;
        } else {
            int gap = distance(p, pb.pos) - r - pr;
            if (gap <= max(1, (r || pr) ? 1 : 0)) return false;
        }
    }
    if (kind == Collector && x.plannedOre.count(ore)) return false;
    return true;
}

void recordPlanned(Ctx& x, int kind, int p, int ore, int cost) {
    x.planned.push_back({p, kind});
    if (kind == Collector) x.plannedOre.insert(ore);
    x.simMoney -= cost;
    x.c->build(kind, p, ore);
}

int findCollectorSpot(Ctx& x, int orePos) {
    int best = -1, bestScore = -INF;
    for (int n : neighbors(orePos)) {
        if (!plannedOK(x, Collector, n, orePos)) continue;
        int dBase = x.minDistToMyBase(n);
        int dEn = 9999;
        for (auto& e : x.o->units) if (e.team != x.o->me) dEn = min(dEn, distance(n, e.pos));
        int s = -dBase * 10 + min(dEn, 20) * 12;
        if (best == -1 || s > bestScore) { bestScore = s; best = n; }
    }
    return best;
}

int findBuildSpot(Ctx& x, int kind, int anchorPos) {
    vector<int> refs;
    for (auto& b : x.o->buildings)
        if (b.team == x.o->me && b.left == 0 && extends(b.kind)) refs.push_back(b.pos);
    if (refs.empty()) return -1;
    sort(refs.begin(), refs.end(), [&](int a, int b) { return distance(a, anchorPos) < distance(b, anchorPos); });
    if (refs.size() > 22) refs.resize(22);
    int best = -1, bestScore = -INF;
    for (int rp : refs) {
        for (int y = max(0, rp / 50 - 9); y <= min(49, rp / 50 + 9); y++) {
            for (int xx = max(0, rp % 50 - 10); xx <= min(49, rp % 50 + 10); xx++) {
                int p = y * 50 + xx;
                int d = distance(p, rp);
                if (d < 3 || d > 9) continue;
                if (!plannedOK(x, kind, p, -1)) continue;
                int minEnemy = 9999, minOwn = 9999;
                for (auto& e : x.o->units) {
                    int dd = distance(p, e.pos);
                    if (e.team != x.o->me) minEnemy = min(minEnemy, dd);
                    else if (e.kind != Medic) minOwn = min(minOwn, dd);
                }
                int score = -distance(p, anchorPos) * 12 + min(minEnemy, 20) * 18 + min(minOwn, 6) * 14;
                if (x.o->tiles[p] == '^') score += 15;
                if (score > bestScore) { bestScore = score; best = p; }
            }
        }
    }
    return best;
}

void doMacro3(Ctx& x) {
    const Obs& o = *x.o;
    int cnt[21] = {0}, fin[21] = {0}, ucnt[21] = {0}, simCnt[21] = {0};
    unordered_set<int> coveredOre;
    vector<int> freeOres, unknownOres, barPositions;
    for (auto& b : o.buildings) {
        if (b.team != o.me) continue;
        cnt[b.kind]++; simCnt[b.kind]++;
        if (b.kind == Collector) coveredOre.insert(b.ore);
        if (b.left == 0) {
            fin[b.kind]++;
            if (b.kind == Barracks) barPositions.push_back(b.pos);
        }
    }
    int myMilUnits = 0;
    for (auto& u : o.units) if (u.team == o.me && u.kind <= Trebuchet) { ucnt[u.kind]++; if (u.kind != Scout && u.kind != Medic) myMilUnits++; }

    static double enMem[21];
    for (int k = 0; k <= 20; k++) enMem[k] *= 0.90;
    for (auto& u : o.units) if (u.team != o.me) enMem[u.kind] += 0.10;
    double cavThreat = enMem[Knight] + enMem[Rider] + enMem[Scout] * 0.5;
    double archThreat = enMem[Archer] + enMem[Gunner] * 1.4 + enMem[Rider] * 0.4;
    double speThreat = enMem[Spear] + enMem[Shield] * 0.4;

    int myBase = x.primaryBase >= 0 ? x.primaryBase : (o.bases.empty() ? 0 : o.bases[0]);
    for (auto& m : o.ores) {
        if (coveredOre.count(m.pos)) continue;
        if (m.owner == -1 && m.left > 0) freeOres.push_back(m.pos);
        else if (m.owner < 0) unknownOres.push_back(m.pos);
    }
    auto oreScore = [&](int p) {
        int sc = distance(p, myBase) * 10 - (o.tiles[p] == '*' ? 80 : 0);
        for (auto& e : o.units) if (e.team != o.me && distance(p, e.pos) <= 8) sc += 80;
        return sc;
    };
    sort(freeOres.begin(), freeOres.end(), [&](int a, int b) { return oreScore(a) < oreScore(b); });
    sort(unknownOres.begin(), unknownOres.end(), [&](int a, int b) { return oreScore(a) < oreScore(b); });

    int enemyNearBase = 0, myNearBase = 0;
    for (auto& e : o.units) {
        if (e.team != o.me && x.minDistToMyBase(e.pos) <= 11) enemyNearBase++;
        if (e.team == o.me && x.minDistToMyBase(e.pos) <= 14) myNearBase++;
    }
    bool emergency = enemyNearBase >= 5 && myNearBase + 2 < enemyNearBase;

    struct Goal { int type, kind, target, cost; }; // type 0=build, 1=upgrade, 2=research
    vector<Goal> goals;

    int popNeedBar = cnt[Barracks];
    if (o.cap - o.pop <= 3 && cnt[Barracks] + cnt[Castle] < 11) popNeedBar = cnt[Barracks] + 1;

    auto addBuild = [&](int k, int n) { goals.push_back({0, k, max(n, k == Barracks ? popNeedBar : 0), prices[k]}); };

    if (o.age == 1) {
        addBuild(Collector, 1);
        addBuild(Barracks, 1);
        addBuild(Collector, 2);
        goals.push_back({1, 0, 0, 280});
        addBuild(Barracks, 2);
        addBuild(Collector, 3);
        addBuild(Barracks, 3);
    } else if (o.age == 2) {
        addBuild(Collector, 3);
        addBuild(Barracks, 3);
        if (cnt[Castle] == 0) goals.push_back({0, Castle, 1, 260});
        addBuild(Collector, 4);
        addBuild(Barracks, 4);
        if (fin[Castle] > 0 && (myMilUnits >= 22 || o.round >= 220)) goals.push_back({1, 0, 0, 520});
    } else {
        if (cnt[Academy] == 0) goals.push_back({0, Academy, 1, 180});
        if (fin[Academy] > 0 || cnt[Academy] > 0) {
            bool hasM = o.mask & (1 << Mining), hasP = o.mask & (1 << Powder), hasV = o.mask & (1 << Veterans);
            if (o.research < 0) {
                if (!hasP) goals.push_back({2, Powder, 0, tech_price(Powder)});
                if (!hasM && fin[Collector] >= 4) goals.push_back({2, Mining, 0, tech_price(Mining)});
                if (!hasV) goals.push_back({2, Veterans, 0, tech_price(Veterans)});
                if (!hasM) goals.push_back({2, Mining, 0, tech_price(Mining)});
            }
        }
        addBuild(Collector, 8);
        addBuild(Barracks, 6);
    }

    goals.clear();
    if (o.age == 1) {
        addBuild(Collector, 1);
        addBuild(Barracks, 1);
        addBuild(Collector, 2);
        addBuild(Barracks, 2);
        addBuild(Collector, 3);
        addBuild(Barracks, 3);
    } else if (o.age == 2) {
        addBuild(Collector, 3);
        if (cnt[Castle] == 0) goals.push_back({0, Castle, 1, 260});
        addBuild(Barracks, 3);
        addBuild(Collector, 4);
        addBuild(Collector, 5);
        addBuild(Barracks, 4);
        addBuild(Collector, 6);
        if (o.cap - o.pop <= 3 && cnt[Barracks] < 7) goals.push_back({0, Barracks, cnt[Barracks] + 1, 65});
    } else {
        if (cnt[Academy] == 0) goals.push_back({0, Academy, 1, 180});
        addBuild(Collector, 5);
        addBuild(Barracks, 4);
        addBuild(Collector, 8);
        addBuild(Barracks, 7);
        if (o.cap - o.pop <= 3 && cnt[Barracks] < 8) goals.push_back({0, Barracks, cnt[Barracks] + 1, 65});
    }

    bool upWanted1 = (o.age == 1 && cnt[Barracks] >= 1 && (cnt[Collector] >= 2 || o.round >= 18));
    bool upWanted2 = (o.age == 2 && fin[Castle] > 0 && (myMilUnits >= 24 || o.round >= 230));
    int upCost = upWanted1 ? 280 : (upWanted2 ? 520 : 0);
    bool upPending = (upCost > 0 && o.upgrade == 0);

    int techWant = -1;
    if (o.age >= 3 && fin[Academy] > 0 && o.research < 0 && (myMilUnits >= 18 || o.round >= 260)) {
        bool hasM = o.mask & (1 << Mining), hasP = o.mask & (1 << Powder), hasV = o.mask & (1 << Veterans);
        if (!hasP) techWant = Powder;
        else if (!hasM && fin[Collector] >= 4) techWant = Mining;
        else if (!hasV) techWant = Veterans;
        else if (!hasM) techWant = Mining;
    }
    int techCost = techWant >= 0 ? tech_price(techWant) : 0;

    if (upPending && o.round - g_upgradeFailRound > 4 && x.simMoney >= upCost) {
        x.c->upgrade();
        x.simMoney -= upCost;
        upPending = false;
    }
    if (techWant >= 0 && techCost > 0 && x.simMoney >= techCost && o.can_research(techWant)) {
        x.c->research(techWant);
        x.simMoney -= techCost;
        techWant = -1;
        techCost = 0;
    }

    int specialBld = -1;
    if (o.age >= 2 && cnt[Castle] == 0 && o.upgrade == 0) specialBld = Castle;
    else if (o.age >= 3 && cnt[Academy] == 0) specialBld = Academy;
    static int spStart = -1, spKind = -1;
    if (specialBld >= 0) {
        if (spKind != specialBld || spStart > o.round) { spKind = specialBld; spStart = o.round; }
        if (o.round - spStart > 35) specialBld = -1;
    }

    bool savingNow = upPending || techCost > 0 || specialBld >= 0;
    double trainBudget = savingNow ? 0.0 : (double)x.simMoney;

    {
        int buildsThisTurn = 0;
        int maxBuilds = (o.round <= 2) ? 2 : 1;
        for (auto& g : goals) {
            if (buildsThisTurn >= maxBuilds) break;
            if (g.type != 0 || simCnt[g.kind] >= g.target) continue;
            if (savingNow && !(specialBld >= 0 && g.kind == specialBld)) continue;
            if (x.simMoney < g.cost && !(g.kind == Collector && x.simMoney >= 55)) continue;
            bool done = false;
            if (g.kind == Collector) {
                if (x.simMoney >= 70) {
                for (int op : freeOres) {
                    int spot = findCollectorSpot(x, op);
                    if (spot >= 0) { recordPlanned(x, Collector, spot, op, 70); done = true; simCnt[Collector]++; break; }
                }
                if (!done) for (int op : unknownOres) {
                    int spot = findCollectorSpot(x, op);
                    if (spot >= 0) { recordPlanned(x, Collector, spot, op, 70); done = true; simCnt[Collector]++; break; }
                }
                }
                if (!done && o.round > 100 && cnt[Barracks] >= 3 && simCnt[Beacon] < 3) {
                    int extOre = !freeOres.empty() ? freeOres[0] : (unknownOres.empty() ? -1 : unknownOres[0]);
                    if (extOre >= 0 && distance(extOre, myBase) >= 6) {
                        int bp = findBuildSpot(x, Beacon, extOre);
                        if (bp >= 0) { recordPlanned(x, Beacon, bp, -1, 55); done = true; }
                    }
                }
            } else {
                int sp = findBuildSpot(x, g.kind, myBase);
                if (sp >= 0) { recordPlanned(x, g.kind, sp, -1, g.cost); done = true; simCnt[g.kind]++; }
            }
            if (done) buildsThisTurn++;
        }
    }

    int medicsWanted = max(2, myMilUnits / 9);
    for (auto& b : o.buildings) {
        if (b.team != o.me || b.left != 0 || (b.kind != Barracks && b.kind != Castle)) continue;
        int q = b.queue;
        int maxFill = 5;
        while (q < maxFill) {
            vector<pair<int, double>> opts;
            if (o.age == 1) {
                if (ucnt[Scout] < 1 && o.round < 80) opts.push_back({Scout, 85.0});
                opts.push_back({Shield, 40.0 + archThreat * 0.6});
                opts.push_back({Archer, 25.0 + speThreat * 0.3});
                opts.push_back({Spear, max(8.0, 12.0 + cavThreat * 1.6)});
                opts.push_back({Sapper, 3.0});
            } else {
                if (o.mask & (1 << Powder)) {
                    opts.push_back({Gunner, 30.0});
                    opts.push_back({Shield, 36.0 + archThreat * 0.4});
                    opts.push_back({Knight, max(14.0, 36.0 - speThreat * 0.15 + archThreat * 0.4)});
                    opts.push_back({Spear, max(4.0, cavThreat * 0.65)});
                    opts.push_back({Archer, 15.0});
                } else {
                    opts.push_back({Knight, max(16.0, 40.0 + archThreat * 0.5 - speThreat * 0.2)});
                    opts.push_back({Shield, 36.0 + archThreat * 0.5});
                    opts.push_back({Archer, 20.0 + speThreat * 0.2});
                    opts.push_back({Spear, max(6.0, 8.0 + cavThreat * 1.8)});
                    opts.push_back({Rider, 8.0});
                }
                opts.push_back({Ballista, 15.0});
                if (o.age >= 3 && ucnt[Trebuchet] < 3) opts.push_back({Trebuchet, 15.0});
                if (ucnt[Medic] < medicsWanted) opts.push_back({Medic, 20.0});
            }
            int bestK = -1;
            double bestRatio = 1e18;
            for (auto& pr : opts) {
                int k = pr.first;
                if (prices[k] > x.simMoney || prices[k] > trainBudget) continue;
                if (!o.unlocked(k) || g_badTrain.count({b.kind, k})) continue;
                if (x.simPop + weight(k) > o.cap) continue;
                if (k == Trebuchet && ucnt[k] >= 3) continue;
                double r = (ucnt[k] + 0.6) / pr.second;
                if (b.kind == Castle && (k == Knight || k == Gunner || k == Rider)) r *= 0.8;
                r += ((b.id * 7 + k * 13 + o.round * 3) % 13) * 0.0004;
                if (r < bestRatio) { bestRatio = r; bestK = k; }
            }
            if (bestK < 0) break;
            int cost = prices[bestK];
            if (x.simMoney < cost || trainBudget < cost) break;
            x.c->train(b.id, bestK);
            x.simMoney -= cost;
            trainBudget -= cost;
            x.simPop += weight(bestK);
            ucnt[bestK]++;
            q++;
        }
    }

}

void doMacro(Ctx& x) {
    const Obs& o = *x.o;
    int cnt[21] = {0}, fin[21] = {0}, ucnt[21] = {0};
    unordered_set<int> coveredOre;
    vector<int> freeOres, barPositions;
    for (auto& b : o.buildings) {
        if (b.team != o.me) continue;
        cnt[b.kind]++;
        if (b.kind == Collector) coveredOre.insert(b.ore);
        if (b.left == 0) {
            fin[b.kind]++;
            if (b.kind == Barracks) barPositions.push_back(b.pos);
        }
    }
    int myMilUnits = 0;
    for (auto& u : o.units) if (u.team == o.me && u.kind <= Trebuchet) { ucnt[u.kind]++; if (u.kind != Scout && u.kind != Medic) myMilUnits++; }

    static double enMem[21];
    for (int k = 0; k <= 20; k++) enMem[k] *= 0.985;
    for (auto& u : o.units) if (u.team != o.me) enMem[u.kind] += 1.0;
    double cavThreat = enMem[Knight] + enMem[Rider] + enMem[Scout] * 0.5;
    double archThreat = enMem[Archer] + enMem[Gunner] * 1.4 + enMem[Rider] * 0.4;
    double speThreat = enMem[Spear] + enMem[Shield] * 0.4;

    for (auto& m : o.ores) {
        if (m.owner == -1 && m.left > 0 && !coveredOre.count(m.pos)) freeOres.push_back(m.pos);
    }
    vector<int> unknownOres;
    for (auto& m : o.ores) {
        if (!freeOres.empty() || true) {
            if (!coveredOre.count(m.pos) && !(m.owner == -1 && m.left > 0) && m.owner < 0) unknownOres.push_back(m.pos);
        }
    }
    int myBase = x.primaryBase >= 0 ? x.primaryBase : (o.bases.empty() ? 0 : o.bases[0]);
    auto oreScore = [&](int p) {
        int sc = distance(p, myBase) * 10 - (o.tiles[p] == '*' ? 35 : 0);
        for (auto& e : o.units) if (e.team != o.me && distance(p, e.pos) <= 8) sc += 60;
        return sc;
    };
    sort(freeOres.begin(), freeOres.end(), [&](int a, int b) { return oreScore(a) < oreScore(b); });

    int enemyNearBase = 0, myNearBase = 0;
    for (auto& e : o.units) {
        if (e.team != o.me && x.minDistToMyBase(e.pos) <= 11) enemyNearBase++;
        if (e.team == o.me && x.minDistToMyBase(e.pos) <= 14) myNearBase++;
    }
    bool emergency = enemyNearBase > 0 && myNearBase < enemyNearBase;

    int wantCol1 = (cnt[Collector] >= 3 && cnt[Barracks] >= 2) || o.round > 105;
    bool canUp = o.upgrade == 0 && o.age < 3 && o.round - g_upgradeFailRound > 4 &&
                 (o.age == 1 ? wantCol1 : fin[Castle] > 0);
    if (canUp && x.simMoney >= (o.age == 1 ? 280 : 520)) {
        x.c->upgrade();
        x.simMoney -= (o.age == 1 ? 280 : 520);
        canUp = false;
    }

    int reserve = 0;
    if (o.upgrade == 0) {
        if (o.age == 1 && wantCol1) reserve = 280;
        if (o.age == 2) {
            if (cnt[Castle] == 0 && cnt[Barracks] >= 3 && (cnt[Collector] >= 5 || o.round > 125)) reserve = 260;
            else if (fin[Castle] > 0) reserve = 520;
        }
        if (o.age >= 3) {
            if (cnt[Academy] == 0 && (cnt[Collector] >= 4 || x.simMoney > 260)) reserve = 180;
            else if (fin[Academy] > 0 && o.research < 0) {
                int tNext = -1;
                if (!(o.mask & (1 << Mining)) && fin[Collector] >= 5) tNext = Mining;
                else if (!(o.mask & (1 << Powder))) tNext = Powder;
                else if (!(o.mask & (1 << Veterans))) tNext = Veterans;
                else if (!(o.mask & (1 << Mining))) tNext = Mining;
                if (tNext >= 0) reserve = max(reserve, tech_price(tNext));
            }
        }
    }

    auto reserveFor = [&](int cost, int floorVal) { return x.simMoney >= cost + floorVal; };

    int targetCol = o.age == 1 ? 3 : (o.age == 2 ? 6 : 9);
    int colBuilt = 0;
    for (int op : freeOres) {
        if (cnt[Collector] + colBuilt >= targetCol || colBuilt >= 2) break;
        int sr = (cnt[Collector] + colBuilt) < 3 ? 0 : reserve;
        if (!reserveFor(70, sr)) continue;
        int spot = findCollectorSpot(x, op);
        if (spot >= 0) { recordPlanned(x, Collector, spot, op, 70); colBuilt++; }
    }
    if (colBuilt == 0 && cnt[Collector] + 0 < targetCol && !unknownOres.empty()) {
        for (int op : unknownOres) {
            if (colBuilt >= 1) break;
            int sr = (cnt[Collector] < 3 ? 0 : reserve);
            if (!reserveFor(70, sr)) break;
            int spot = findCollectorSpot(x, op);
            if (spot >= 0) { recordPlanned(x, Collector, spot, op, 70); colBuilt++; }
        }
    }
    // Extend toward nearest ore cluster with a Beacon if collectors are lacking
    if (cnt[Collector] < targetCol && cnt[Beacon] < 3 && (freeOres.size() + unknownOres.size()) > 0) {
        vector<int> allO = freeOres;
        for (int uo : unknownOres) if (allO.size() < 12) allO.push_back(uo);
        sort(allO.begin(), allO.end(), [&](int a, int b) { return distance(a, myBase) < distance(b, myBase); });
        int op = allO.empty() ? -1 : allO[0];
        if (op >= 0 && distance(op, myBase) >= 6) {
            int bspot = findBuildSpot(x, Beacon, op);
            if (bspot >= 0 && distance(bspot, myBase) > 4) {
                int sr = reserve > 0 ? min(reserve, 40) : 0;
                if (reserveFor(55, sr)) recordPlanned(x, Beacon, bspot, -1, 55);
            }
        }
    }

    int desBar = o.age == 1 ? 2 : (o.age == 2 ? 3 : 4);
    bool barUrgent = (o.cap - x.simPop <= 3 && cnt[Barracks] < 10);
    if ((cnt[Barracks] < desBar || barUrgent) && cnt[Barracks] < 11) {
        int sr = cnt[Barracks] < 2 ? 0 : (barUrgent ? max(0, reserve - 90) : reserve);
        if (reserveFor(65, sr)) {
            int bp = findBuildSpot(x, Barracks, myBase);
            if (bp >= 0) recordPlanned(x, Barracks, bp, -1, 65);
        }
    }

    if (o.age >= 2 && cnt[Castle] == 0 && reserve != 520 && cnt[Barracks] >= 2) {
        int sr = (reserve == 260) ? 0 : min(reserve, 60);
        if (reserveFor(260, sr)) {
            int cp = findBuildSpot(x, Castle, myBase);
            if (cp >= 0) recordPlanned(x, Castle, cp, -1, 260);
        }
    }

    if (o.age >= 3 && cnt[Academy] == 0) {
        if (reserveFor(180, reserve == 180 ? 0 : min(reserve, 60))) {
            int ap = findBuildSpot(x, Academy, myBase);
            if (ap >= 0) recordPlanned(x, Academy, ap, -1, 180);
        }
    }

    if (o.research < 0 && fin[Academy] > 0 && x.simMoney >= reserve) {
        vector<int> tOrder;
        if (fin[Collector] >= 5 && !(o.mask & (1 << Mining))) tOrder.push_back(Mining);
        if (!(o.mask & (1 << Powder))) tOrder.push_back(Powder);
        if (!(o.mask & (1 << Veterans))) tOrder.push_back(Veterans);
        if (!(o.mask & (1 << Mining))) tOrder.push_back(Mining);
        for (int t : tOrder) {
            if (o.can_research(t) && x.simMoney >= tech_price(t)) {
                x.c->research(t); x.simMoney -= tech_price(t);
                break;
            }
        }
    }

    if (o.age >= 2 && cnt[Workshop] == 0 && x.simMoney > 420 && !barPositions.empty()) {
        int wp = findBuildSpot(x, Workshop, barPositions[0]);
        if (wp >= 0 && reserveFor(120, reserve)) recordPlanned(x, Workshop, wp, -1, 120);
    }

    int trainFloor = reserve;
    if (emergency) trainFloor = max(0, reserve - 90);
    int medicsWanted = max(1, myMilUnits / 11);

    for (auto& b : o.buildings) {
        if (b.team != o.me || b.left != 0 || (b.kind != Barracks && b.kind != Castle)) continue;
        int q = b.queue;
        int maxFill = min(5, q + 3);
        while (q < maxFill) {
            vector<pair<int, double>> opts;
            if (o.age == 1) {
                if (ucnt[Scout] < 2 && o.round < 90) opts.push_back({Scout, ucnt[Scout] == 0 ? 220.0 : 90.0});
                opts.push_back({Spear, max(6.0, 22.0 + cavThreat * 1.1 - archThreat * 0.3)});
                opts.push_back({Archer, max(8.0, 32.0 + speThreat * 0.4 - cavThreat * 0.15)});
                opts.push_back({Shield, max(8.0, 24.0 + archThreat * 0.7)});
                opts.push_back({Sapper, 12.0});
            } else {
                opts.push_back({Knight, max(8.0, 28.0 + archThreat * 0.35 - speThreat * 0.15)});
                opts.push_back({Spear, max(6.0, 12.0 + cavThreat * 0.8)});
                opts.push_back({Archer, max(6.0, 18.0 + speThreat * 0.35)});
                opts.push_back({Shield, max(6.0, 14.0 + archThreat * 0.35)});
                opts.push_back({Rider, 14.0});
                opts.push_back({Ballista, 8.0});
                if (o.mask & (1 << Powder)) opts.push_back({Gunner, 32.0});
                if (o.age >= 3 && ucnt[Trebuchet] < 3) opts.push_back({Trebuchet, 20.0});
                if (ucnt[Medic] < medicsWanted) opts.push_back({Medic, 25.0});
            }
            int bestK = -1;
            double bestRatio = 1e18;
            for (auto& pr : opts) {
                int k = pr.first;
                if (!o.unlocked(k) || g_badTrain.count({b.kind, k})) continue;
                if (x.simPop + weight(k) > o.cap) continue;
                if (k == Trebuchet && ucnt[k] >= 3) continue;
                double r = (ucnt[k] + 0.6) / pr.second;
                if (b.kind == Castle && (k == Knight || k == Gunner || k == Rider)) r *= 0.8;
                r += ((b.id * 7 + k * 13 + o.round * 3) % 13) * 0.0004;
                if (r < bestRatio) { bestRatio = r; bestK = k; }
            }
            if (bestK < 0) break;
            int cost = prices[bestK];
            if (x.simMoney < cost + trainFloor) break;
            x.c->train(b.id, bestK);
            x.simMoney -= cost;
            x.simPop += weight(bestK);
            ucnt[bestK]++;
            q++;
        }
    }
}

const Unit* pickEnemyUnitTarget(Ctx& x, const Unit& u, const vector<const Unit*>& enU, double maxD) {
    const Unit* best = nullptr;
    double bestS = -1e18;
    for (auto e : enU) {
        int d = distance(u.pos, e->pos);
        if (d > maxD) continue;
        int dmg = counterDamage(u.kind, e->kind, combatPower(u.kind, x.o->mask));
        double s = dmg * 3.0 - e->hp * 0.38 - d * 4.5;
        if (e->hp <= dmg) s += 150;
        switch (e->kind) {
            case Medic: s += 28; break;
            case Gunner: s += 32; break;
            case Ballista: s += 28; break;
            case Trebuchet: s += 36; break;
            case Archer: s += 16; break;
            case Sapper: s += 10; break;
            case Scout: s -= 8; break;
            default: break;
        }
        if (u.kind == Spear && (e->kind == Knight || e->kind == Rider)) s += 38;
        if ((u.kind == Archer || u.kind == Rider) && e->kind == Spear) s += 25;
        if (s > bestS) { bestS = s; best = e; }
    }
    return best;
}

const Building* pickEnemyBldTarget(Ctx& x, const Unit& u, const vector<const Building*>& enB, double maxD) {
    const Building* best = nullptr;
    double bestS = -1e18;
    for (auto b : enB) {
        int d = distance(u.pos, b->pos);
        if (d > maxD) continue;
        double s = bDistWeight(b->kind) * 2.2 - d * 7.0 - b->hp * 0.015;
        if (u.kind == Sapper && b->kind != Wall) s += 60;
        if (b->kind == Wall && u.kind != Sapper) s -= 120;
        if (s > bestS) { bestS = s; best = b; }
    }
    return best;
}

int reachToBuilding(int kind, int mask, const Building& b) {
    int rb = radius(b.kind);
    if (kind == Archer || kind == Rider || kind == Gunner || kind == Ballista || kind == Trebuchet) return effRange(kind, mask);
    return rb + 1;
}

bool knightStrike(Ctx& x, const Unit& u, const vector<const Unit*>& enU, const vector<const Building*>& enB) {
    int bestScore = -INF, bn1 = -1, bn2 = -1, bt = -1;
    bool bIsBld = false;
    auto cellFree = [&](int p) { return x.passable(p) && x.unitAt[p] < 0 && x.resAt[p] < 0; };
    for (int n1 : neighbors(u.pos)) {
        if (!cellFree(n1)) continue;
        for (auto e : enU) {
            if (distance(n1, e->pos) <= 1) {
                int sc = (300 - e->hp) + counterDamage(u.kind, e->kind, combatPower(u.kind, x.o->mask)) * 4;
                if (e->kind == Archer || e->kind == Gunner || e->kind == Ballista || e->kind == Trebuchet) sc += 50;
                sc -= distance(u.pos, e->pos) * 10;
                if (sc > bestScore) { bestScore = sc; bn1 = n1; bn2 = -1; bt = e->id; bIsBld = false; }
            }
        }
        for (auto b : enB) {
            if (b->kind == Wall) continue;
            if (distance(n1, b->pos) <= radius(b->kind) + 1) {
                int sc = bDistWeight(b->kind) * 2 - distance(u.pos, b->pos) * 10;
                if (sc > bestScore) { bestScore = sc; bn1 = n1; bn2 = -1; bt = b->id; bIsBld = true; }
            }
        }
        for (int n2 : neighbors(n1)) {
            if (n2 == u.pos || !cellFree(n2)) continue;
            if (x.o->tiles[n1] == '~' || x.o->tiles[n1] == 'T') continue;
            for (auto e : enU) {
                if (distance(n2, e->pos) <= 1) {
                    int sc = (280 - e->hp) + counterDamage(u.kind, e->kind, combatPower(u.kind, x.o->mask)) * 4;
                    if (e->kind == Archer || e->kind == Gunner || e->kind == Ballista || e->kind == Trebuchet) sc += 50;
                    sc -= distance(u.pos, e->pos) * 12 - 10;
                    if (sc > bestScore) { bestScore = sc; bn1 = n1; bn2 = n2; bt = e->id; bIsBld = false; }
                }
            }
        }
    }
    (void)bIsBld;
    if (bt >= 0) {
        x.c->step_attack(u.id, bn1, bt, bn2);
        x.resAt[bn1] = u.id;
        if (bn2 >= 0) x.resAt[bn2] = u.id;
        return true;
    }
    return false;
}

bool riderStrike(Ctx& x, const Unit& u, const vector<const Unit*>& enU, int R) {
    int bestScore = -INF, bn1 = -1, bt = -1;
    for (int n1 : neighbors(u.pos)) {
        if (!x.passable(n1) || x.unitAt[n1] >= 0 || x.resAt[n1] >= 0) continue;
        int minMelee = 99;
        for (auto e : enU) {
            if (e->kind != Archer && e->kind != Gunner && e->kind != Rider && e->kind != Ballista && distance(n1, e->pos) <= 1) minMelee = min(minMelee, 1);
            else if (minMelee > 1 && distance(n1, e->pos) <= 2) minMelee = min(minMelee, 2);
        }
        for (auto e : enU) {
            int d = distance(n1, e->pos);
            if (d <= R) {
                int sc = counterDamage(u.kind, e->kind, combatPower(u.kind, x.o->mask)) * 3 - e->hp / 4;
                if (e->hp <= combatPower(u.kind, x.o->mask)) sc += 45;
                if (minMelee >= 2) sc += 50; else sc -= 60;
                sc -= distance(u.pos, n1) * 2;
                if (sc > bestScore) { bestScore = sc; bn1 = n1; bt = e->id; }
            }
        }
    }
    if (bt >= 0) {
        x.c->step_attack(u.id, bn1, bt, -1);
        x.resAt[bn1] = u.id;
        return true;
    }
    return false;
}

int g_scoutExploreId = -1;

void doCombat(Ctx& x) {
    const Obs& o = *x.o;
    vector<const Unit*> enU;
    vector<const Building*> enB;
    vector<Unit> myU;
    vector<pair<int, int>> myBAll;
    for (auto& u : o.units) {
        if (u.team == o.me) myU.push_back(u);
        else enU.push_back(&u);
    }
    for (auto& b : o.buildings) {
        if (b.team == o.me) myBAll.push_back({b.pos, b.kind});
        else enB.push_back(&b);
    }
    sort(myU.begin(), myU.end(), [](const Unit& a, const Unit& b) { return a.id < b.id; });

    vector<int> threats;
    for (auto e : enU) {
        int minB = 9999;
        for (auto& mb : myBAll) minB = min(minB, distance(e->pos, mb.first));
        if (minB <= 10 || x.minDistToMyBase(e->pos) <= 12) threats.push_back(e->id);
    }
    vector<int> threatUsed(threats.size(), 0), threatNeed(threats.size(), 3);
    for (size_t i = 0; i < threats.size(); i++) {
        for (auto e : enU) if (e->id == threats[i] && e->kind == Knight) threatNeed[i] = 4;
    }

    int ns = (int)o.sites.size();
    vector<int> siteUsed(ns, 0), quota(ns, 0), enNear(ns, 0), enOn(ns, 0), myOn(ns, 0);
    int armyCnt = 0;
    for (auto& u : o.units) if (u.team == o.me && u.kind != Medic && u.kind != Scout) armyCnt++;
    int firstFreeSite = -1, firstFreeD = 999999;
    for (int i = 0; i < ns; i++) {
        auto& s = o.sites[i];
        if (s.owner != o.me) {
            int d = distance(s.pos, x.primaryBase >= 0 ? x.primaryBase : s.pos);
            if (d < firstFreeD) { firstFreeD = d; firstFreeSite = i; }
        }
        for (auto& u : o.units) {
            bool in2 = distance(u.pos, s.pos) <= 2 || (s.second >= 0 && distance(u.pos, s.second) <= 2);
            bool in6 = distance(u.pos, s.pos) <= 6 || (s.second >= 0 && distance(u.pos, s.second) <= 6);
            if (u.team != o.me) { if (in2) enOn[i]++; if (in6) enNear[i]++; }
            else { if (in2) myOn[i]++; }
        }
        if (s.owner != o.me) quota[i] = (i == firstFreeSite) ? min(22, max(8, armyCnt)) : (armyCnt >= 22 ? 5 : 0);
        else if (enNear[i] > 0) quota[i] = 6 + enNear[i] * 3;
        else quota[i] = myOn[i] > 0 ? 0 : 1;
    }

    vector<int> enemyBasePts;
    for (size_t i = 0; i < o.bases.size(); i++) {
        bool alive = (i < o.alive.size()) ? o.alive[i] : true;
        if (!alive) continue;
        bool mine = false;
        for (int mb : x.myBasePos) if (mb == o.bases[i]) mine = true;
        if (!mine) enemyBasePts.push_back(o.bases[i]);
    }
    for (auto b : enB) if (b->kind == Base) {
        bool found = false;
        for (int p : enemyBasePts) if (p == b->pos) found = true;
        if (!found) enemyBasePts.push_back(b->pos);
    }

    int pushPos = -1, pushScore = -INF;
    for (auto b : enB) {
        if (b->kind == Wall) continue;
        int sc = bDistWeight(b->kind) * 3 - distance(x.primaryBase, b->pos);
        if (sc > pushScore) { pushScore = sc; pushPos = b->pos; }
    }
    for (int p : enemyBasePts) {
        int sc = 320 - distance(x.primaryBase >= 0 ? x.primaryBase : p, p);
        if (sc > pushScore) { pushScore = sc; pushPos = p; }
    }
    int totalArmy = 0;
    for (auto& u : myU) if (u.kind != Medic && u.kind != Scout) totalArmy++;

    static vector<int> explorePts;
    static size_t exploreIdx = 0;
    static int exploreSetRound = -100;
    if (o.round - exploreSetRound > 150 || explorePts.empty()) {
        exploreSetRound = o.round;
        explorePts = enemyBasePts;
        for (auto& s : o.sites) explorePts.push_back(s.pos);
        for (auto& m : o.ores) if (m.left != 0 || m.owner == -2) if (x.minDistToMyBase(m.pos) > 10) explorePts.push_back(m.pos);
    }

    int scoutOrdinal = 0;
    for (auto& u : myU) {
        if (u.kind == Medic) {
            bool woundedNear = false;
            for (auto& a : o.units) if (a.team == o.me && isBio(a.kind) && distance(a.pos, u.pos) <= 2 && a.hp < health[a.kind]) woundedNear = true;
            int nearestE = 9999, nePos = u.pos;
            for (auto e : enU) { int d = distance(e->pos, u.pos); if (d < nearestE) { nearestE = d; nePos = e->pos; } }
            if (nearestE <= 2) { tryFlee(x, u); continue; }
            if (woundedNear) continue;
            int bw = -1, bd = 15;
            for (auto& a : o.units) if (a.team == o.me && isBio(a.kind) && a.hp < health[a.kind]) {
                int d = distance(a.pos, u.pos);
                if (d < bd) { bd = d; bw = a.pos; }
            }
            if (bw >= 0) { tryMove(x, u, bw, -1, 2); continue; }
            int fa = -1, fd = 9999;
            for (auto& a : myU) if (a.kind != Medic && a.kind != Scout) { int d = distance(a.pos, u.pos); if (d < fd) { fd = d; fa = a.pos; } }
            if (fa >= 0 && fd > 3) tryMove(x, u, fa, -1, 3);
            continue;
        }

        if (u.kind == Scout && scoutOrdinal == 0 && u.id != g_scoutExploreId && o.round < 130) {
            bool already = false;
            for (auto& v : myU) if (v.kind == Scout && v.id < u.id) already = true;
            if (!already && !explorePts.empty()) {
                g_scoutExploreId = u.id;
                int ep = explorePts[exploreIdx % explorePts.size()];
                if (distance(u.pos, ep) <= 4) { exploreIdx++; ep = explorePts[exploreIdx % explorePts.size()]; }
                int nearestE = 9999;
                for (auto e : enU) nearestE = min(nearestE, distance(e->pos, u.pos));
                if (nearestE <= 2) tryFlee(x, u);
                else tryMove(x, u, ep, -1, 2);
                continue;
            }
        }
        if (u.kind == Scout) scoutOrdinal++;

        int bestThreat = -1, bestTD = 28;
        for (size_t t = 0; t < threats.size(); t++) {
            if (threatUsed[t] >= threatNeed[t]) continue;
            int tp = -1;
            for (auto e : enU) if (e->id == threats[t]) tp = e->pos;
            if (tp < 0) continue;
            int d = distance(u.pos, tp);
            if (d < bestTD) { bestTD = d; bestThreat = (int)t; }
        }
        const Unit* defTarget = nullptr;
        if (bestThreat >= 0 && u.kind != Ballista && u.kind != Trebuchet) {
            threatUsed[bestThreat]++;
            int tid = threats[bestThreat];
            for (auto e : enU) if (e->id == tid) defTarget = e;
        }

        if (u.kind == Ballista || u.kind == Trebuchet) {
            const Building* tb = pickEnemyBldTarget(x, u, enB, 9999);
            const Unit* et = pickEnemyUnitTarget(x, u, enU, effRange(u.kind, o.mask));
            if (tb) {
                int d = distance(u.pos, tb->pos);
                int reach = reachToBuilding(u.kind, o.mask, *tb);
                int minR = u.kind == Trebuchet ? 4 : 1;
                if (d < minR) { tryFlee(x, u); continue; }
                if (d <= reach) { x.c->attack(u.id, tb->id); continue; }
                if (et && distance(u.pos, et->pos) <= effRange(u.kind, o.mask) && u.kind == Ballista) { x.c->attack(u.id, et->id); continue; }
                int ring = u.kind == Trebuchet ? 7 : max(2, effRange(u.kind, o.mask) - 2);
                if (!tryMove(x, u, tb->pos, -1, ring) && d <= reach) x.c->attack(u.id, tb->id);
                continue;
            } else if (et && distance(u.pos, et->pos) <= effRange(u.kind, o.mask)) {
                x.c->attack(u.id, et->id); continue;
            }
        }

        int goalC1 = -1, goalC2 = -1, goalRing = 2;
        bool goalIsShrine = false;
        int bestSite = -1, bestSiteScore = -INF;
        for (int i = 0; i < ns; i++) {
            if (siteUsed[i] >= quota[i]) continue;
            int s1 = o.sites[i].pos, s2 = o.sites[i].second;
            int d1 = min(distance(u.pos, s1), s2 >= 0 ? distance(u.pos, s2) : 9999);
            int sc = 0;
            if (o.sites[i].owner != o.me) sc = 2000 - d1 * 12 - x.minDistToMyBase(s1) * 2 + (enOn[i] == 0 ? 60 : 0);
            else if (enNear[i] > 0) sc = 3000 - d1 * 10;
            else sc = 1200 - d1 * 12;
            if (sc > bestSiteScore) { bestSiteScore = sc; bestSite = i; }
        }
        if (bestSite >= 0) {
            siteUsed[bestSite]++;
            goalIsShrine = true;
            goalC1 = o.sites[bestSite].pos; goalC2 = o.sites[bestSite].second;
            goalRing = 2;
        } else {
            if (pushPos < 0) pushPos = o.sites.empty() ? 1275 : o.sites[0].pos;
            goalC1 = pushPos; goalRing = (u.kind == Archer || u.kind == Rider || u.kind == Gunner) ? max(2, effRange(u.kind, o.mask) - 2) : 2;
        }

        const Unit* et = defTarget;
        if (!et) {
            double engageR = (u.kind == Archer || u.kind == Gunner || u.kind == Rider) ? max(7, effRange(u.kind, o.mask) + 2) : 7;
            if (goalIsShrine) engageR = max(engageR, 8.0);
            et = pickEnemyUnitTarget(x, u, enU, engageR);
        }

        if (u.kind == Knight && !defTarget) {
            bool nearT = et != nullptr;
            if (nearT || !enB.empty()) { if (knightStrike(x, u, enU, enB)) continue; }
        }

        if (et) {
            int d = distance(u.pos, et->pos);
            if (u.kind == Knight) {
                if (d <= 1) x.c->attack(u.id, et->id);
                else tryMove(x, u, et->pos, -1, 1);
            } else if (u.kind == Rider) {
                if (riderStrike(x, u, enU, effRange(u.kind, o.mask))) continue;
                if (d <= effRange(u.kind, o.mask)) x.c->attack(u.id, et->id);
                else tryMove(x, u, et->pos, -1, max(1, effRange(u.kind, o.mask) - 1));
            } else if (u.kind == Archer || u.kind == Gunner || u.kind == Ballista) {
                int R = effRange(u.kind, o.mask);
                if (d <= R) x.c->attack(u.id, et->id);
                else tryMove(x, u, et->pos, -1, max(1, R - 1));
            } else {
                if (d <= 1) x.c->attack(u.id, et->id);
                else tryMove(x, u, et->pos, -1, 1);
            }
            continue;
        }

        const Building* bt = pickEnemyBldTarget(x, u, enB, 30);
        if (bt) {
            int d = distance(u.pos, bt->pos);
            int reach = reachToBuilding(u.kind, o.mask, *bt);
            if (d <= reach && !(u.kind == Trebuchet && d < 4)) {
                x.c->attack(u.id, bt->id);
                continue;
            }
            if (u.kind == Sapper && d <= 10) {
                tryMove(x, u, bt->pos, -1, 1);
                continue;
            }
        }

        if (goalIsShrine) {
            tryMove(x, u, goalC1, goalC2, goalRing);
        } else {
            int R = (u.kind == Archer || u.kind == Rider || u.kind == Gunner) ? max(2, effRange(u.kind, o.mask) - 2) : 2;
            tryMove(x, u, goalC1, -1, R);
        }
    }
}

int g_armyMode = 0;
int g_campaignSite = -1;
int g_campaignPos = -1;
int g_stateStart = 0;

void engageUnitTarget(Ctx& x, const Unit& u, const Unit* et, const vector<const Unit*>& enU, const vector<const Building*>& enB) {
    int d = distance(u.pos, et->pos);
    if (u.kind == Knight) {
        if (knightStrike(x, u, enU, enB)) return;
        if (d <= 1) x.c->attack(u.id, et->id);
        else tryMove(x, u, et->pos, -1, 1);
    } else if (u.kind == Rider) {
        if (riderStrike(x, u, enU, effRange(u.kind, x.o->mask))) return;
        if (d <= effRange(u.kind, x.o->mask)) x.c->attack(u.id, et->id);
        else tryMove(x, u, et->pos, -1, max(1, effRange(u.kind, x.o->mask) - 1));
    } else if (u.kind == Archer || u.kind == Gunner || u.kind == Ballista) {
        int R = effRange(u.kind, x.o->mask);
        if (d <= R) x.c->attack(u.id, et->id);
        else tryMove(x, u, et->pos, -1, R);
    } else {
        if (d <= 1) x.c->attack(u.id, et->id);
        else tryMove(x, u, et->pos, -1, 1);
    }
}

void doCombat2(Ctx& x) {
    const Obs& o = *x.o;
    vector<const Unit*> enU;
    vector<const Building*> enB;
    vector<Unit> myU, mil;
    vector<int> myBPos;
    for (auto& u : o.units) {
        if (u.team == o.me) {
            myU.push_back(u);
            if (u.kind != Medic && u.kind != Scout) mil.push_back(u);
        } else enU.push_back(&u);
    }
    for (auto& b : o.buildings) {
        if (b.team == o.me) myBPos.push_back(b.pos);
        else enB.push_back(&b);
    }
    sort(myU.begin(), myU.end(), [](const Unit& a, const Unit& b) { return a.id < b.id; });
    sort(mil.begin(), mil.end(), [](const Unit& a, const Unit& b) { return a.id < b.id; });
    int baseRef = x.primaryBase >= 0 ? x.primaryBase : (myBPos.empty() ? 1275 : myBPos[0]);

    int ns = (int)o.sites.size();
    vector<int> enNear(ns, 0), enOn(ns, 0), myOn(ns, 0);
    for (int i = 0; i < ns; i++) {
        auto& s = o.sites[i];
        for (auto& u : o.units) {
            bool in2 = distance(u.pos, s.pos) <= 2 || (s.second >= 0 && distance(u.pos, s.second) <= 2);
            bool in6 = distance(u.pos, s.pos) <= 6 || (s.second >= 0 && distance(u.pos, s.second) <= 6);
            if (u.team != o.me) { if (in2) enOn[i]++; if (in6) enNear[i]++; }
            else if (in2) myOn[i]++;
        }
    }

    vector<int> enemyBasePts;
    for (size_t i = 0; i < o.bases.size(); i++) {
        bool alive = (i < o.alive.size()) ? o.alive[i] : true;
        if (!alive) continue;
        bool mine = false;
        for (int mb : x.myBasePos) if (mb == o.bases[i]) mine = true;
        if (!mine) enemyBasePts.push_back(o.bases[i]);
    }
    for (auto b : enB) if (b->kind == Base) {
        bool found = false;
        for (int p : enemyBasePts) if (p == b->pos) found = true;
        if (!found) enemyBasePts.push_back(b->pos);
    }

    vector<int> nearBaseThreats;
    for (auto e : enU) {
        int minB = 9999;
        for (int mb : myBPos) minB = min(minB, distance(e->pos, mb));
        if (minB <= 10 || x.minDistToMyBase(e->pos) <= 12) nearBaseThreats.push_back(e->pos);
    }
    bool baseEmergency = nearBaseThreats.size() >= 4;

    // rally point: 6 hexes from main base toward nearest non-owned shrine
    int hint = o.sites.empty() ? 1275 : o.sites[0].pos;
    int bestHD = 999999;
    for (auto& s : o.sites) if (s.owner != o.me) {
        int d = distance(baseRef, s.pos);
        if (d < bestHD) { bestHD = d; hint = s.pos; }
    }
    int rallyPos = baseRef;
    for (int s = 0; s < 6; s++) {
        int bn = rallyPos, bd = distance(rallyPos, hint);
        for (int n : neighbors(rallyPos)) {
            if (x.passable(n) && distance(n, hint) < bd) { bd = distance(n, hint); bn = n; }
        }
        if (bn == rallyPos) break;
        rallyPos = bn;
    }

    int gatherNeed = o.age == 1 ? 10 : (o.age == 2 ? 14 : 16);
    int aliveMil = (int)mil.size();
    int rallyCount = 0;
    for (auto& u : mil) if (distance(u.pos, rallyPos) <= 9) rallyCount++;

    if (g_armyMode == 0 && rallyCount >= gatherNeed) { g_armyMode = 1; g_stateStart = o.round; g_campaignSite = -99; }

    auto pickNextCampaign = [&]() {
        int bestS = -1, bestSc = -INF;
        for (int i = 0; i < ns; i++) {
            auto& s = o.sites[i];
            int d = distance(rallyPos, s.pos);
            int sc = 0;
            if (s.owner != o.me) sc = 2000 - d * 12 - enNear[i] * 40 + (s.owner == -1 ? 50 : 0);
            else if (enNear[i] > 0) sc = 2500 - d * 10 + enNear[i] * 30;
            if (sc > bestSc) { bestSc = sc; bestS = i; }
        }
        if (bestS >= 0) { g_campaignSite = bestS; g_campaignPos = o.sites[bestS].pos; }
        else if (!enemyBasePts.empty()) {
            int bp = enemyBasePts[0], bd = 99999;
            for (int p : enemyBasePts) { int d = distance(rallyPos, p); if (d < bd) { bd = d; bp = p; } }
            g_campaignSite = -2; g_campaignPos = bp;
        } else {
            g_campaignSite = ns > 0 ? 0 : -3;
            g_campaignPos = ns > 0 ? o.sites[0].pos : baseRef;
        }
        g_stateStart = o.round;
    };

    if (g_armyMode == 1) {
        bool targetDone = false, invalid = false;
        if (g_campaignSite == -99) invalid = true;
        else if (g_campaignSite >= 0 && g_campaignSite < ns) {
            int i = g_campaignSite;
            if (o.sites[i].owner == o.me && enNear[i] == 0) targetDone = true;
            if (enNear[i] == 0 && o.sites[i].owner != o.me && o.round - g_stateStart > 75) targetDone = true;
        } else if (g_campaignSite == -2) {
            if (o.round - g_stateStart > 110) targetDone = true;
        } else invalid = true;

        if (aliveMil < max(4, gatherNeed / 3)) {
            g_armyMode = 0; g_campaignSite = -1;
        } else if (targetDone || invalid || o.round - g_stateStart > 120) {
            if (targetDone && aliveMil >= gatherNeed / 2 + 2) pickNextCampaign();
            else if (invalid && o.round - g_stateStart < 5) pickNextCampaign();
            else { g_armyMode = 0; g_campaignSite = -1; }
        }
    }

    // base defense assignment
    vector<int> threatIds, threatNeed, threatUsed;
    for (auto e : enU) {
        int minB = 9999;
        for (int mb : myBPos) minB = min(minB, distance(e->pos, mb));
        if (minB <= 11 || x.minDistToMyBase(e->pos) <= 12 || (baseEmergency && x.minDistToMyBase(e->pos) <= 25)) {
            threatIds.push_back(e->id); threatUsed.push_back(0);
            threatNeed.push_back(e->kind == Knight ? 4 : 3);
        }
    }
    if (baseEmergency) for (int& n : threatNeed) n += 4;

    static vector<int> explorePts;
    static size_t exploreIdx = 0;
    static int exploreSetRound = -100;
    if (o.round - exploreSetRound > 150 || explorePts.empty()) {
        exploreSetRound = o.round;
        explorePts = enemyBasePts;
        for (auto& s : o.sites) explorePts.push_back(s.pos);
        for (auto& m : o.ores) if (x.minDistToMyBase(m.pos) > 7) explorePts.push_back(m.pos);
    }

    // slow infantry centroid for fast-unit cohesion
    int slowX = 0, slowZ = 0, slowN = 0;
    for (auto& u : mil) if (!fast(u.kind) && u.kind != Ballista && u.kind != Trebuchet) {
        slowX += u.pos % 50 - u.pos / 50; slowZ += u.pos / 50; slowN++;
    }
    int groupCenter = -1;
    if (slowN > 0) {
        int bestD = INF;
        for (auto& u : mil) if (!fast(u.kind) && u.kind != Ballista && u.kind != Trebuchet) {
            int ax = u.pos % 50 - u.pos / 50, az = u.pos / 50;
            int dx = ax * slowN - slowX, dz = az * slowN - slowZ;
            int d = (abs(dx) + abs(dz) + abs(dx + dz)) / 2;
            if (d < bestD) { bestD = d; groupCenter = u.pos; }
        }
    }

    bool scoutDone = false;
    int scoutCount = 0;
    for (auto& u : myU) if (u.kind == Scout) scoutCount++;
    int scoutSeen = 0;

    for (auto& u : myU) {
        if (u.kind == Medic) {
            bool woundedNear = false;
            for (auto& a : o.units) if (a.team == o.me && isBio(a.kind) && distance(a.pos, u.pos) <= 2 && a.hp < health[a.kind]) woundedNear = true;
            int nearestE = 9999;
            for (auto e : enU) nearestE = min(nearestE, distance(e->pos, u.pos));
            if (nearestE <= 2) { tryFlee(x, u); continue; }
            if (woundedNear) continue;
            int bw = -1, bd = 15;
            for (auto& a : o.units) if (a.team == o.me && isBio(a.kind) && a.hp < health[a.kind]) {
                int d = distance(a.pos, u.pos);
                if (d < bd) { bd = d; bw = a.pos; }
            }
            if (bw >= 0) { tryMove(x, u, bw, -1, 2); continue; }
            int fa = -1, fd = 9999;
            for (auto& a : mil) { int d = distance(a.pos, u.pos); if (d < fd) { fd = d; fa = a.pos; } }
            if (fa >= 0 && fd > 3) tryMove(x, u, fa, -1, 3);
            continue;
        }

        if (u.kind == Scout) {
            scoutSeen++;
            if (scoutSeen <= min(2, scoutCount) && o.round < 150 && !explorePts.empty()) {
                int ep = explorePts[exploreIdx % explorePts.size()];
                if (distance(u.pos, ep) <= 5) { exploreIdx++; ep = explorePts[exploreIdx % explorePts.size()]; }
                int nearestE = 9999;
                for (auto e : enU) nearestE = min(nearestE, distance(e->pos, u.pos));
                if (nearestE <= 2) tryFlee(x, u);
                else tryMove(x, u, ep, -1, 2);
                continue;
            }
        }

        // local base defense
        int bestT = -1, bestTD = baseEmergency ? 60 : 22;
        for (size_t t = 0; t < threatIds.size(); t++) {
            if (threatUsed[t] >= threatNeed[t]) continue;
            int tp = -1;
            for (auto e : enU) if (e->id == threatIds[t]) tp = e->pos;
            if (tp < 0) continue;
            int d = distance(u.pos, tp);
            if (d < bestTD) { bestTD = d; bestT = (int)t; }
        }
        if (bestT >= 0 && u.kind != Ballista && u.kind != Trebuchet) {
            threatUsed[bestT]++;
            const Unit* dt = nullptr;
            for (auto e : enU) if (e->id == threatIds[bestT]) dt = e;
            if (dt) { engageUnitTarget(x, u, dt, enU, enB); continue; }
        }

        if (u.kind == Ballista || u.kind == Trebuchet) {
            const Building* tb = pickEnemyBldTarget(x, u, enB, 9999);
            const Unit* et = pickEnemyUnitTarget(x, u, enU, effRange(u.kind, o.mask));
            if (tb) {
                int d = distance(u.pos, tb->pos);
                int reach = reachToBuilding(u.kind, o.mask, *tb);
                int minR = u.kind == Trebuchet ? 4 : 1;
                if (d < minR) { tryFlee(x, u); continue; }
                if (d <= reach) { x.c->attack(u.id, tb->id); continue; }
                if (et && distance(u.pos, et->pos) <= effRange(u.kind, o.mask)) { x.c->attack(u.id, et->id); continue; }
                int ring = u.kind == Trebuchet ? 7 : max(2, effRange(u.kind, o.mask) - 1);
                tryMove(x, u, tb->pos, -1, ring);
                continue;
            } else if (et && distance(u.pos, et->pos) <= effRange(u.kind, o.mask)) {
                x.c->attack(u.id, et->id); continue;
            }
        }

        int goalC1 = -1, goalC2 = -1, goalRing = 4;
        bool goalIsShrine = false;
        if (g_armyMode == 0) {
            goalC1 = rallyPos; goalRing = 4;
        } else if (g_campaignSite >= 0 && g_campaignSite < ns) {
            goalIsShrine = true;
            goalC1 = o.sites[g_campaignSite].pos; goalC2 = o.sites[g_campaignSite].second; goalRing = 2;
        } else {
            goalC1 = g_campaignPos >= 0 ? g_campaignPos : hint; goalRing = (u.kind == Archer || u.kind == Rider || u.kind == Gunner) ? max(2, effRange(u.kind, o.mask) - 1) : 2;
        }

        if (goalIsShrine && (distance(u.pos, goalC1) <= 2 || (goalC2 >= 0 && distance(u.pos, goalC2) <= 2))) {
            bool rangedK = (u.kind == Archer || u.kind == Gunner || u.kind == Rider || u.kind == Ballista);
            if (rangedK) {
                int R = effRange(u.kind, o.mask);
                if (u.kind == Rider && riderStrike(x, u, enU, R)) continue;
                const Unit* etr = pickEnemyUnitTarget(x, u, enU, R);
                if (etr) x.c->attack(u.id, etr->id);
                continue;
            } else {
                const Unit* ce = nullptr; double bs = -1e18;
                for (auto e : enU) {
                    bool inS = distance(e->pos, goalC1) <= 2 || (goalC2 >= 0 && distance(e->pos, goalC2) <= 2);
                    if (!inS) continue;
                    double sc = -e->hp - distance(u.pos, e->pos) * 15 + counterDamage(u.kind, e->kind, combatPower(u.kind, o.mask)) * 2;
                    if (sc > bs) { bs = sc; ce = e; }
                }
                if (ce) engageUnitTarget(x, u, ce, enU, enB);
                continue;
            }
        }

        // pick local enemy or shrine defender
        const Unit* et = nullptr;
        double engageR = (u.kind == Archer || u.kind == Gunner || u.kind == Rider) ? max(7.0, (double)effRange(u.kind, o.mask) + 2) : 7.0;
        if (g_armyMode == 0) engageR = 5.0;
        et = pickEnemyUnitTarget(x, u, enU, engageR);
        if (!et && goalIsShrine) {
            // engage visible defenders near objective shrine
            const Unit* bs = nullptr; int bsD = 999999;
            for (auto e : enU) {
                bool nearS = distance(e->pos, goalC1) <= 7 || (goalC2 >= 0 && distance(e->pos, goalC2) <= 7);
                int d = distance(u.pos, e->pos);
                if (nearS && d <= 16 && d < bsD) { bsD = d; bs = e; }
            }
            et = bs;
        }

        // fast units stay with main infantry group when marching far
        if (!et && fast(u.kind) && groupCenter >= 0 && g_armyMode == 1) {
            if (distance(u.pos, groupCenter) > 10 && distance(u.pos, goalC1) > 6) {
                if (tryMove(x, u, groupCenter, -1, 4)) continue;
            }
        }

        if (et) {
            engageUnitTarget(x, u, et, enU, enB);
            continue;
        }

        const Building* bt = pickEnemyBldTarget(x, u, enB, 30);
        if (bt) {
            int d = distance(u.pos, bt->pos);
            int reach = reachToBuilding(u.kind, o.mask, *bt);
            if (d <= reach && !(u.kind == Trebuchet && d < 4) && (bt->kind != Wall || u.kind == Sapper)) {
                x.c->attack(u.id, bt->id);
                continue;
            }
        }

        tryMove(x, u, goalC1, goalC2, goalRing);
    }
}

int g_stickySite = -1;
int g_stickyStart = 0;
int g_stickyPushPos = -1;

void onShrineStay(Ctx& x, const Unit& u, int c1, int c2, const vector<const Unit*>& enU) {
    const Obs& o = *x.o;
    bool rangedK = (u.kind == Archer || u.kind == Gunner || u.kind == Rider || u.kind == Ballista);
    if (rangedK) {
        int R = effRange(u.kind, o.mask);
        if (u.kind == Rider && riderStrike(x, u, enU, R)) return;
        const Unit* etr = pickEnemyUnitTarget(x, u, enU, R);
        if (etr) x.c->attack(u.id, etr->id);
        return;
    }
    const Unit* ce = nullptr; double bs = -1e18;
    for (auto e : enU) {
        bool inS = distance(e->pos, c1) <= 2 || (c2 >= 0 && distance(e->pos, c2) <= 2);
        if (!inS) continue;
        double sc = -e->hp - distance(u.pos, e->pos) * 15 + counterDamage(u.kind, e->kind, combatPower(u.kind, o.mask)) * 2;
        if (sc > bs) { bs = sc; ce = e; }
    }
    if (ce) {
        int d = distance(u.pos, ce->pos);
        if (d <= 1) x.c->attack(u.id, ce->id);
        else {
            // step to neighbor that stays within shrine radius 2 and is closer
            int bn = -1, bd = d;
            for (int n : neighbors(u.pos)) {
                if (!x.passable(n) || x.unitAt[n] >= 0 || x.resAt[n] >= 0) continue;
                bool stillIn = distance(n, c1) <= 2 || (c2 >= 0 && distance(n, c2) <= 2);
                if (!stillIn) continue;
                int nd = distance(n, ce->pos);
                if (nd < bd) { bd = nd; bn = n; }
            }
            if (bn >= 0) { x.c->step(u.id, bn); x.resAt[bn] = u.id; }
        }
    }
}

void doCombat3(Ctx& x) {
    const Obs& o = *x.o;
    vector<const Unit*> enU;
    vector<const Building*> enB;
    vector<Unit> myU, mil;
    vector<int> myBPos;
    for (auto& u : o.units) {
        if (u.team == o.me) {
            myU.push_back(u);
            if (u.kind != Medic && u.kind != Scout) mil.push_back(u);
        } else enU.push_back(&u);
    }
    for (auto& b : o.buildings) {
        if (b.team == o.me) myBPos.push_back(b.pos);
        else enB.push_back(&b);
    }
    sort(myU.begin(), myU.end(), [](const Unit& a, const Unit& b) { return a.id < b.id; });
    int baseRef = x.primaryBase >= 0 ? x.primaryBase : (myBPos.empty() ? 1275 : myBPos[0]);

    int ns = (int)o.sites.size();
    vector<int> enNear(ns, 0), enOn(ns, 0), myOn(ns, 0);
    for (int i = 0; i < ns; i++) {
        auto& s = o.sites[i];
        for (auto& u : o.units) {
            bool in2 = distance(u.pos, s.pos) <= 2 || (s.second >= 0 && distance(u.pos, s.second) <= 2);
            bool in6 = distance(u.pos, s.pos) <= 6 || (s.second >= 0 && distance(u.pos, s.second) <= 6);
            if (u.team != o.me) { if (in2) enOn[i]++; if (in6) enNear[i]++; }
            else if (in2) myOn[i]++;
        }
    }

    vector<int> enemyBasePts;
    for (size_t i = 0; i < o.bases.size(); i++) {
        bool alive = (i < o.alive.size()) ? o.alive[i] : true;
        if (!alive) continue;
        bool mine = false;
        for (int mb : x.myBasePos) if (mb == o.bases[i]) mine = true;
        if (!mine) enemyBasePts.push_back(o.bases[i]);
    }
    for (auto b : enB) if (b->kind == Base) {
        bool found = false;
        for (int p : enemyBasePts) if (p == b->pos) found = true;
        if (!found) enemyBasePts.push_back(b->pos);
    }

    // sticky global objective: shrine index, or -2 push enemy base
    if (g_stickySite >= 0 && g_stickySite < ns) {
        int i = g_stickySite;
        bool done = (o.sites[i].owner == o.me && enNear[i] == 0);
        if (done || o.round - g_stickyStart > 110) g_stickySite = -1;
    }
    if (g_stickySite == -2 && !enemyBasePts.empty() && g_stickyPushPos >= 0) {
        // keep push target until it is destroyed
        bool stillThere = false;
        for (int p : enemyBasePts) if (p == g_stickyPushPos) stillThere = true;
        for (auto b : enB) if (b->pos == g_stickyPushPos) stillThere = true;
        if (!stillThere || o.round - g_stickyStart > 140) g_stickySite = -1;
    }

    if (g_stickySite == -1) {
        int bestI = -1, bestSc = -INF;
        for (int i = 0; i < ns; i++) {
            int d = x.minDistToMyBase(o.sites[i].pos);
            int sc = 0;
            if (o.sites[i].owner != o.me) sc = 3000 - d * 10 - enNear[i] * 45 + (o.sites[i].owner == -1 ? 100 : 0);
            else if (enNear[i] > 0) sc = 3400 - d * 10 + enNear[i] * 25;
            if (sc > bestSc) { bestSc = sc; bestI = i; }
        }
        // all shrines owned and quiet, or we have overwhelming army and weak defenders
        if (bestI >= 0 && (bestSc > 500 || mil.size() >= 18)) {
            g_stickySite = bestI;
            g_stickyStart = o.round;
        } else if (!enemyBasePts.empty() && (int)mil.size() >= 12) {
            int bp = enemyBasePts[0], bd = 99999;
            for (int p : enemyBasePts) { int d = distance(baseRef, p); if (d < bd) { bd = d; bp = p; } }
            g_stickySite = -2; g_stickyPushPos = bp; g_stickyStart = o.round;
        } else if (bestI >= 0) {
            g_stickySite = bestI; g_stickyStart = o.round;
        } else if (!enemyBasePts.empty()) {
            int bp = enemyBasePts[0];
            g_stickySite = -2; g_stickyPushPos = bp; g_stickyStart = o.round;
        }
    }

    // garrison pre-assignment: up to 2 mil per owned quiet shrine
    unordered_set<int> garrisonIds;
    vector<int> garrisonSiteOf;
    for (int i = 0; i < ns; i++) {
        if (o.sites[i].owner != o.me || enNear[i] > 0) continue;
        int c1 = o.sites[i].pos, c2 = o.sites[i].second;
        int assigned = 0;
        // prefer units already close to this shrine
        vector<pair<int, int>> cand;
        for (auto& u : mil) if (!garrisonIds.count(u.id)) {
            int d = min(distance(u.pos, c1), c2 >= 0 ? distance(u.pos, c2) : 9999);
            if (d <= 10) cand.push_back({d, u.id});
        }
        sort(cand.begin(), cand.end());
        for (auto& pr : cand) {
            if (assigned >= 2) break;
            garrisonIds.insert(pr.second);
            garrisonSiteOf.push_back(i); // parallel mapping not direct; store map below
            assigned++;
        }
    }
    unordered_map<int, int> garSite;
    for (int i = 0; i < ns; i++) {
        if (o.sites[i].owner != o.me || enNear[i] > 0) continue;
        int c1 = o.sites[i].pos, c2 = o.sites[i].second;
        vector<pair<int, int>> cand;
        for (auto& u : mil) if (garrisonIds.count(u.id) && !garSite.count(u.id)) {
            int d = min(distance(u.pos, c1), c2 >= 0 ? distance(u.pos, c2) : 9999);
            if (d <= 10) cand.push_back({d, u.id});
        }
        sort(cand.begin(), cand.end());
        int assigned = 0;
        for (auto& pr : cand) { if (assigned >= 2) break; garSite[pr.second] = i; assigned++; }
    }

    // local threats near our territory
    vector<int> threatIds, threatUsed, threatNeed;
    for (auto e : enU) {
        int minB = 9999;
        for (int mb : myBPos) minB = min(minB, distance(e->pos, mb));
        if (minB <= 11 || x.minDistToMyBase(e->pos) <= 12) {
            threatIds.push_back(e->id); threatUsed.push_back(0);
            threatNeed.push_back(e->kind == Knight ? 4 : 3);
        }
    }

    static vector<int> explorePts;
    static size_t exploreIdx = 0;
    static int exploreSetRound = -100;
    if (o.round - exploreSetRound > 120 || explorePts.empty()) {
        exploreSetRound = o.round;
        explorePts = enemyBasePts;
        for (auto& s : o.sites) explorePts.push_back(s.pos);
        for (auto& m : o.ores) if (x.minDistToMyBase(m.pos) > 7) explorePts.push_back(m.pos);
    }

    for (auto& u : myU) {
        if (u.kind == Medic) {
            bool woundedNear = false;
            for (auto& a : o.units) if (a.team == o.me && isBio(a.kind) && distance(a.pos, u.pos) <= 2 && a.hp < health[a.kind]) woundedNear = true;
            int nearestE = 9999;
            for (auto e : enU) nearestE = min(nearestE, distance(e->pos, u.pos));
            if (nearestE <= 2) { tryFlee(x, u); continue; }
            if (woundedNear) continue;
            int bw = -1, bd = 15;
            for (auto& a : o.units) if (a.team == o.me && isBio(a.kind) && a.hp < health[a.kind]) {
                int d = distance(a.pos, u.pos);
                if (d < bd) { bd = d; bw = a.pos; }
            }
            if (bw >= 0) { tryMove(x, u, bw, -1, 2); continue; }
            int fa = -1, fd = 9999;
            for (auto& a : mil) { int d = distance(a.pos, u.pos); if (d < fd) { fd = d; fa = a.pos; } }
            if (fa >= 0 && fd > 3) tryMove(x, u, fa, -1, 3);
            continue;
        }

        if (u.kind == Scout) {
            bool otherScout = false;
            for (auto& v : myU) if (v.kind == Scout && v.id < u.id) otherScout = true;
            if (!otherScout && o.round < 140 && !explorePts.empty()) {
                int ep = explorePts[exploreIdx % explorePts.size()];
                if (distance(u.pos, ep) <= 5) { exploreIdx++; ep = explorePts[exploreIdx % explorePts.size()]; }
                int nearestE = 9999;
                for (auto e : enU) nearestE = min(nearestE, distance(e->pos, u.pos));
                if (nearestE <= 2) tryFlee(x, u);
                else tryMove(x, u, ep, -1, 2);
                continue;
            }
        }

        // garrison duty
        auto git = garSite.find(u.id);
        if (git != garSite.end() && git->second < ns) {
            auto& s = o.sites[git->second];
            if (distance(u.pos, s.pos) <= 2 || (s.second >= 0 && distance(u.pos, s.second) <= 2)) onShrineStay(x, u, s.pos, s.second, enU);
            else tryMove(x, u, s.pos, s.second, 2);
            continue;
        }

        // defend local threats (non-siege)
        if (u.kind != Ballista && u.kind != Trebuchet && !threatIds.empty()) {
            int bestT = -1, bestTD = 20;
            for (size_t t = 0; t < threatIds.size(); t++) {
                if (threatUsed[t] >= threatNeed[t]) continue;
                int tp = -1;
                for (auto e : enU) if (e->id == threatIds[t]) tp = e->pos;
                if (tp < 0) continue;
                int d = distance(u.pos, tp);
                if (d < bestTD) { bestTD = d; bestT = (int)t; }
            }
            if (bestT >= 0) {
                threatUsed[bestT]++;
                const Unit* dt = nullptr;
                for (auto e : enU) if (e->id == threatIds[bestT]) dt = e;
                if (dt) { engageUnitTarget(x, u, dt, enU, enB); continue; }
            }
        }

        if (u.kind == Ballista || u.kind == Trebuchet) {
            const Building* tb = pickEnemyBldTarget(x, u, enB, 9999);
            const Unit* et = pickEnemyUnitTarget(x, u, enU, effRange(u.kind, o.mask));
            if (tb) {
                int d = distance(u.pos, tb->pos);
                int reach = reachToBuilding(u.kind, o.mask, *tb);
                int minR = u.kind == Trebuchet ? 4 : 1;
                if (d < minR) { tryFlee(x, u); continue; }
                if (d <= reach) { x.c->attack(u.id, tb->id); continue; }
                if (et && distance(u.pos, et->pos) <= effRange(u.kind, o.mask)) { x.c->attack(u.id, et->id); continue; }
                int ring = u.kind == Trebuchet ? 7 : max(2, effRange(u.kind, o.mask) - 1);
                tryMove(x, u, tb->pos, -1, ring);
                continue;
            } else if (et && distance(u.pos, et->pos) <= effRange(u.kind, o.mask)) {
                x.c->attack(u.id, et->id); continue;
            }
        }

        int goalC1 = -1, goalC2 = -1, goalRing = 2;
        bool goalIsShrine = false;
        if (g_stickySite >= 0 && g_stickySite < ns) {
            goalIsShrine = true;
            goalC1 = o.sites[g_stickySite].pos; goalC2 = o.sites[g_stickySite].second; goalRing = 2;
        } else {
            goalC1 = g_stickyPushPos >= 0 ? g_stickyPushPos : (enemyBasePts.empty() ? 1275 : enemyBasePts[0]);
            goalRing = (u.kind == Archer || u.kind == Rider || u.kind == Gunner) ? max(2, effRange(u.kind, o.mask) - 1) : 2;
        }

        if (goalIsShrine && (distance(u.pos, goalC1) <= 2 || (goalC2 >= 0 && distance(u.pos, goalC2) <= 2))) {
            onShrineStay(x, u, goalC1, goalC2, enU);
            continue;
        }

        double engageR = (u.kind == Archer || u.kind == Gunner || u.kind == Rider) ? max(6.0, (double)effRange(u.kind, o.mask) + 1.0) : 5.5;
        const Unit* et = pickEnemyUnitTarget(x, u, enU, engageR);
        if (et) { engageUnitTarget(x, u, et, enU, enB); continue; }

        const Building* bt = pickEnemyBldTarget(x, u, enB, 25);
        if (bt) {
            int d = distance(u.pos, bt->pos);
            int reach = reachToBuilding(u.kind, o.mask, *bt);
            if (d <= reach && !(u.kind == Trebuchet && d < 4) && (bt->kind != Wall || u.kind == Sapper)) {
                x.c->attack(u.id, bt->id);
                continue;
            }
            if (u.kind == Sapper && bt->kind != Wall && d <= 10) { tryMove(x, u, bt->pos, -1, 1); continue; }
        }

        tryMove(x, u, goalC1, goalC2, goalRing);
    }
}

int g_obj4Site = -1;
int g_obj4Start = 0;
int g_obj4PushPos = -1;
int g_obj4LastProg = -1;
int g_obj4ProgRound = 0;

void shrineStay4(Ctx& x, const Unit& u, int c1, int c2, const vector<const Unit*>& enU) {
    const Obs& o = *x.o;
    int R = effRange(u.kind, o.mask);
    bool rangedK = (u.kind == Archer || u.kind == Gunner || u.kind == Rider || u.kind == Ballista);
    if (rangedK) {
        const Unit* best = nullptr; double bs = -1e18;
        for (auto e : enU) {
            int d = distance(u.pos, e->pos);
            if (d > R) continue;
            bool inS = distance(e->pos, c1) <= 2 || (c2 >= 0 && distance(e->pos, c2) <= 2);
            double sc = counterDamage(u.kind, e->kind, combatPower(u.kind, o.mask)) * 3.0 - e->hp * 0.2 + (inS ? 180 : 0);
            if (e->hp <= combatPower(u.kind, o.mask)) sc += 60;
            if (sc > bs) { bs = sc; best = e; }
        }
        if (best) {
            if (u.kind == Rider && riderStrike(x, u, enU, R)) return;
            x.c->attack(u.id, best->id);
        }
        return;
    }
    const Unit* adjE = nullptr; double adjS = -1e18;
    for (auto e : enU) {
        if (distance(e->pos, u.pos) > 1) continue;
        double sc = -e->hp + counterDamage(u.kind, e->kind, combatPower(u.kind, o.mask)) * 3.0;
        if (sc > adjS) { adjS = sc; adjE = e; }
    }
    if (adjE) { x.c->attack(u.id, adjE->id); return; }
    const Unit* ce = nullptr; double bs = -1e18;
    for (auto e : enU) {
        bool inS = distance(e->pos, c1) <= 2 || (c2 >= 0 && distance(e->pos, c2) <= 2);
        if (!inS) continue;
        double sc = -e->hp - distance(u.pos, e->pos) * 12 + counterDamage(u.kind, e->kind, combatPower(u.kind, o.mask)) * 2;
        if (sc > bs) { bs = sc; ce = e; }
    }
    if (ce) {
        int d = distance(u.pos, ce->pos);
        if (d <= 1) { x.c->attack(u.id, ce->id); return; }
        int bn = -1, bd = d;
        for (int n : neighbors(u.pos)) {
            if (!x.passable(n) || x.unitAt[n] >= 0 || x.resAt[n] >= 0) continue;
            bool stillIn = distance(n, c1) <= 2 || (c2 >= 0 && distance(n, c2) <= 2);
            if (!stillIn) continue;
            int nd = distance(n, ce->pos);
            if (nd < bd) { bd = nd; bn = n; }
        }
        if (bn >= 0) {
            int targetId = -1;
            if (bd == 1) {
                for (auto e : enU) if (distance(bn, e->pos) <= 1 && (distance(e->pos, c1) <= 2 || (c2 >= 0 && distance(e->pos, c2) <= 2))) { targetId = e->id; break; }
            }
            if (u.kind == Knight && targetId >= 0) x.c->step_attack(u.id, bn, targetId);
            else x.c->step(u.id, bn);
            x.resAt[bn] = u.id;
        }
    }
}

void doCombat4(Ctx& x) {
    const Obs& o = *x.o;
    vector<const Unit*> enU;
    vector<const Building*> enB;
    vector<Unit> myU, mil;
    vector<int> myBPos;
    for (auto& u : o.units) {
        if (u.team == o.me) {
            myU.push_back(u);
            if (u.kind != Medic) mil.push_back(u);
        } else enU.push_back(&u);
    }
    for (auto& b : o.buildings) {
        if (b.team == o.me) {
            if (b.kind == Base || b.kind == Castle || b.kind == Barracks || b.kind == Tower) myBPos.push_back(b.pos);
        } else enB.push_back(&b);
    }
    sort(myU.begin(), myU.end(), [](const Unit& a, const Unit& b) { return a.id < b.id; });
    int baseRef = x.primaryBase >= 0 ? x.primaryBase : (myBPos.empty() ? 1275 : myBPos[0]);

    int ns = (int)o.sites.size();
    vector<int> enNear(ns, 0), enOn(ns, 0), myOn(ns, 0);
    for (int i = 0; i < ns; i++) {
        auto& s = o.sites[i];
        for (auto& u : o.units) {
            bool in2 = distance(u.pos, s.pos) <= 2 || (s.second >= 0 && distance(u.pos, s.second) <= 2);
            bool in6 = distance(u.pos, s.pos) <= 6 || (s.second >= 0 && distance(u.pos, s.second) <= 6);
            if (u.team != o.me) { if (in2) enOn[i]++; if (in6) enNear[i]++; }
            else if (in2) myOn[i]++;
        }
    }

    vector<int> enemyBasePts;
    for (size_t i = 0; i < o.bases.size(); i++) {
        bool alive = (i < o.alive.size()) ? o.alive[i] : true;
        if (!alive) continue;
        bool mine = false;
        for (int mb : x.myBasePos) if (mb == o.bases[i]) mine = true;
        if (!mine) enemyBasePts.push_back(o.bases[i]);
    }
    for (auto b : enB) if (b->kind == Base) {
        bool found = false;
        for (int p : enemyBasePts) if (p == b->pos) found = true;
        if (!found) enemyBasePts.push_back(b->pos);
    }

    int sumX = 0, sumY = 0, mCnt = 0;
    for (auto& u : mil) if (u.kind != Scout || o.round >= 120) { sumX += u.pos % 50; sumY += u.pos / 50; mCnt++; }
    int cx = mCnt ? sumX / mCnt : baseRef % 50;
    int cy = mCnt ? sumY / mCnt : baseRef / 50;
    int centPos = min(49, cy) * 50 + min(49, cx);

    // objective validation
    if (g_obj4Site >= 0 && g_obj4Site < ns) {
        int i = g_obj4Site;
        auto& s = o.sites[i];
        if (s.progress != g_obj4LastProg) { g_obj4LastProg = s.progress; g_obj4ProgRound = o.round; }
        bool clearMine = (s.owner == o.me && enOn[i] == 0 && enNear[i] == 0);
        bool stalled = (s.owner != o.me && o.round - g_obj4ProgRound > 70 && enNear[i] > 0);
        if (clearMine || o.round - g_obj4Start > 180 || stalled) g_obj4Site = -1;
    }
    if (g_obj4Site == -2) {
        bool stillThere = false;
        for (int p : enemyBasePts) if (p == g_obj4PushPos) stillThere = true;
        for (auto b : enB) if (b->pos == g_obj4PushPos) stillThere = true;
        if (!stillThere || o.round - g_obj4Start > 150) g_obj4Site = -1;
    }

    if (g_obj4Site == -1 || (g_obj4Site >= 0 && g_obj4Site >= ns)) {
        int bestI = -1, bestSc = -INF;
        for (int i = 0; i < ns; i++) {
            auto& s = o.sites[i];
            int dA = min(distance(centPos, s.pos), s.second >= 0 ? distance(centPos, s.second) : 9999);
            int dB = distance(baseRef, s.pos);
            int sc = 0;
            if (s.owner != o.me) {
                sc = 3000 - dA * 12 - dB * 4 - enNear[i] * 20 - enOn[i] * 12 + (s.owner == -1 ? 160 : 0);
                if (s.claim == o.me && s.progress > 0) sc += min(500, s.progress * 10);
            } else if (enNear[i] > 0 || enOn[i] > 0) {
                sc = 7000 - dA * 8 - enNear[i] * 10 + enNear[i] * 35;
            }
            if (sc > bestSc) { bestSc = sc; bestI = i; }
        }
        if (bestI >= 0) {
            g_obj4Site = bestI; g_obj4Start = o.round;
            g_obj4LastProg = o.sites[bestI].progress; g_obj4ProgRound = o.round;
        } else if (!enemyBasePts.empty() && mCnt >= 8) {
            int bp = enemyBasePts[0], bd = 99999;
            for (int p : enemyBasePts) { int d = distance(baseRef, p); if (d < bd) { bd = d; bp = p; } }
            g_obj4Site = -2; g_obj4PushPos = bp; g_obj4Start = o.round;
        } else if (ns > 0) {
            int bi = 0, bd = 99999;
            for (int i = 0; i < ns; i++) { int d = distance(baseRef, o.sites[i].pos); if (d < bd) { bd = d; bi = i; } }
            g_obj4Site = bi; g_obj4Start = o.round;
        }
    }

    // base threat defense assignment
    vector<int> threatIds, threatPos, threatUsed, threatNeed;
    for (auto e : enU) {
        int minB = 9999;
        for (int mb : myBPos) minB = min(minB, distance(e->pos, mb));
        int dBase = x.minDistToMyBase(e->pos);
        if (minB <= 11 || dBase <= 13) {
            threatIds.push_back(e->id); threatPos.push_back(e->pos); threatUsed.push_back(0);
            threatNeed.push_back((e->kind == Knight || e->kind == Rider ? 4 : 3) + (dBase <= 9 ? 3 : 0));
        }
    }
    unordered_map<int, const Unit*> defAssign;
    if (!threatIds.empty()) {
        for (auto& u : mil) {
            if (u.kind == Ballista || u.kind == Trebuchet || u.kind == Medic) continue;
            int bestT = -1, bestD = 13;
            for (size_t t = 0; t < threatIds.size(); t++) {
                if (threatUsed[t] >= threatNeed[t]) continue;
                int d = distance(u.pos, threatPos[t]);
                if (d < bestD) { bestD = d; bestT = (int)t; }
            }
            if (bestT >= 0) {
                threatUsed[bestT]++;
                for (auto e : enU) if (e->id == threatIds[bestT]) defAssign[u.id] = e;
            }
        }
    }

    // garrison owned quiet shrines with up to 3 nearby units
    unordered_map<int, int> garSite;
    for (int i = 0; i < ns; i++) {
        if (o.sites[i].owner != o.me || enNear[i] > 0) continue;
        int c1 = o.sites[i].pos, c2 = o.sites[i].second;
        vector<pair<int, int>> cand;
        for (auto& u : mil) {
            if (defAssign.count(u.id) || garSite.count(u.id)) continue;
            if (u.kind == Ballista || u.kind == Trebuchet || u.kind == Scout) continue;
            int d = min(distance(u.pos, c1), c2 >= 0 ? distance(u.pos, c2) : 9999);
            if (d <= 11) cand.push_back({d, u.id});
        }
        sort(cand.begin(), cand.end());
        for (int k = 0; k < (int)cand.size() && k < 3; k++) garSite[cand[k].second] = i;
    }

    bool groupPush4 = false;
    int rallyP4 = baseRef;
    {
        int oC1 = (g_obj4Site >= 0 && g_obj4Site < ns) ? o.sites[g_obj4Site].pos : (g_obj4PushPos >= 0 ? g_obj4PushPos : baseRef);
        int oC2 = (g_obj4Site >= 0 && g_obj4Site < ns) ? o.sites[g_obj4Site].second : -1;
        int bestRS = -INF;
        for (int y = max(0, baseRef / 50 - 9); y <= min(49, baseRef / 50 + 9); y++) {
            for (int xx = max(0, baseRef % 50 - 11); xx <= min(49, baseRef % 50 + 11); xx++) {
                int p = y * 50 + xx;
                int db = distance(p, baseRef);
                if (db < 8 || db > 12 || !x.passable(p)) continue;
                bool nearB = false;
                for (auto& b : o.buildings) if (b.team == o.me && distance(p, b.pos) <= radius(b.kind) + 1) { nearB = true; break; }
                if (nearB) continue;
                int sc = -min(distance(p, oC1), oC2 >= 0 ? distance(p, oC2) : 9999) * 10 - db * 3;
                if (sc > bestRS) { bestRS = sc; rallyP4 = p; }
            }
        }
        int stageNeed = 8;
        if (g_obj4Site >= 0 && g_obj4Site < ns) stageNeed = min(14, max(6, enNear[g_obj4Site] * 2 + 4));
        int myNearObj = 0;
        for (auto& u : mil) if (min(distance(u.pos, oC1), oC2 >= 0 ? distance(u.pos, oC2) : 9999) <= 9) myNearObj++;
        groupPush4 = (mCnt >= stageNeed || myNearObj >= 4 || !threatIds.empty() || o.round - g_obj4Start > 45);
    }

    static vector<int> explorePts;
    static size_t exploreIdx = 0;
    static int exploreSetRound = -100;
    if (o.round - exploreSetRound > 120 || explorePts.empty()) {
        exploreSetRound = o.round;
        explorePts = enemyBasePts;
        for (auto& s : o.sites) explorePts.push_back(s.pos);
        for (auto& m : o.ores) if (x.minDistToMyBase(m.pos) > 7) explorePts.push_back(m.pos);
    }

    for (auto& u : myU) {
        if (u.kind == Medic) {
            bool woundedNear = false;
            for (auto& a : o.units) if (a.team == o.me && isBio(a.kind) && distance(a.pos, u.pos) <= 2 && a.hp < veteranStat(a.kind, health[a.kind], o.mask)) woundedNear = true;
            int nearestE = 9999;
            for (auto e : enU) nearestE = min(nearestE, distance(e->pos, u.pos));
            if (nearestE <= 2) { tryFlee(x, u); continue; }
            if (woundedNear) continue;
            int bw = -1, bd = 15;
            for (auto& a : o.units) if (a.team == o.me && isBio(a.kind) && a.hp < veteranStat(a.kind, health[a.kind], o.mask)) {
                int d = distance(a.pos, u.pos);
                if (d < bd) { bd = d; bw = a.pos; }
            }
            if (bw >= 0) { tryMove(x, u, bw, -1, 2); continue; }
            tryMove(x, u, centPos, -1, 3);
            continue;
        }

        if (u.kind == Scout && o.round < 120) {
            int scoutOrd = 0;
            for (auto& v : myU) if (v.kind == Scout && v.id < u.id) scoutOrd++;
            if (scoutOrd < 2 && !explorePts.empty()) {
                int ep = explorePts[exploreIdx % explorePts.size()];
                if (distance(u.pos, ep) <= 4) { exploreIdx++; ep = explorePts[exploreIdx % explorePts.size()]; }
                int nearestE = 9999;
                for (auto e : enU) nearestE = min(nearestE, distance(e->pos, u.pos));
                if (nearestE <= 2) tryFlee(x, u);
                else tryMove(x, u, ep, -1, 2);
                continue;
            }
        }

        // non-siege defend threats
        auto dit = defAssign.find(u.id);
        if (dit != defAssign.end() && u.kind != Ballista && u.kind != Trebuchet) {
            const Unit* dt = dit->second;
            bool nearOwnedShrine = false;
            if (u.kind != Scout) {
                for (int i = 0; i < ns; i++) if (o.sites[i].owner == o.me) {
                    if (distance(u.pos, o.sites[i].pos) <= 2 || (o.sites[i].second >= 0 && distance(u.pos, o.sites[i].second) <= 2)) nearOwnedShrine = true;
                }
            }
            if (!nearOwnedShrine && distance(u.pos, dt->pos) <= 6 && x.minDistToMyBase(u.pos) <= 18) { engageUnitTarget(x, u, dt, enU, enB); continue; }
        }

        auto git = garSite.find(u.id);
        if (git != garSite.end()) {
            auto& s = o.sites[git->second];
            if (distance(u.pos, s.pos) <= 2 || (s.second >= 0 && distance(u.pos, s.second) <= 2)) shrineStay4(x, u, s.pos, s.second, enU);
            else tryMove(x, u, s.pos, s.second, 2);
            continue;
        }

        if (u.kind == Ballista || u.kind == Trebuchet) {
            int searchR = 18;
            const Building* tb = pickEnemyBldTarget(x, u, enB, searchR);
            const Unit* et = pickEnemyUnitTarget(x, u, enU, effRange(u.kind, o.mask));
            int goalC1 = (g_obj4Site >= 0 && g_obj4Site < ns) ? o.sites[g_obj4Site].pos : (g_obj4PushPos >= 0 ? g_obj4PushPos : baseRef);
            int ring = u.kind == Trebuchet ? 8 : max(3, effRange(u.kind, o.mask) - 1);
            if (tb) {
                int d = distance(u.pos, tb->pos);
                int reach = reachToBuilding(u.kind, o.mask, *tb);
                if (u.kind == Trebuchet && d < 4) { tryFlee(x, u); continue; }
                if (d <= reach) { x.c->attack(u.id, tb->id); continue; }
                tryMove(x, u, tb->pos, -1, u.kind == Trebuchet ? 7 : max(2, effRange(u.kind, o.mask) - 1));
            } else if (et) {
                x.c->attack(u.id, et->id);
            } else {
                tryMove(x, u, goalC1, -1, ring);
            }
            continue;
        }

        if (g_obj4Site == -2 || (g_obj4Site < 0)) {
            int goalP = g_obj4PushPos >= 0 ? g_obj4PushPos : (enemyBasePts.empty() ? baseRef : enemyBasePts[0]);
            const Unit* et = pickEnemyUnitTarget(x, u, enU, 6.5);
            if (et) { engageUnitTarget(x, u, et, enU, enB); continue; }
            const Building* bt = pickEnemyBldTarget(x, u, enB, 24);
            if (bt) {
                int d = distance(u.pos, bt->pos);
                int reach = reachToBuilding(u.kind, o.mask, *bt);
                if (d <= reach && !(u.kind == Trebuchet && d < 4) && (bt->kind != Wall || u.kind == Sapper)) {
                    x.c->attack(u.id, bt->id); continue;
                }
                if (u.kind != Archer || distance(u.pos, bt->pos) <= effRange(u.kind, o.mask)) {
                    if (tryMove(x, u, bt->pos, -1, bt->kind == Wall ? 2 : 1)) continue;
                }
            }
            int r = (u.kind == Archer || u.kind == Gunner || u.kind == Rider) ? max(2, effRange(u.kind, o.mask) - 1) : 2;
            tryMove(x, u, goalP, -1, r);
            continue;
        }

        int si = g_obj4Site;
        int c1 = o.sites[si].pos, c2 = o.sites[si].second;
        bool in2 = (distance(u.pos, c1) <= 2 || (c2 >= 0 && distance(u.pos, c2) <= 2));
        if (in2) {
            shrineStay4(x, u, c1, c2, enU);
            continue;
        }

        if (u.kind != Archer && u.kind != Gunner && (distance(u.pos, c1) <= 10 || (c2 >= 0 && distance(u.pos, c2) <= 10))) {
            const Unit* le = pickEnemyUnitTarget(x, u, enU, 6.0);
            if (le && (distance(le->pos, c1) <= 7 || (c2 >= 0 && distance(le->pos, c2) <= 7))) {
                engageUnitTarget(x, u, le, enU, enB);
                continue;
            }
        }
        int R = effRange(u.kind, o.mask);
        if (u.kind == Knight && (distance(u.pos, c1) <= 5 || (c2 >= 0 && distance(u.pos, c2) <= 5))) {
            if (knightStrike(x, u, enU, enB)) continue;
        }
        const Unit* shootE = nullptr; double bsS = -1e18;
        for (auto e : enU) {
            int d = distance(u.pos, e->pos);
            if (d > R) continue;
            bool nearS = (distance(e->pos, c1) <= 4 || (c2 >= 0 && distance(e->pos, c2) <= 4));
            double sc = counterDamage(u.kind, e->kind, combatPower(u.kind, o.mask)) * 3.0 - e->hp * 0.2 + (nearS ? 80 : 0);
            if (sc > bsS) { bsS = sc; shootE = e; }
        }
        if (shootE && (u.kind == Archer || u.kind == Gunner || u.kind == Rider || u.kind == Ballista || bsS > 120)) {
            if (u.kind == Rider && riderStrike(x, u, enU, R)) continue;
            x.c->attack(u.id, shootE->id);
            continue;
        }
        if (!groupPush4) {
            const Unit* closeE = pickEnemyUnitTarget(x, u, enU, 3.0);
            if (closeE && (u.kind != Archer && u.kind != Gunner)) { engageUnitTarget(x, u, closeE, enU, enB); continue; }
            tryMove(x, u, rallyP4, -1, 4);
        } else {
            tryMove(x, u, c1, c2, 2);
        }
    }
}

int hintCenterDummy() { return 0; }

void handleIssues(const Obs& o) {
    static int lastAge = -1, lastClearRound = 0;
    if (o.age != lastAge || o.round - lastClearRound > 90) {
        g_badTrain.clear();
        lastAge = o.age;
        lastClearRound = o.round;
    }
    if (o.round > 1 && g_lastRound == o.round - 1) {
        for (auto& iss : o.issues) {
            if (iss.index < 0 || iss.index >= (int)g_lastOrders.size()) continue;
            const Order& ord = g_lastOrders[iss.index];
            if (ord.op == 5 && (iss.reason == Problem::Locked || iss.reason == Problem::BadCommand)) {
                int bk = -1;
                for (auto& b : o.buildings) if (b.id == ord.a) bk = b.kind;
                if (bk >= 0) g_badTrain.insert({bk, ord.b});
            }
            if (ord.op == 7 && iss.reason != Problem::Funds && iss.reason != Problem::Superseded) {
                g_upgradeFailRound = o.round;
            }
        }
    }
    g_lastOrders.clear();
}

} // namespace

void act(const Obs& o, Commands& c) {
    handleIssues(o);
    Ctx x;
    x.init(o, c);
    doMacro3(x);
    doCombat4(x);
    c.think("R" + to_string(o.round) + " m" + to_string(o.money) + " pop" + to_string(o.pop) + "/" + to_string(o.cap));
    g_lastOrders = c.orders;
    g_lastRound = o.round;
}
