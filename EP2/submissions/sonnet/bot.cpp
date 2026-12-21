#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

using namespace arena;

namespace {

constexpr int N = 2500;
constexpr int INF = 1000000;

int g_target = -1;
bool g_attack = false;
bool g_war = false;
bool g_ready = false;
int g_myBase = -1;
int g_upRound = -1000;
std::vector<int> g_ring;

const Obs* O = nullptr;
int ME = 0, RND = 0;
bool passable[N];
bool vis[N];
int occ[N];
bool claimed[N];
int distA[N], distR[N], distT[N], distS[N];
std::vector<const Unit*> mine, foes;
std::vector<const Building*> myB, foeB;
int cnt[32], fcnt[32];
std::vector<int> resv, resvOre;
std::vector<int> anchors;
int g_stage = -1;

double g_seen[32];
double g_infra = 0;
double g_pressure = 0;

struct BuildRec { int idx, kind, pos; };
std::vector<BuildRec> g_lastBuilds, g_prevBuilds;
std::vector<std::pair<int, int>> g_bad;

void recBuild(Commands& c, int kind, int pos, int ore = -1) {
    g_lastBuilds.push_back({(int)c.orders.size(), kind, pos});
    c.build(kind, pos, ore);
}

bool isBad(int p) {
    for (auto& b : g_bad) if (b.second > RND && distance(p, b.first) <= 2) return true;
    return false;
}

void blockCells(int pos, int kind) {
    if (!valid(pos)) return;
    passable[pos] = false;
    if (radius(kind)) for (int nb : neighbors(pos)) passable[nb] = false;
}

void bfs(const std::vector<int>& src, int* dist) {
    static int q[N];
    for (int i = 0; i < N; i++) dist[i] = INF;
    int h = 0, t = 0;
    for (int s : src) if (valid(s) && dist[s] == INF) { dist[s] = 0; q[t++] = s; }
    while (h < t) {
        int p = q[h++];
        for (int nb : neighbors(p))
            if (dist[nb] == INF && passable[nb]) { dist[nb] = dist[p] + 1; q[t++] = nb; }
    }
}

void setup(const Obs& o) {
    O = &o; ME = o.me; RND = o.round;
    mine.clear(); foes.clear(); myB.clear(); foeB.clear(); resv.clear(); resvOre.clear();
    std::memset(cnt, 0, sizeof cnt); std::memset(fcnt, 0, sizeof fcnt);
    for (int i = 0; i < N; i++) {
        char t = i < (int)o.tiles.size() ? o.tiles[i] : '.';
        passable[i] = walkableTerrain(t);
        vis[i] = false; occ[i] = -1; claimed[i] = false;
    }
    for (int v : o.visible) if (valid(v)) vis[v] = true;
    for (auto& b : o.buildings) {
        blockCells(b.pos, b.kind);
        if (b.team == ME) myB.push_back(&b); else foeB.push_back(&b);
    }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i)
        if (o.alive[i]) blockCells(o.bases[i], Base);
    for (auto& m : o.last_seen)
        if (m.kind >= Base && m.team != ME && valid(m.pos) && !vis[m.pos]) blockCells(m.pos, m.kind);
    for (auto& u : o.units) {
        if (!valid(u.pos)) continue;
        occ[u.pos] = u.team;
        if (u.team == ME) { mine.push_back(&u); cnt[u.kind]++; }
        else { foes.push_back(&u); fcnt[u.kind]++; }
    }
    for (int k = 0; k < 32; k++) g_seen[k] = std::max(g_seen[k] * 0.985, (double)fcnt[k]);
}

void init(const Obs& o) {
    if (o.me >= 0 && o.me < (int)o.bases.size()) g_myBase = o.bases[o.me];
    else g_myBase = 0;
    g_ring.clear();
    for (int p = 0; p < N; p++) if (distance(p, g_myBase) <= 20) g_ring.push_back(p);
}

void pickAnchors(const Obs& o) {
    anchors.clear();
    int best = -1, bd = INF;
    for (size_t i = 0; i < o.sites.size(); ++i) {
        const Site& s = o.sites[i];
        int d = distance(s.pos, g_myBase) + (s.owner == ME ? 100 : 0);
        if (d < bd) { bd = d; best = (int)i; }
    }
    if (best >= 0) {
        anchors.push_back(o.sites[best].pos);
        if (o.sites[best].second >= 0) anchors.push_back(o.sites[best].second);
    } else anchors.push_back(g_myBase);
}

int minDistAnchor(int pos) {
    int m = INF;
    for (int a : anchors) m = std::min(m, distance(pos, a));
    return m;
}

int rangeOf(int kind) {
    int r = ranges[kind];
    if ((O->mask & (1 << Powder)) && (kind == Archer || kind == Rider || kind == Gunner)) r++;
    return r;
}

bool soldierInRange(const Unit& u) {
    int r = rangeOf(u.kind);
    if (r <= 0) return false;
    int mn = (u.kind == Trebuchet) ? 4 : 0;
    for (auto f : foes) { int d = distance(u.pos, f->pos); if (d <= r && d >= mn) return true; }
    return false;
}

bool valBuildingInRange(const Unit& u) {
    int r = rangeOf(u.kind);
    if (r <= 0) return false;
    int mn = (u.kind == Trebuchet) ? 4 : 0;
    for (auto b : foeB) {
        int k = b->kind;
        if (k != Base && k != Castle && k != Tower && k != Cannon && k != Barracks && k != Academy && k != Workshop) continue;
        int d = distance(u.pos, b->pos) - radius(k);
        if (d <= r && d >= mn) return true;
    }
    return false;
}

bool buildingInRange(const Unit& u) {
    int r = rangeOf(u.kind);
    if (r <= 0) return false;
    int mn = (u.kind == Trebuchet) ? 4 : 0;
    for (auto b : foeB) { int d = distance(u.pos, b->pos) - radius(b->kind); if (d <= r && d >= mn) return true; }
    return false;
}

int pickNext(int from, const int* dist, bool side) {
    int best = -1, bd = dist[from], sideBest = -1;
    for (int nb : neighbors(from)) {
        if (!passable[nb] || occ[nb] != -1 || claimed[nb]) continue;
        if (dist[nb] < bd) { bd = dist[nb]; best = nb; }
        else if (side && dist[nb] == dist[from] && sideBest < 0) sideBest = nb;
    }
    return best >= 0 ? best : (side ? sideBest : -1);
}

void commitMove(Commands& c, const Unit& u, int p1, int p2) {
    int fin = p2 >= 0 ? p2 : p1;
    c.step(u.id, p1, p2);
    occ[u.pos] = -1; occ[fin] = ME;
    claimed[p1] = true; claimed[fin] = true;
}

int g_goalPos = -1;
bool stepGreedy(Commands& c, const Unit& u, int target);

void stepToward(Commands& c, const Unit& u, const int* goal) {
    int from = u.pos;
    if (goal[from] >= INF) {
        if (g_goalPos >= 0) stepGreedy(c, u, g_goalPos);
        return;
    }
    int p1 = pickNext(from, goal, u.stationary >= 2);
    if (p1 < 0) return;
    int p2 = -1;
    if (fast(u.kind) && goal[p1] > 0) {
        char t = O->tiles[p1];
        if (t != '~' && t != 'T') {
            claimed[p1] = true;
            p2 = pickNext(p1, goal, false);
            claimed[p1] = false;
            if (p2 == from) p2 = -1;
        }
    }
    commitMove(c, u, p1, p2);
}

bool stepGreedy(Commands& c, const Unit& u, int target) {
    int from = u.pos;
    int cur = distance(from, target);
    int p1 = -1, bd = cur;
    for (int nb : neighbors(from)) {
        if (!passable[nb] || occ[nb] != -1 || claimed[nb]) continue;
        int d = distance(nb, target);
        if (d < bd) { bd = d; p1 = nb; }
    }
    if (p1 < 0) return false;
    int p2 = -1;
    if (fast(u.kind) && bd > 1) {
        char t = O->tiles[p1];
        if (t != '~' && t != 'T') {
            int bd2 = bd;
            for (int nb : neighbors(p1)) {
                if (nb == from || !passable[nb] || occ[nb] != -1 || claimed[nb] || nb == p1) continue;
                int d = distance(nb, target);
                if (d < bd2) { bd2 = d; p2 = nb; }
            }
        }
    }
    commitMove(c, u, p1, p2);
    return true;
}

bool tryCharge(Commands& c, const Unit& u) {
    const Unit* tgt = nullptr; int bh = INF, bdist = 99;
    for (auto f : foes) {
        int d = distance(u.pos, f->pos);
        if (d >= 2 && d <= 3 && (f->hp < bh || (f->hp == bh && d < bdist))) { bh = f->hp; bdist = d; tgt = f; }
    }
    if (!tgt) return false;
    int from = u.pos;
    auto freeCell = [&](int p) { return passable[p] && occ[p] == -1 && !claimed[p]; };
    auto soft = [&](int p) { char t = O->tiles[p]; return t == '~' || t == 'T'; };
    int bp1 = -1, bp2 = -1;
    for (int p1 : neighbors(from)) {
        if (!freeCell(p1) || soft(p1) && false) continue;
        if (distance(p1, tgt->pos) == 1 && !soft(p1)) { bp1 = p1; bp2 = -1; break; }
        if (soft(p1)) continue;
        for (int p2 : neighbors(p1)) {
            if (p2 == from || !freeCell(p2) || soft(p2)) continue;
            if (distance(p2, tgt->pos) == 1) { bp1 = p1; bp2 = p2; break; }
        }
        if (bp1 >= 0) break;
    }
    if (bp1 < 0) return false;
    int fin = bp2 >= 0 ? bp2 : bp1;
    c.step_attack(u.id, bp1, tgt->id, bp2);
    occ[from] = -1; occ[fin] = ME; claimed[bp1] = true; claimed[fin] = true;
    return true;
}

}  // namespace

namespace {

bool nearResv(int p, int lim) {
    for (int r : resv) if (distance(p, r) <= lim) return true;
    return false;
}

int countFree(int p) {
    static int stamp[N];
    static int cur = 0;
    static int q[64], dep[64];
    cur++;
    int h = 0, t = 0, cf = 0;
    q[t] = p; dep[t] = 0; t++; stamp[p] = cur;
    while (h < t) {
        int cc = q[h], d = dep[h]; h++;
        if (d >= 2 && passable[cc] && occ[cc] == -1) cf++;
        if (d == 3) continue;
        for (int nb : neighbors(cc))
            if (stamp[nb] != cur && t < 64) { stamp[nb] = cur; q[t] = nb; dep[t] = d + 1; t++; }
    }
    return cf;
}

int g_failUntil[32];

int findSite(const Obs& o, int kind, int pref, bool front) {
    if (RND < g_failUntil[kind & 31]) return -1;
    int best = -1, bs = INF, iter = 0;
    for (int p : g_ring) {
        if ((++iter & 31) == 0 && o.elapsed_us() > 6000) break;
        char t = o.tiles[p];
        if (t != '.' && t != '^') continue;
        if (nearResv(p, 4) || isBad(p)) continue;
        if (radius(kind) && g_stage >= 0 && distance(p, g_stage) < 4) continue;
        if (!o.can_build(kind, p)) continue;
        if (kind == Barracks || kind == Castle) {
            if (countFree(p) < 9) continue;
        }
        int s = front ? distance(p, pref) * 2 + distance(p, g_myBase) : distance(p, g_myBase) * 2 + distance(p, pref);
        if (s < bs) { bs = s; best = p; }
    }
    if (best < 0) g_failUntil[kind & 31] = RND + 6;
    return best;
}

bool oreOk(const Obs& o, const Ore& m) {
    if (m.left == 0 || m.owner >= 0) return false;
    int dMe = distance(m.pos, g_myBase);
    if (dMe > 36) return false;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if ((int)i == ME || !o.alive[i]) continue;
        if (distance(m.pos, o.bases[i]) + 3 <= dMe) return false;
    }
    return true;
}

bool buildBeacon(const Obs& o, Commands& c, int& budget, int tgt = -1, int minTd = 6) {
    if (budget < prices[Beacon]) return false;
    for (auto b : myB) if (b->kind == Beacon && b->left > 0) return false;
    int tOre = -1, td = INF;
    if (tgt >= 0) {
        tOre = tgt;
        for (auto b : myB) if (extends(b->kind)) td = std::min(td, distance(b->pos, tgt));
    } else {
        for (auto& m : o.ores) {
            if (!oreOk(o, m)) continue;
            int dm = INF;
            for (auto b : myB) if (extends(b->kind)) dm = std::min(dm, distance(b->pos, m.pos));
            if (dm < td) { td = dm; tOre = m.pos; }
        }
    }
    if (tOre < 0 || td <= minTd) return false;
    int bestP = -1, bs = INF;
    for (int p = 0; p < N; p++) {
        if ((p & 63) == 0 && o.elapsed_us() > 6000) break;
        char t = o.tiles[p];
        if (t != '.' && t != '^') continue;
        int d = distance(p, tOre);
        if (d >= td - 1) continue;
        if (nearResv(p, 3) || isBad(p)) continue;
        if (!o.can_build(Beacon, p)) continue;
        if (d < bs) { bs = d; bestP = p; }
    }
    if (bestP < 0) return false;
    recBuild(c, Beacon, bestP);
    resv.push_back(bestP);
    budget -= prices[Beacon];
    return true;
}

// forward castle near the most advanced contested shrine. returns true if an order was issued
int fwdCastle(const Obs& o, Commands& c, int& budget) {
    int bi = -1, bd = -1;
    for (size_t i = 0; i < o.sites.size(); ++i) {
        int dMe = distance(o.sites[i].pos, g_myBase), dEn = INF;
        for (size_t k = 0; k < o.bases.size() && k < o.alive.size(); ++k)
            if ((int)k != ME && o.alive[k]) dEn = std::min(dEn, distance(o.sites[i].pos, o.bases[k]));
        if (dMe > dEn + 3 || dMe < 8) continue;
        bool has = false;
        for (auto b : myB)
            if (b->kind == Castle && (distance(b->pos, o.sites[i].pos) <= 8 || (o.sites[i].second >= 0 && distance(b->pos, o.sites[i].second) <= 8))) has = true;
        if (has) continue;
        if (bi < 0 || dMe < bd) { bd = dMe; bi = (int)i; }
    }
    if (bi < 0) return 0;
    const Site& s = o.sites[bi];
    int tdm = INF;
    for (auto b : myB) if (extends(b->kind) && b->left == 0) tdm = std::min(tdm, distance(b->pos, s.pos));
    if (tdm <= 9 && budget < prices[Castle]) return 2;
    if (budget >= prices[Castle]) {
        int best = -1, bs = INF;
        for (int p = 0; p < N; p++) {
            int d = distance(p, s.pos);
            if (s.second >= 0) d = std::min(d, distance(p, s.second));
            if (d < 3 || d > 6) continue;
            char t = o.tiles[p];
            if (t != '.' && t != '^') continue;
            if (nearResv(p, 4) || isBad(p)) continue;
            if (!o.can_build(Castle, p)) continue;
            int sc = std::abs(d - 4) * 3 + distance(p, g_myBase) / 2;
            if (sc < bs) { bs = sc; best = p; }
        }
        if (best >= 0) {
            recBuild(c, Castle, best);
            resv.push_back(best);
            budget -= prices[Castle];
            return 1;
        }
    }
    return buildBeacon(o, c, budget, s.pos, 9) ? 1 : 0;
}

bool buildCollector(const Obs& o, Commands& c, int& budget) {
    int bestP = -1, bestOre = -1, bs = INF;
    for (auto& m : o.ores) {
        if (!oreOk(o, m)) continue;
        bool used = false;
        for (int r : resvOre) if (r == m.pos) used = true;
        if (used) continue;
        for (int q : neighbors(m.pos)) {
            if (nearResv(q, 3) || isBad(q)) continue;
            if (!o.can_build(Collector, q, m.pos)) continue;
            int s = distance(q, g_myBase) * 2 - ((o.tiles[m.pos] == '*') ? 3 : 0);
            if (s < bs) { bs = s; bestP = q; bestOre = m.pos; }
        }
    }
    if (bestP < 0) return false;
    recBuild(c, Collector, bestP, bestOre);
    resv.push_back(bestP);
    resvOre.push_back(bestOre);
    budget -= prices[Collector];
    return true;
}

int chooseUnit(const Obs& o, int armyN) {
    double w[11] = {0};
    double rng = g_seen[Archer] + g_seen[Gunner] + g_seen[Rider];
    double spr = g_seen[Spear];
    double kn = g_seen[Knight] + g_seen[Scout] + g_seen[Rider] * 0.5;
    if (o.age == 1) { w[Spear] = 1.5; w[Shield] = 4; w[Archer] = 1.5; }
    else { w[Knight] = 4; w[Shield] = 4; w[Spear] = 1; w[Archer] = 1; w[Sapper] = armyN >= 20 ? 0.5 : 0; }
    if (armyN >= 10) w[Medic] = 1.5;
    if (o.unlocked(Gunner)) w[Gunner] = 3;
    if (rng >= 6 && rng >= spr) { w[Knight] *= 1.5; w[Shield] *= 1.5; w[Spear] *= 0.3; w[Archer] *= 0.5; }
    if (spr >= 6 && spr > rng) { w[Archer] *= 2; w[Gunner] *= 2; w[Knight] *= 0.7; }
    if (kn >= 4) w[Spear] *= 3;
    if (o.age >= 3 && armyN >= 25) { w[Trebuchet] = 1.2; w[Sapper] = 1.0; }
    if (o.money >= 600 && o.age >= 3) { w[Spear] *= 0.3; w[Archer] *= 0.3; w[Knight] *= 2; w[Gunner] *= 1.5; }
    if (cnt[Medic] >= 5) w[Medic] = 0;
    if (cnt[Sapper] >= 10) w[Sapper] = 0;
    if (cnt[Trebuchet] >= 8) w[Trebuchet] = 0;
    int best = -1; double bs = -1;
    for (int k = 0; k <= 10; k++) {
        if (w[k] <= 0 || !o.unlocked(k)) continue;
        double s = w[k] / (1.0 + cnt[k]);
        if (s > bs) { bs = s; best = k; }
    }
    return best;
}

void econ2(const Obs& o, Commands& c, int armyN, bool danger, int pref) {
    int budget = o.money, pop = o.pop;
    int nCol = 0, nColA = 0, nBar = 0, nBarA = 0, nCas = 0, nCasA = 0, nAca = 0, nAcaA = 0;
    for (auto b : myB) {
        bool done = b->left == 0;
        switch (b->kind) {
            case Collector: nColA++; if (done) nCol++; break;
            case Barracks: nBarA++; if (done) nBar++; break;
            case Castle: nCasA++; if (done) nCas++; break;
            case Academy: nAcaA++; if (done) nAca++; break;
            default: break;
        }
    }
    bool upgrading = o.upgrade > 0 || (RND - g_upRound) < 3;
    int saveFor = 0, builds = 0;
    auto doBuild = [&](int kind, bool front) -> bool {
        if (budget < prices[kind]) { if (!saveFor) saveFor = prices[kind]; return false; }
        if (builds >= 2) return false;
        int p = findSite(o, kind, pref, front);
        if (p < 0) return false;
        recBuild(c, kind, p);
        resv.push_back(p);
        budget -= prices[kind]; builds++;
        if (kind == Barracks) nBarA++;
        else if (kind == Castle) nCasA++;
        else if (kind == Academy) nAcaA++;
        return true;
    };
    auto doCollector = [&]() -> bool {
        if (budget < prices[Collector]) { if (!saveFor) saveFor = prices[Collector]; return false; }
        if (builds >= 2) return false;
        if (!buildCollector(o, c, budget)) return false;
        builds++; nColA++; return true;
    };
    auto growTo = [&](int target) {
        for (int it = 0; it < 2; it++) {
            if (saveFor || nColA >= target) return;
            if (!doCollector()) {
                if (!saveFor && budget >= prices[Collector] && builds < 2 && buildBeacon(o, c, budget)) builds++;
                return;
            }
        }
    };
    int minArmy = std::min(4 + RND / 14, 28) + (danger ? 3 : 0);
    minArmy = std::max(minArmy, std::min(40, (int)(g_pressure * 1.5)));
    {
        double share = armyN >= minArmy ? 1.0 : (armyN * 2 >= minArmy ? 0.5 : 0.3);
        g_infra += share * std::max(1, o.income);
        if (g_infra > o.money) g_infra = o.money;
    }
    int b0 = budget;
    if (nColA < 2) doCollector();
    if (nBarA < 1) doBuild(Barracks, false);
    if (nColA < 2) doCollector();
    growTo(o.age == 1 ? (upgrading ? 8 : (RND < 12 ? 2 : 4)) : 6);
    if (!upgrading && !saveFor) {
        if (o.age == 1 && nCol >= 3 && nBar >= 1 && RND >= 25) {
            if (budget >= 280) { c.upgrade(); budget -= 280; g_upRound = RND; }
            else saveFor = 280;
        } else if (o.age == 2 && nCas >= 1) {
            if (budget >= 520) { c.upgrade(); budget -= 520; g_upRound = RND; }
            else saveFor = 520;
        }
    }
    if (o.age >= 2 && nCasA < 1 && !saveFor) doBuild(Castle, true);
    if (o.age >= 3 && nAcaA < 1 && !saveFor) doBuild(Academy, false);
    if (nAca >= 1 && o.research < 0 && !saveFor) {
        static const int order[3] = {Mining, Veterans, Powder};
        for (int t : order) {
            if (o.mask & (1 << t)) continue;
            if (t == Mining && nCol < 3) continue;
            if (t == Powder && budget < 450) break;
            if (o.can_research(t) && budget >= tech_price(t)) { c.research(t); budget -= tech_price(t); }
            else if (budget < tech_price(t)) saveFor = tech_price(t);
            break;
        }
    }
    growTo(10);
    int barTarget = 1 + (nCol >= 3) + (o.age >= 2) + (RND > 150) + (RND > 300);
    if (nBarA < barTarget && !saveFor) doBuild(Barracks, false);
    if (o.age >= 3 && nCas >= 1 && RND >= 250 && !danger && !saveFor && armyN >= 20 && nColA >= 5 && builds < 2 && o.money >= 350) {
        int r = fwdCastle(o, c, budget);
        if (r == 1) builds++;
        else if (r == 2) saveFor = prices[Castle];
    }
    if (pop + 3 >= o.cap && o.cap < 110 && !saveFor) {
        if (o.age >= 2 && nCasA < 4) doBuild(Castle, true);
        else if (nBarA < 7) doBuild(Barracks, false);
    }
    if (o.age >= 2 && nCasA < (RND < 130 ? 1 : RND < 250 ? 2 : 3) + (g_pressure >= 8 ? 1 : 0) && !saveFor) doBuild(Castle, true);
    if (budget >= 200 && nBarA < 8 && pop + 6 < o.cap && !saveFor) doBuild(Barracks, false);
    g_infra = std::max(0.0, g_infra - (b0 - budget));
    if (!saveFor) g_infra = 0;
    else if (g_infra > saveFor) g_infra = saveFor;
    bool emergency = danger && armyN * 5 < minArmy * 3;
    for (auto b : myB) {
        if (b->left != 0) continue;
        if (b->kind != Barracks && b->kind != Castle) continue;
        if (b->training >= 0 && b->training <= Trebuchet) cnt[b->training]++;
    }
    for (auto b : myB) {
        if (b->left != 0) continue;
        if (b->kind != Barracks && b->kind != Castle) continue;
        int maxQ = (b->kind == Castle ? 3 : 2) + (budget >= 150 ? 1 : 0) + (budget >= 300 ? 1 : 0);
        int q = b->queue;
        while (q < maxQ) {
            int k = chooseUnit(o, armyN);
            if (k < 0) break;
            int pr = prices[k];
            bool allow = budget >= pr && (budget - pr >= g_infra || emergency);
            if (!allow) break;
            if (pop + weight(k) > o.cap) break;
            c.train(b->id, k);
            budget -= pr; pop += weight(k); cnt[k]++; q++;
        }
    }
}

void econ(const Obs& o, Commands& c, int armyN, bool danger, int pref) {
    int budget = o.money, pop = o.pop;
    int nCol = 0, nColA = 0, nBar = 0, nBarA = 0, nCas = 0, nCasA = 0, nAca = 0, nAcaA = 0;
    for (auto b : myB) {
        bool done = b->left == 0;
        switch (b->kind) {
            case Collector: nColA++; if (done) nCol++; break;
            case Barracks: nBarA++; if (done) nBar++; break;
            case Castle: nCasA++; if (done) nCas++; break;
            case Academy: nAcaA++; if (done) nAca++; break;
            default: break;
        }
    }
    bool upgrading = o.upgrade > 0 || (RND - g_upRound) < 3;
    int saveFor = 0, builds = 0;
    auto doBuild = [&](int kind, bool front) -> bool {
        if (budget < prices[kind]) { if (!saveFor) saveFor = prices[kind]; return false; }
        if (builds >= 2) return false;
        int p = findSite(o, kind, pref, front);
        if (p < 0) return false;
        c.build(kind, p);
        resv.push_back(p);
        budget -= prices[kind]; builds++;
        if (kind == Barracks) nBarA++;
        else if (kind == Castle) nCasA++;
        else if (kind == Academy) nAcaA++;
        return true;
    };
    auto doCollector = [&]() -> bool {
        if (budget < prices[Collector]) { if (!saveFor) saveFor = prices[Collector]; return false; }
        if (builds >= 2) return false;
        if (!buildCollector(o, c, budget)) return false;
        builds++; nColA++; return true;
    };
    int colTarget = o.age == 1 ? (upgrading ? 8 : (RND < 12 ? 2 : 4)) : 10;
    bool colFail = false;
    auto growEco = [&]() {
        if (nColA >= colTarget) return;
        if (!doCollector()) {
            if (budget >= prices[Collector] && builds < 2 && buildBeacon(o, c, budget)) builds++;
            else colFail = true;
        }
    };
    if (nColA < 2) doCollector();
    if (nBarA < 1) doBuild(Barracks, false);
    if (nColA < 2) doCollector();
    if (!saveFor) growEco();
    if (!saveFor && nColA < colTarget) growEco();
    bool danger2 = danger || armyN < 3 + RND / 25;
    if (!upgrading && !saveFor) {
        if (o.age == 1 && nCol >= 3 && nBar >= 1 && RND >= 25) {
            if (budget >= 280) { c.upgrade(); budget -= 280; g_upRound = RND; }
            else if (!danger2 || RND > 60) saveFor = 280;
        } else if (o.age == 2 && nCas >= 1) {
            if (budget >= 520) { c.upgrade(); budget -= 520; g_upRound = RND; }
            else saveFor = 520;
        }
    }
    if (o.age >= 2 && nCasA < 1 && !saveFor) doBuild(Castle, true);
    int barTarget = 1 + (nCol >= 3) + (o.age >= 2) + (RND > 150) + (RND > 300);
    if (nBarA < barTarget && !saveFor) doBuild(Barracks, false);
    if (pop + 3 >= o.cap && o.cap < 110 && !saveFor) {
        if (o.age >= 2 && nCasA < 4) doBuild(Castle, true);
        else if (nBarA < 7) doBuild(Barracks, false);
    }
    if (o.age >= 2 && nCasA < (RND < 200 ? 1 : 2) && !saveFor) doBuild(Castle, true);
    if (o.age >= 3 && nAcaA < 1 && !saveFor) doBuild(Academy, false);
    if (nAca >= 1 && o.research < 0) {
        static const int order[3] = {Mining, Veterans, Powder};
        for (int t : order) {
            if (o.mask & (1 << t)) continue;
            if (t == Mining && nCol < 3) continue;
            if (o.can_research(t) && budget >= tech_price(t)) { c.research(t); budget -= tech_price(t); }
            else if (budget < tech_price(t) && !saveFor) saveFor = tech_price(t);
            break;
        }
    }
    int minArmy = 3 + RND / 25 + (danger ? 4 : 0);
    for (auto b : myB) {
        if (b->left != 0) continue;
        if (b->kind != Barracks && b->kind != Castle) continue;
        if (b->training >= 0 && b->training <= Trebuchet) cnt[b->training]++;
    }
    for (auto b : myB) {
        if (b->left != 0) continue;
        if (b->kind != Barracks && b->kind != Castle) continue;
        int maxQ = b->kind == Castle ? 3 : 2;
        int q = b->queue;
        while (q < maxQ) {
            int k = chooseUnit(o, armyN);
            if (k < 0) break;
            int pr = prices[k];
            bool allow = budget >= pr && (budget - pr >= saveFor || armyN < minArmy);
            if (!allow) break;
            if (pop + weight(k) > o.cap) break;
            c.train(b->id, k);
            budget -= pr; pop += weight(k); cnt[k]++; q++;
        }
    }
}

}  // namespace

namespace {

int walkPath(int start, const int* dist, int steps) {
    int cur = start;
    for (int i = 0; i < steps; i++) {
        int best = -1, bd = dist[cur];
        for (int nb : neighbors(cur)) if (passable[nb] && dist[nb] < bd) { bd = dist[nb]; best = nb; }
        if (best < 0) break;
        cur = best;
    }
    return cur;
}

int startNearBase(const int* dist) {
    int best = -1, bd = INF;
    for (int p : g_ring) if (distance(p, g_myBase) == 2 && passable[p] && dist[p] < bd) { bd = dist[p]; best = p; }
    return best;
}

int g_mode = 0;
int g_armyN = 0;
bool g_danger = false;

int g_totalN = 0;
int g_threatN = 0;
std::vector<std::pair<int, int>> g_gar;
int distG[4][N];

const Unit* findMine(int id) { for (auto u : mine) if (u->id == id) return u; return nullptr; }
int garSiteOf(int id) { for (auto& p : g_gar) if (p.first == id) return p.second; return -1; }
bool garEligible(int kind) { return kind == Spear || kind == Shield || kind == Archer || kind == Gunner; }

int g_siteLoss[4] = {0, 0, 0, 0};
int g_sitePause[4] = {0, 0, 0, 0};

void assignGarrison(const Obs& o) {
    int nS = (int)std::min<size_t>(o.sites.size(), 4);
    for (auto& pr : g_gar) {
        if (!findMine(pr.first) && pr.second >= 0 && pr.second < 4) {
            if (++g_siteLoss[pr.second] >= 3) {
                g_siteLoss[pr.second] = 0;
                for (int k = 0; k < 4; k++) g_sitePause[k] = RND + 100;
            }
        }
    }
    int G = RND < 100 ? 2 : RND < 250 ? 3 : RND < 450 ? 4 : 6;
    bool want[4] = {false, false, false, false};
    int have[4] = {0, 0, 0, 0};
    std::vector<int> ord;
    for (int i = 0; i < nS; i++) {
        ord.push_back(i);
        int dMe = distance(o.sites[i].pos, g_myBase), dEn = INF;
        for (size_t k = 0; k < o.bases.size() && k < o.alive.size(); ++k)
            if ((int)k != ME && o.alive[k]) dEn = std::min(dEn, distance(o.sites[i].pos, o.bases[k]));
        want[i] = dMe <= dEn + 3 && RND >= g_sitePause[i];
    }
    std::sort(ord.begin(), ord.end(), [&](int a, int b) {
        return distance(o.sites[a].pos, g_myBase) < distance(o.sites[b].pos, g_myBase);
    });
    std::vector<std::pair<int, int>> keep;
    for (auto& pr : g_gar) {
        const Unit* u = findMine(pr.first);
        if (!u || !garEligible(u->kind) || pr.second >= nS || !want[pr.second] || have[pr.second] >= G) continue;
        keep.push_back(pr); have[pr.second]++;
    }
    g_gar = keep;
    for (int i : ord) {
        if (!want[i]) continue;
        while (have[i] < G) {
            const Unit* best = nullptr; int bd = INF;
            for (auto u : mine) {
                if (!garEligible(u->kind) || garSiteOf(u->id) >= 0) continue;
                int d = distance(u->pos, o.sites[i].pos);
                if (d < bd) { bd = d; best = u; }
            }
            if (!best) break;
            g_gar.push_back({best->id, i}); have[i]++;
        }
    }
    for (int i = 0; i < nS; i++) if (have[i] > 0) {
        std::vector<int> s{o.sites[i].pos};
        if (o.sites[i].second >= 0) s.push_back(o.sites[i].second);
        bfs(s, distG[i]);
    }
}

void armyOrders(const Obs& o, Commands& c) {
    int bestT = -1, bd = INF;
    for (size_t i = 0; i < o.bases.size(); ++i) {
        if ((int)i == ME || i >= o.alive.size() || !o.alive[i]) continue;
        int d = distance(o.bases[i], g_myBase);
        if (d < bd) { bd = d; bestT = (int)i; }
    }
    g_target = bestT;
    g_threatN = 0;
    assignGarrison(o);
    std::vector<int> src;
    if (g_target >= 0) { src.push_back(o.bases[g_target]); for (int nb : neighbors(o.bases[g_target])) src.push_back(nb); }
    bfs(src, distA);
    bfs(anchors, distR);
    {
        int st = startNearBase(distR);
        int steps = 5;
        g_stage = st >= 0 ? walkPath(st, distR, steps) : g_myBase;
        for (int it = 0; it < 10 && st >= 0; it++) {
            bool nearP = false;
            for (auto b : myB) if ((b->kind == Barracks || b->kind == Castle) && distance(b->pos, g_stage) <= 3) nearP = true;
            if (!nearP) break;
            steps += 2;
            g_stage = walkPath(st, distR, steps);
        }
        std::vector<int> s{g_stage};
        bfs(s, distS);
    }
    int threat = -1, tbd = INF;
    for (auto f : foes) {
        int dm = INF;
        for (auto b : myB) dm = std::min(dm, distance(f->pos, b->pos));
        if (dm <= 8 && f->kind != Scout) g_threatN++;
        if (dm <= 8 && dm < tbd) { tbd = dm; threat = f->pos; }
    }
    {
        // refine: only core buildings count as defended assets
        int t2 = -1, tb2 = INF;
        for (auto f : foes) {
            if (f->kind == Scout) continue;
            int dm = INF;
            for (auto b : myB) {
                int k = b->kind;
                if (k == Base || k == Castle || k == Barracks || k == Academy || k == Workshop || k == Tower || k == Cannon)
                    dm = std::min(dm, distance(f->pos, b->pos));
            }
            if (dm <= 6 && dm < tb2) { tb2 = dm; t2 = f->pos; }
        }
        (void)t2;
        int coreFoes = 0;
        for (auto f : foes) {
            if (f->kind == Scout) continue;
            int dm = INF;
            for (auto b : myB) {
                int k = b->kind;
                if (k == Base || k == Castle || k == Barracks || k == Academy || k == Workshop)
                    dm = std::min(dm, distance(f->pos, b->pos));
            }
            if (dm <= 7) coreFoes++;
        }
        (void)coreFoes;
        g_pressure = std::max(g_pressure * 0.985, (double)g_threatN);
        int baseFoes = 0;
        for (auto f : foes) if (f->kind != Scout && distance(f->pos, g_myBase) <= 6) baseFoes++;
        if (threat < 0) {
            for (size_t i = 0; i < o.sites.size(); ++i) {
                const Site& s = o.sites[i];
                if (distance(s.pos, g_myBase) > 12) continue;
                int n = 0, np = -1, nd2 = INF;
                for (auto f : foes) {
                    if (f->kind == Scout) continue;
                    int d = distance(f->pos, s.pos);
                    if (s.second >= 0) d = std::min(d, distance(f->pos, s.second));
                    if (d <= 4) { n++; if (d < nd2) { nd2 = d; np = f->pos; } }
                }
                if (n >= 2) { threat = np; g_threatN = std::max(g_threatN, n); break; }
            }
        }
        if (g_attack && baseFoes < 8) threat = -1;
    }
    if (threat >= 0) { std::vector<int> s{threat}; bfs(s, distT); }
    g_danger = threat >= 0;
    int totalN = 0, mainN = 0;
    for (auto u : mine) if (u->kind != Medic) { totalN++; if (garSiteOf(u->id) < 0) mainN++; }
    g_armyN = mainN; g_totalN = totalN;
    int thr = RND < 200 ? 99 : RND < 400 ? 26 : RND < 600 ? 34 : 40;
    {
        int nEn = 0;
        for (size_t i = 0; i < o.alive.size(); ++i) if ((int)i != ME && o.alive[i]) nEn++;
        if (nEn >= 2) thr = std::max(thr, RND < 300 ? 99 : 46);
    }
    if (!g_attack && mainN >= thr) g_attack = true;
    if (g_attack && mainN < 10) g_attack = false;
    {
        int myS = 0, cT[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        for (auto& s : o.sites) {
            if (s.owner == ME) myS++;
            else if (s.owner >= 0 && s.owner < 8) cT[s.owner]++;
        }
        int maxE = 0;
        for (int t = 0; t < 8; t++) if (t != ME) maxE = std::max(maxE, cT[t]);
        (void)maxE;
        bool deficit = myS < (int)o.sites.size();
        int needN = myS >= 2 ? 50 : 24, contN = myS >= 2 ? 30 : 14;
        if (!g_war && deficit && mainN >= needN && RND >= 250) g_war = true;
        if (g_war && (!deficit || mainN < contN)) g_war = false;
    }
    int mode = threat >= 0 ? 2 : ((g_attack || g_war) ? 1 : 0);
    g_mode = mode;
    const int* goal = mode == 2 ? distT : mode == 1 ? distA : distS;
    g_goalPos = mode == 2 ? threat : mode == 1 ? (g_target >= 0 ? o.bases[g_target] : -1) : g_stage;
    bool turtle = (mode == 2 && mainN * 10 < g_threatN * 7);
    if (turtle) { goal = distS; g_goalPos = g_stage; }
    if (mode == 1 && g_war) {
        {
            int bi = -1, bdd = INF;
            for (size_t i = 0; i < o.sites.size(); ++i) {
                if (o.sites[i].owner == ME) continue;
                int d = distance(o.sites[i].pos, g_myBase);
                if (d < bdd) { bdd = d; bi = (int)i; }
            }
            if (bi >= 0) {
                std::vector<int> s{o.sites[bi].pos};
                if (o.sites[bi].second >= 0) s.push_back(o.sites[bi].second);
                static int distSh[N];
                bfs(s, distSh);
                goal = distSh;
                g_goalPos = o.sites[bi].pos;
            }
        }
    }
    int baseId = -1;
    for (auto b : foeB) if (b->kind == Base && b->team == g_target) baseId = b->id;
    auto umbrellaDist = [&](int pos) {
        int d = INF;
        for (auto b : myB) {
            int k = b->kind;
            if ((k == Castle || k == Base || k == Tower || k == Cannon) && b->left == 0) d = std::min(d, distance(pos, b->pos));
        }
        return d;
    };

    std::vector<const Unit*> order;
    for (auto u : mine) if (garSiteOf(u->id) < 0) order.push_back(u);
    std::sort(order.begin(), order.end(), [&](const Unit* a, const Unit* b) {
        int da = goal[a->pos], db = goal[b->pos];
        if (da != db) return da < db;
        return a->id < b->id;
    });
    std::vector<int> ds;
    for (auto u : order) if (u->kind != Medic && goal[u->pos] < INF) ds.push_back(goal[u->pos]);
    int dm = ds.empty() ? 0 : ds[std::min<size_t>(ds.size() - 1, ds.size() * 4 / 10)];

    int dr = ds.empty() ? 0 : ds[std::min<size_t>(ds.size() - 1, ds.size() * 7 / 10)];
    // garrison units
    for (auto& pr : g_gar) {
        const Unit* up = findMine(pr.first);
        if (!up) continue;
        const Unit& u = *up;
        const Site& s = o.sites[pr.second];
        {
            int fo = 0, mi = 0;
            for (auto f : foes) {
                int d = distance(f->pos, s.pos);
                if (s.second >= 0) d = std::min(d, distance(f->pos, s.second));
                if (d <= 6 && f->kind != Scout) fo++;
            }
            for (auto& q : g_gar) if (q.second == pr.second) mi++;
            if (fo >= 2 * mi + 2 && minDistAnchor(u.pos) >= 0) {
                if (distS[u.pos] > 1 && distS[u.pos] < INF) stepToward(c, u, distS);
                continue;
            }
        }
        if (soldierInRange(u) || buildingInRange(u)) continue;
        int dA = distance(u.pos, s.pos);
        if (s.second >= 0) dA = std::min(dA, distance(u.pos, s.second));
        if (dA <= 2) continue;
        stepToward(c, u, distG[pr.second]);
    }

    for (auto up : order) {
        if (o.elapsed_us() > 6000) break;
        const Unit& u = *up;
        int gd = goal[u.pos];
        if (u.kind == Medic) {
            bool need = false;
            for (auto v : mine) if (v->id != u.id && distance(v->pos, u.pos) <= 2 && v->hp < health[v->kind]) need = true;
            if (need) continue;
            if (mode == 1 && gd <= dm) continue;
            if (mode == 0 && gd <= 2) continue;
            stepToward(c, u, goal);
            continue;
        }
        bool stuck = (mode == 1 && u.stationary >= 12 && u.kind != Trebuchet && u.kind != Ballista);
        if (!stuck && soldierInRange(u)) continue;
        if (!stuck && (valBuildingInRange(u) || (mode != 1 && buildingInRange(u)))) {
            if (mode == 1 && baseId >= 0 && g_target >= 0 && distance(u.pos, o.bases[g_target]) - 1 <= rangeOf(u.kind)) c.attack(u.id, baseId);
            continue;
        }
        if ((mode == 0 || turtle) && gd <= 1) continue;
        if (u.kind == Knight && !turtle && tryCharge(c, u)) continue;
        const Unit* nearF = nullptr; int nd = 99;
        for (auto f : foes) { int d = distance(u.pos, f->pos); if (d < nd) { nd = d; nearF = f; } }
        int A = (u.kind == Archer || u.kind == Gunner) ? 6 : 4;
        if (nearF && nd <= (turtle ? 2 : A)) { if (stepGreedy(c, u, nearF->pos)) continue; }
        if (mode == 1 && gd < dr - 3 && u.stationary < 4) continue;
        stepToward(c, u, goal);
    }
}

void armyOrdersOld(const Obs& o, Commands& c) {
    int bestT = -1, bd = INF;
    for (size_t i = 0; i < o.bases.size(); ++i) {
        if ((int)i == ME || i >= o.alive.size() || !o.alive[i]) continue;
        int d = distance(o.bases[i], g_myBase);
        if (d < bd) { bd = d; bestT = (int)i; }
    }
    g_target = bestT;
    std::vector<int> src;
    if (g_target >= 0) { src.push_back(o.bases[g_target]); for (int nb : neighbors(o.bases[g_target])) src.push_back(nb); }
    bfs(src, distA);
    bfs(anchors, distR);
    {
        int st = startNearBase(distR);
        g_stage = st >= 0 ? walkPath(st, distR, 5) : g_myBase;
        std::vector<int> s{g_stage};
        bfs(s, distS);
    }
    int threat = -1, tbd = INF;
    for (auto f : foes) {
        int dm = INF;
        for (auto b : myB) dm = std::min(dm, distance(f->pos, b->pos));
        if (dm <= 8 && dm < tbd) { tbd = dm; threat = f->pos; }
    }
    if (threat >= 0) { std::vector<int> s{threat}; bfs(s, distT); }
    g_danger = threat >= 0;
    int armyN = 0;
    for (auto u : mine) if (u->kind != Medic) armyN++;
    g_armyN = armyN;
    int thr = RND < 120 ? 14 : RND < 250 ? 20 : RND < 400 ? 28 : 36;
    if (!g_attack && armyN >= thr) g_attack = true;
    if (g_attack && armyN < std::max(6, thr / 3)) g_attack = false;
    if (o.pop >= o.cap - 1 && armyN >= 12) g_attack = true;
    if (!g_ready && armyN >= 8) g_ready = true;
    if (g_ready && armyN < 4) g_ready = false;
    int mode = threat >= 0 ? 2 : (g_attack ? 1 : 0);
    g_mode = mode;
    const int* goal = mode == 2 ? distT : mode == 1 ? distA : (g_ready ? distR : distS);

    int baseId = -1;
    for (auto b : foeB) if (b->kind == Base && b->team == g_target) baseId = b->id;

    std::vector<const Unit*> order(mine.begin(), mine.end());
    std::sort(order.begin(), order.end(), [&](const Unit* a, const Unit* b) {
        int da = goal[a->pos], db = goal[b->pos];
        if (da != db) return da < db;
        return a->id < b->id;
    });
    std::vector<int> ds;
    for (auto u : order) if (u->kind != Medic && goal[u->pos] < INF) ds.push_back(goal[u->pos]);
    int dm = ds.empty() ? 0 : ds[std::min<size_t>(ds.size() - 1, ds.size() * 4 / 10)];

    for (auto up : order) {
        if (o.elapsed_us() > 6000) break;
        const Unit& u = *up;
        int gd = goal[u.pos];
        if (u.kind == Medic) {
            bool need = false;
            for (auto v : mine) if (v->id != u.id && distance(v->pos, u.pos) <= 2 && v->hp < health[v->kind]) need = true;
            if (need) continue;
            if (mode == 1 && gd <= dm) continue;
            if (mode == 0 && g_ready && minDistAnchor(u.pos) <= 3) continue;
            if (mode == 0 && !g_ready && gd <= 2) continue;
            stepToward(c, u, goal);
            continue;
        }
        if (soldierInRange(u)) continue;
        if (buildingInRange(u)) {
            if (mode == 1 && baseId >= 0 && distance(u.pos, g_target >= 0 ? o.bases[g_target] : 0) - 1 <= rangeOf(u.kind)) c.attack(u.id, baseId);
            continue;
        }
        if (mode == 0 && g_ready && minDistAnchor(u.pos) <= 2) continue;
        if (mode == 0 && !g_ready && gd <= 1) continue;
        // knight charge
        if (u.kind == Knight && tryCharge(c, u)) continue;
        // aggro
        const Unit* nearF = nullptr; int nd = 99;
        for (auto f : foes) { int d = distance(u.pos, f->pos); if (d < nd) { nd = d; nearF = f; } }
        int A = (u.kind == Archer || u.kind == Gunner) ? 6 : 4;
        if (nearF && nd <= A) { if (stepGreedy(c, u, nearF->pos)) continue; }
        if (mode == 1 && gd > dm + 3) continue;
        stepToward(c, u, goal);
    }
}

}  // namespace

void act(const arena::Obs& o, arena::Commands& c) {
    setup(o);
    if (g_myBase < 0) init(o);
    for (auto& is : o.issues) {
        int r = (int)is.reason;
        if (r == (int)Problem::Superseded || r == (int)Problem::Stopped || r == (int)Problem::Funds) continue;
        for (auto& b : g_prevBuilds) if (b.idx == is.index) g_bad.push_back({b.pos, RND + 60});
    }
    g_lastBuilds.clear();
    pickAnchors(o);
    armyOrders(o, c);
    int pref = g_stage >= 0 ? g_stage : g_myBase;
    econ2(o, c, g_totalN, g_danger, pref);
    g_prevBuilds = g_lastBuilds;
    std::string s = "r" + std::to_string(RND) + " $" + std::to_string(o.money) + " a" + std::to_string(o.age) +
        " p" + std::to_string(o.pop) + "/" + std::to_string(o.cap) + " up" + std::to_string(o.upgrade) + "/" + std::to_string(o.left) +
        " A" + std::to_string(g_armyN) + " m" + std::to_string(g_mode) + " f" + std::to_string(o.failed.size()) +
        " i" + std::to_string(o.income);
    if (RND <= 2) {
        s += " S";
        for (auto& st : o.sites) s += std::to_string(st.pos) + ",";
    }
    c.think(s);
}
