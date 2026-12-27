#include "arena_sdk.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <string>

using namespace arena;
using namespace std;

static const int NCELL = 2500;

static inline int hd(int a, int b) { return arena::distance(a, b); }
static inline int brad(int k) { return arena::radius(k); }

static bool g_init = false;
static int g_me = 0;
static int g_home = -1;
static int g_lastRound = -100;
static char g_tile[NCELL];
static bool g_pass[NCELL];
static bool g_land[NCELL];
static int g_nb[NCELL][6];
static int g_deg[NCELL];
static vector<int> g_pods;
static vector<int> g_landCells;

static bool g_blk[NCELL];
static int g_occTeam[NCELL];
static int g_occId[NCELL];

static int g_rally = -1;
static int g_targetTeam = -1;
static bool g_launched = false;
static int g_enemyBaseHp[8];
static int g_enemyBaseSeen[8];
static bool g_ffa = false;
static int g_startAge = 1;

static unordered_map<int, deque<int>> g_queues;
static unordered_map<int, int> g_role; // 1 army, 2 garrison, 3 scout
static unordered_map<int, int> g_scoutSite;
static unordered_map<int, int> g_siteOrder;
static unordered_map<int, int> g_finalDest;

struct Field {
    int key;
    int16_t d[NCELL];
};

static Field g_fields[20];
static int g_nf = 0;
static int g_q[NCELL];

static inline bool freeCell(int p) {
    return p >= 0 && p < NCELL && g_pass[p] && !g_blk[p];
}

static Field* findField(int key) {
    for (int i = 0; i < g_nf; i++) if (g_fields[i].key == key) return &g_fields[i];
    return nullptr;
}

static Field* allocField(int key) {
    if (g_nf >= 20) return nullptr;
    Field* f = &g_fields[g_nf++];
    f->key = key;
    for (int i = 0; i < NCELL; i++) f->d[i] = -1;
    return f;
}

static Field* finishField(Field* f, const vector<int>& srcs) {
    if (!f) return nullptr;
    int head = 0, tail = 0;
    for (int s : srcs) {
        if (s >= 0 && s < NCELL && freeCell(s) && f->d[s] < 0) {
            f->d[s] = 0;
            g_q[tail++] = s;
        }
    }
    if (tail == 0) {
        for (int s : srcs) {
            if (s < 0 || s >= NCELL) continue;
            for (int k = 0; k < g_deg[s]; k++) {
                int n = g_nb[s][k];
                if (freeCell(n) && f->d[n] < 0) { f->d[n] = 0; g_q[tail++] = n; }
            }
            if (tail > 0) break;
        }
    }
    while (head < tail) {
        int p = g_q[head++];
        int nd = (int)f->d[p] + 1;
        for (int k = 0; k < g_deg[p]; k++) {
            int n = g_nb[p][k];
            if (freeCell(n) && f->d[n] < 0) {
                f->d[n] = (int16_t)nd;
                g_q[tail++] = n;
            }
        }
    }
    return f;
}

static Field* getFieldExact(int key, int goal) {
    Field* ex = findField(key);
    if (ex) return ex;
    Field* f = allocField(key);
    if (!f) return nullptr;
    vector<int> srcs;
    if (freeCell(goal)) srcs.push_back(goal);
    else if (goal >= 0 && goal < NCELL) {
        for (int k = 0; k < g_deg[goal]; k++) srcs.push_back(g_nb[goal][k]);
    }
    return finishField(f, srcs);
}

static Field* getFieldRegion2(int key, int c1, int c2 = -1, int rad = 2) {
    Field* ex = findField(key);
    if (ex) return ex;
    Field* f = allocField(key);
    if (!f) return nullptr;
    vector<int> srcs;
    for (int p = 0; p < NCELL; p++) {
        if (!freeCell(p)) continue;
        if (hd(p, c1) <= rad || (c2 >= 0 && hd(p, c2) <= rad)) srcs.push_back(p);
    }
    return finishField(f, srcs);
}

static void initState(const Obs& o) {
    g_init = true;
    g_me = o.me;
    g_home = o.bases[o.me];
    g_lastRound = o.round;
    g_rally = -1;
    g_targetTeam = -1;
    g_launched = false;
    g_startAge = o.age;
    g_nf = 0;
    g_queues.clear();
    g_role.clear();
    g_scoutSite.clear();
    g_siteOrder.clear();
    g_finalDest.clear();
    for (int i = 0; i < 8; i++) { g_enemyBaseHp[i] = -1; g_enemyBaseSeen[i] = -1000; }
    int aliveCnt = 0;
    for (int i = 0; i < (int)o.alive.size(); i++) if (o.alive[i]) aliveCnt++;
    g_ffa = aliveCnt > 2;
    g_pods.clear();
    g_landCells.clear();
    for (int p = 0; p < NCELL; p++) {
        char t = o.tiles[p];
        g_tile[p] = t;
        g_pass[p] = arena::walkableTerrain(t);
        g_land[p] = (t == '.' || t == '^');
        g_deg[p] = 0;
        for (int n : arena::neighbors(p)) {
            if (g_deg[p] < 6) g_nb[p][g_deg[p]++] = n;
        }
    }
    for (int p = 0; p < NCELL; p++) {
        if (g_land[p]) {
            g_landCells.push_back(p);
            bool pod = true;
            for (int k = 0; k < g_deg[p]; k++) {
                if (!g_land[g_nb[p][k]]) { pod = false; break; }
            }
            if (pod) g_pods.push_back(p);
        }
    }
    auto byHome = [&](int a, int b) {
        int da = hd(a, g_home), db = hd(b, g_home);
        if (da != db) return da < db;
        return a < b;
    };
    sort(g_pods.begin(), g_pods.end(), byHome);
    sort(g_landCells.begin(), g_landCells.end(), byHome);
    int best = -1, bsc = 100000000;
    int rmin = g_ffa ? 6 : 3, rmax = g_ffa ? 8 : 5;
    for (int p = 0; p < NCELL; p++) {
        if (!g_pass[p]) continue;
        int d = hd(p, g_home);
        if (d < rmin || d > rmax) continue;
        int de = 100000;
        for (int i = 0; i < (int)o.bases.size(); i++) {
            if (i == o.me || (i < (int)o.alive.size() && !o.alive[i])) continue;
            de = min(de, hd(p, o.bases[i]));
        }
        int sc = de * 8 - d - ((g_tile[p] == '~' || g_tile[p] == 'T') ? 6 : 0);
        if (sc < bsc) { bsc = sc; best = p; }
    }
    g_rally = (best >= 0 ? best : g_home);
}

static int baseMaxHp(int age) {
    return age <= 1 ? 1800 : (age == 2 ? 2400 : 3200);
}

static int unitMaxHp(int kind, int mask) {
    int h = arena::health[kind];
    return arena::veteranStat(kind, h, mask);
}

static int unitRange(int kind, int mask) {
    int r = arena::ranges[kind];
    if ((mask & (1 << Powder)) && (kind == Archer || kind == Rider || kind == Gunner)) r++;
    return r;
}

static int techChoice(const Obs& o, int colCount) {
    bool hasMining = (o.mask & (1 << Mining)) != 0;
    bool hasVet = (o.mask & (1 << Veterans)) != 0;
    bool hasPow = (o.mask & (1 << Powder)) != 0;
    if (!hasMining && o.round < 560 && colCount >= 5) return Mining;
    if (!hasVet) return Veterans;
    if (!hasPow) return Powder;
    if (!hasMining) return Mining;
    return -1;
}

static int techReservePrice(int mask) {
    int mx = 0;
    for (int t = Mining; t <= Powder; t++) {
        if (!(mask & (1 << t))) mx = max(mx, arena::tech_price(t));
    }
    return mx;
}

struct BuildPick {
    int pos = -1;
    int ore = -1;
};

static BuildPick findCollectorSite(const Obs& o) {
    BuildPick best;
    int bs = -100000000;
    for (const auto& m : o.ores) {
        if (m.left == 0 || m.owner >= 0) continue;
        for (int q : arena::neighbors(m.pos)) {
            if (!g_land[q]) continue;
            if (g_blk[q] || g_occTeam[q]) continue;
            if (!o.can_build(Collector, q, m.pos)) continue;
            int sc = -hd(q, g_home) * 4;
            if (o.tiles[m.pos] == '*') sc += 16;
            if (m.left > 0) sc += 4;
            if (m.left < 0) sc += 1;
            int de = 1000;
            for (int i = 0; i < (int)o.bases.size(); i++) {
                if (i == o.me || (i < (int)o.alive.size() && !o.alive[i])) continue;
                de = min(de, hd(q, o.bases[i]));
            }
            if (de <= 8) sc -= 18;
            if (sc > bs) { bs = sc; best.pos = q; best.ore = m.pos; }
        }
    }
    return best;
}

static inline bool podFreeFast(int p) {
    if (g_blk[p] || g_occTeam[p]) return false;
    for (int k = 0; k < g_deg[p]; k++) {
        int n = g_nb[p][k];
        if (g_blk[n] || g_occTeam[n]) return false;
    }
    return true;
}

static BuildPick findLargeSite(const Obs& o, int kind) {
    BuildPick res;
    for (int p : g_pods) {
        int dh = hd(p, g_home);
        if (dh > 13) break;
        if (!podFreeFast(p)) continue;
        if (o.can_build(kind, p)) { res.pos = p; return res; }
    }
    for (int p : g_pods) {
        if (!podFreeFast(p)) continue;
        if (o.can_build(kind, p)) { res.pos = p; return res; }
    }
    return res;
}

static BuildPick findWorkshopSite(const Obs& o) {
    BuildPick res;
    int best = -1000000000;
    for (int p : g_pods) {
        int dh = hd(p, g_home);
        if (dh > 14) break;
        int cover = 0, minGap = 99;
        for (const auto& b : o.buildings) {
            if (b.team != o.me || b.hp <= 0) continue;
            if (b.kind != Barracks && b.kind != Castle) continue;
            int gap = hd(p, b.pos) - 2;
            if (gap >= 0) minGap = min(minGap, gap);
            if (gap >= 2 && gap <= 3) cover++;
        }
        if (minGap > 5) continue;
        if (!podFreeFast(p)) continue;
        if (!o.can_build(Workshop, p)) continue;
        int sc = cover * 100 - minGap * 3 - dh * 2;
        if (sc > best) { best = sc; res.pos = p; }
    }
    if (res.pos < 0) return findLargeSite(o, Workshop);
    return res;
}

static BuildPick findDefenseSite(const Obs& o, int kind) {
    BuildPick res;
    int best = -1000000000;
    for (int p : g_landCells) {
        int dh = hd(p, g_home);
        if (dh > 8) break;
        if (dh < 3) continue;
        if (g_blk[p] || g_occTeam[p]) continue;
        if (!o.can_build(kind, p)) continue;
        int de = 1000;
        for (int i = 0; i < (int)o.bases.size(); i++) {
            if (i == o.me || (i < (int)o.alive.size() && !o.alive[i])) continue;
            de = min(de, hd(p, o.bases[i]));
        }
        int sep = 99;
        for (const auto& b : o.buildings) {
            if (b.team == o.me && b.hp > 0 && (b.kind == Tower || b.kind == Cannon)) {
                sep = min(sep, hd(p, b.pos));
            }
        }
        int sc = -abs(dh - 5) * 10 - de * 2 + min(sep, 6) * 9;
        if (g_tile[p] == '^') sc += 10;
        if (sc > best) { best = sc; res.pos = p; }
    }
    return res;
}

struct LosEnt { int key; bool val; };
static LosEnt g_los[128];
static int g_losN = 0;
static int g_losNext = 0;

static bool lineClearCompute(const Obs& o, int from, int to) {
    int n = hd(from, to);
    if (n <= 1) return true;
    double x0 = (double)(from % 50), y0 = (double)(from / 50);
    double x1 = (double)(to % 50), y1 = (double)(to / 50);
    double q0 = x0 - y0 * 0.5, r0 = y0;
    double q1 = x1 - y1 * 0.5, r1 = y1;
    bool lowBoth = (o.tiles[from] != '^' && o.tiles[to] != '^');
    for (int i = 1; i < n; i++) {
        double t = (double)i / (double)n;
        double q = q0 + (q1 - q0) * t;
        double r = r0 + (r1 - r0) * t;
        double s = -q - r;
        int rq = (int)std::llround(q);
        int rr = (int)std::llround(r);
        int rs = (int)std::llround(s);
        double dq = fabs((double)rq - q);
        double dr = fabs((double)rr - r);
        double ds = fabs((double)rs - s);
        if (dq > dr && dq > ds) rq = -rr - rs;
        else if (dr > ds) rr = -rq - rs;
        else rs = -rq - rr;
        int y = rr;
        int x = (int)std::llround((double)rq + (double)rr * 0.5);
        if (y < 0 || y >= 50 || x < 0 || x >= 50) continue;
        int p = y * 50 + x;
        if (p == from || p == to) continue;
        if (o.tiles[p] == '#') return false;
        if (lowBoth && o.tiles[p] == 'T') return false;
    }
    return true;
}

static bool lineClear(const Obs& o, int from, int to) {
    int a = min(from, to), b = max(from, to);
    int key = a * NCELL + b;
    for (int i = 0; i < g_losN; i++) if (g_los[i].key == key) return g_los[i].val;
    bool v = lineClearCompute(o, from, to);
    int idx;
    if (g_losN < 128) idx = g_losN++;
    else { idx = g_losNext; g_losNext = (g_losNext + 1) % 128; }
    g_los[idx].key = key;
    g_los[idx].val = v;
    return v;
}

struct AtkPick {
    int target = -1;
    bool isBuilding = false;
    int dist = 999;
};

static AtkPick chooseAttackAt(const Obs& o, const Unit& u, int pos, bool allowUnits, bool allowBuildings, bool preferBuilding) {
    AtkPick res;
    int r = unitRange(u.kind, o.mask);
    int minR = (u.kind == Trebuchet ? 4 : 0);

    auto tryUnits = [&]() -> AtkPick {
        AtkPick best;
        int bs = 1000000000;
        for (const auto& e : o.units) {
            if (e.team == o.me || e.hp <= 0) continue;
            int d = hd(pos, e.pos);
            if (d < minR || d > r) continue;
            if (d > 1 && !lineClear(o, pos, e.pos)) continue;
            int sc = e.hp * 10 + d * 3;
            if (sc < bs) { bs = sc; best.target = e.id; best.isBuilding = false; best.dist = d; }
        }
        return best;
    };
    auto tryBuildings = [&]() -> AtkPick {
        AtkPick best;
        int bs = 1000000000;
        for (const auto& b : o.buildings) {
            if (b.team == o.me || b.hp <= 0) continue;
            int dd = hd(pos, b.pos);
            int eff = dd - brad(b.kind);
            if (eff < 0) eff = 0;
            if (eff < minR || eff > r) continue;
            if (dd > 2 && !lineClear(o, pos, b.pos)) continue;
            int pri = 5;
            if (b.kind == Base) pri = 0;
            else if (b.kind == Castle) pri = 1;
            else if (b.kind == Tower || b.kind == Cannon) pri = 2;
            else if (b.kind == Barracks || b.kind == Workshop || b.kind == Academy) pri = 3;
            else pri = 4;
            int sc = pri * 1000000 + b.hp * 10 + eff;
            if (sc < bs) { bs = sc; best.target = b.id; best.isBuilding = true; best.dist = eff; }
        }
        return best;
    };

    if (preferBuilding) {
        if (allowBuildings) { AtkPick b = tryBuildings(); if (b.target >= 0) return b; }
        if (allowUnits) return tryUnits();
    } else {
        if (allowUnits) { AtkPick a = tryUnits(); if (a.target >= 0) return a; }
        if (allowBuildings) return tryBuildings();
    }
    return res;
}

static void reconcileQueues(const Obs& o) {
    unordered_set<int> live;
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.hp <= 0) continue;
        if (b.kind != Barracks && b.kind != Castle) continue;
        live.insert(b.id);
        auto& dq = g_queues[b.id];
        int qn = b.queue;
        if (qn < 0) qn = 0;
        if (qn > 5) qn = 5;
        while ((int)dq.size() > qn) dq.pop_front();
        while ((int)dq.size() < qn) dq.push_back(b.training >= 0 ? b.training : Spear);
    }
    for (auto it = g_queues.begin(); it != g_queues.end();) {
        if (!live.count(it->first)) it = g_queues.erase(it);
        else ++it;
    }
}

static int chooseNextKind(const Obs& o, const int* planned, int money, int room) {
    int target[21];
    for (int i = 0; i < 21; i++) target[i] = 0;
    int N = 0;
    for (int k = 0; k <= Trebuchet; k++) if (k != Scout) N += planned[k];
    if (N < 1) N = 1;
    if (o.age == 1) {
        target[Spear] = max(1, N * 28 / 100);
        target[Shield] = N * 9 / 100;
        target[Archer] = max(0, N - target[Spear] - target[Shield]);
    } else if (o.age == 2) {
        int med = (N >= 6) ? (g_ffa ? min(2, max(1, N / 14)) : min(3, max(1, N / 12))) : 0;
        int ball = (N >= 8) ? (g_ffa ? min(3, max(1, N / 10)) : min(5, max(1, N / 7))) : 0;
        int sap = (N >= 10) ? 1 : 0;
        int rider = N * 12 / 100;
        int archer = N * 20 / 100;
        target[Medic] = med;
        target[Ballista] = ball;
        target[Sapper] = sap;
        target[Rider] = rider;
        target[Archer] = archer;
        int used = med + ball + sap + rider + archer;
        target[Knight] = max(0, N - used);
    } else {
        bool pow = (o.mask & (1 << Powder)) != 0;
        int med = (N >= 6) ? (g_ffa ? min(3, max(1, N / 15)) : min(4, max(1, N / 10))) : 0;
        int treb = (N >= 14) ? min(2, max(1, N / 20)) : 0;
        int sap = (N >= 8) ? min(3, 1 + N / 22) : 0;
        int ball = (N >= 8) ? (g_ffa ? min(4, max(1, N / 10)) : min(6, max(1, N / 6))) : 0;
        int rider = N * 10 / 100;
        int archer = pow ? (N * 8 / 100) : (N * 18 / 100);
        int gunner = pow ? (N * (g_ffa ? 22 : 20) / 100) : 0;
        target[Medic] = med;
        target[Trebuchet] = treb;
        target[Sapper] = sap;
        target[Ballista] = ball;
        target[Rider] = rider;
        target[Archer] = archer;
        target[Gunner] = gunner;
        int used = med + treb + sap + ball + rider + archer + gunner;
        target[Knight] = max(0, N - used);
    }

    int best = -1, bestScore = -1000000000;
    for (int k = 0; k <= Trebuchet; k++) {
        if (k == Scout) continue;
        if (!o.unlocked(k)) continue;
        if (arena::weight(k) > room) continue;
        int def = target[k] - planned[k];
        if (def <= 0) continue;
        int score = def * 1000;
        if (k == Knight) score += 30;
        else if (k == Medic) score += 20;
        else if (k == Trebuchet || k == Ballista) score += 15;
        else if (k == Gunner) score += 10;
        if (score > bestScore) { bestScore = score; best = k; }
    }
    if (best >= 0) {
        if (arena::prices[best] <= money) return best;
        int best2 = -1, bs2 = -1000000000;
        for (int k = 0; k <= Trebuchet; k++) {
            if (k == Scout) continue;
            if (!o.unlocked(k)) continue;
            if (arena::weight(k) > room) continue;
            if (arena::prices[k] > money) continue;
            int def = target[k] - planned[k];
            if (def <= 0) continue;
            int score = def * 1000;
            if (k == Knight) score += 30;
            else if (k == Medic) score += 20;
            else if (k == Trebuchet || k == Ballista) score += 15;
            else if (k == Gunner) score += 10;
            if (score > bs2) { bs2 = score; best2 = k; }
        }
        if (best2 >= 0) return best2;
        return -1;
    }
    int fallbackOrder[6] = {Knight, Gunner, Rider, Archer, Spear, Shield};
    for (int k : fallbackOrder) {
        if (!o.unlocked(k)) continue;
        if (arena::weight(k) > room) continue;
        if (arena::prices[k] > money) continue;
        return k;
    }
    return -1;
}

static bool anyBuildingInRange(const Obs& o, const Unit& u, int pos) {
    int r = unitRange(u.kind, o.mask);
    int minR = (u.kind == Trebuchet ? 4 : 0);
    for (const auto& b : o.buildings) {
        if (b.team == o.me || b.hp <= 0) continue;
        int eff = hd(pos, b.pos) - brad(b.kind);
        if (eff < 0) eff = 0;
        if (eff >= minR && eff <= r) return true;
    }
    return false;
}

static bool anyTargetInRange(const Obs& o, const Unit& u, int pos) {
    int r = unitRange(u.kind, o.mask);
    int minR = (u.kind == Trebuchet ? 4 : 0);
    for (const auto& e : o.units) {
        if (e.team == o.me || e.hp <= 0) continue;
        int d = hd(pos, e.pos);
        if (d >= minR && d <= r) return true;
    }
    for (const auto& b : o.buildings) {
        if (b.team == o.me || b.hp <= 0) continue;
        int eff = hd(pos, b.pos) - brad(b.kind);
        if (eff < 0) eff = 0;
        if (eff >= minR && eff <= r) return true;
    }
    return false;
}

static int chooseTargetTeamNow(const Obs& o) {
    int aliveCnt = 0;
    for (int i = 0; i < (int)o.alive.size(); i++) if (o.alive[i]) aliveCnt++;
    if (aliveCnt <= 2) {
        for (int i = 0; i < (int)o.alive.size(); i++) {
            if (i != o.me && o.alive[i]) return i;
        }
        return -1;
    }
    if (g_targetTeam >= 0 && g_targetTeam < (int)o.alive.size() && g_targetTeam != o.me && o.alive[g_targetTeam]) {
        int curHp = g_enemyBaseHp[g_targetTeam] > 0 ? g_enemyBaseHp[g_targetTeam] : 2400;
        if (curHp > 900) {
            for (int i = 0; i < (int)o.alive.size(); i++) {
                if (i == o.me || i == g_targetTeam || !o.alive[i]) continue;
                if (g_enemyBaseHp[i] > 0 && g_enemyBaseHp[i] * 100 < curHp * 45) return i;
            }
        }
        return g_targetTeam;
    }
    int best = -1, bsc = 1000000000;
    for (int i = 0; i < (int)o.alive.size(); i++) {
        if (i == o.me || !o.alive[i]) continue;
        int sc = hd(g_home, o.bases[i]) * 10;
        if (g_enemyBaseHp[i] > 0) sc += g_enemyBaseHp[i] / 10;
        else sc += 260;
        if (sc < bsc) { bsc = sc; best = i; }
    }
    return best;
}

static bool g_resv[NCELL];

static inline int fdAt(Field* f, int p) {
    if (!f) return -1;
    return (int)f->d[p];
}

static bool cellUsableForMove(int c, int selfId) {
    if (!freeCell(c)) return false;
    if (g_occTeam[c] & 2) return false;
    if (g_resv[c]) return false;
    if (g_occTeam[c] & 1) {
        int oid = g_occId[c];
        if (oid == selfId) return false;
        auto it = g_finalDest.find(oid);
        if (it == g_finalDest.end() || it->second == c) return false;
    }
    return true;
}

struct MovePlan {
    int p1 = -1;
    int p2 = -1;
    int attack = -1;
};

static MovePlan planUnitMove(const Obs& o, const Unit& u, Field* f, int targetPos, int maxSteps,
                             bool allowPost, bool allowU, bool allowB, bool preferB) {
    MovePlan plan;
    int cur = u.pos;
    int fdCur = fdAt(f, cur);
    if (f && fdCur == 0) return plan;
    vector<int> n1s;
    for (int k = 0; k < g_deg[cur]; k++) {
        int n = g_nb[cur][k];
        if (cellUsableForMove(n, u.id)) n1s.push_back(n);
    }
    if (n1s.empty()) return plan;
    auto val = [&](int n) -> int {
        int fd = fdAt(f, n);
        if (fd >= 0) return fd * 16 + min(15, hd(n, targetPos));
        return 100000 + hd(n, targetPos) * 16;
    };
    sort(n1s.begin(), n1s.end(), [&](int a, int b) { return val(a) < val(b); });

    if (allowPost && u.kind == Rider && u.ready == 0) {
        for (int n1 : n1s) {
            int fd1 = fdAt(f, n1);
            if (fdCur >= 0 && fd1 >= 0 && fd1 > fdCur + 1) continue;
            AtkPick ap = chooseAttackAt(o, u, n1, allowU, allowB, preferB);
            if (ap.target >= 0) {
                plan.p1 = n1;
                plan.attack = ap.target;
                return plan;
            }
        }
    }

    int best1 = -1, bv1 = 1000000000, bfd1 = 1000000000;
    for (int n : n1s) {
        int fd = fdAt(f, n);
        int v = val(n);
        if (v < bv1) { bv1 = v; best1 = n; bfd1 = fd; }
    }
    if (best1 >= 0 && f && fdCur >= 0 && bfd1 >= 0 && bfd1 > fdCur + 1) {
        best1 = -1;
        bfd1 = 1000000000;
    }
    int bestP1 = -1, bestP2 = -1, bestFinalFd = 1000000000, bestTie = 1000000000;
    if (best1 >= 0) {
        bestP1 = best1;
        bestFinalFd = (bfd1 >= 0 ? bfd1 : 99999);
        bestTie = val(best1);
    }
    if (maxSteps >= 2) {
        for (int n1 : n1s) {
            int fd1 = fdAt(f, n1);
            if (f && fd1 < 0) continue;
            if (best1 >= 0 && f && bfd1 >= 0 && fd1 >= 0 && fd1 > bfd1 + 3) continue;
            if (f && fd1 == 0) continue;
            for (int k = 0; k < g_deg[n1]; k++) {
                int n2 = g_nb[n1][k];
                if (n2 == cur || n2 == n1) continue;
                if (!cellUsableForMove(n2, u.id)) continue;
                int fd2 = fdAt(f, n2);
                if (f && (fd2 < 0 || fd2 >= fd1)) continue;
                int finalFd = (fd2 >= 0 ? fd2 : 99999);
                int tie = fd1 * 32 + hd(n2, targetPos);
                if (finalFd < bestFinalFd || (finalFd == bestFinalFd && tie < bestTie)) {
                    bestFinalFd = finalFd;
                    bestTie = tie;
                    bestP1 = n1;
                    bestP2 = n2;
                }
            }
        }
    }
    if (bestP1 < 0) return plan;
    plan.p1 = bestP1;
    plan.p2 = bestP2;

    if (allowPost && u.kind == Knight && u.ready == 0) {
        int dest = (plan.p2 >= 0 ? plan.p2 : plan.p1);
        AtkPick ap = chooseAttackAt(o, u, dest, allowU, allowB, preferB);
        if (ap.target < 0 && plan.p2 >= 0) {
            AtkPick a1 = chooseAttackAt(o, u, plan.p1, allowU, allowB, preferB);
            if (a1.target >= 0) {
                plan.p2 = -1;
                ap = a1;
            }
        }
        if (ap.target >= 0) plan.attack = ap.target;
    }
    return plan;
}

void act(const Obs& o, Commands& c) {
    if (!g_init || o.me != g_me || o.round <= 1 || o.round < g_lastRound) initState(o);
    g_lastRound = o.round;
    g_me = o.me;
    g_home = o.bases[o.me];
    int aliveCnt = 0;
    for (int i = 0; i < (int)o.alive.size(); i++) if (o.alive[i]) aliveCnt++;
    g_ffa = aliveCnt > 2;

    for (int p = 0; p < NCELL; p++) {
        g_blk[p] = false;
        g_occTeam[p] = 0;
        g_occId[p] = -1;
    }
    for (int i = 0; i < (int)o.bases.size(); i++) {
        if (i >= (int)o.alive.size() || !o.alive[i]) continue;
        int p = o.bases[i];
        g_blk[p] = true;
        for (int k = 0; k < g_deg[p]; k++) g_blk[g_nb[p][k]] = true;
    }
    for (const auto& b : o.buildings) {
        if (b.hp <= 0) continue;
        g_blk[b.pos] = true;
        if (brad(b.kind) == 1) {
            for (int k = 0; k < g_deg[b.pos]; k++) g_blk[g_nb[b.pos][k]] = true;
        }
    }
    for (const auto& u : o.units) {
        if (u.hp <= 0) continue;
        int t = (u.team == o.me ? 1 : 2);
        g_occTeam[u.pos] |= t;
        if (t == 1) g_occId[u.pos] = u.id;
    }
    g_nf = 0;
    g_losN = 0;
    g_losNext = 0;
    reconcileQueues(o);

    vector<const Unit*> own, enemies, combat, scouts, medics;
    int liveCount[21];
    for (int i = 0; i < 21; i++) liveCount[i] = 0;
    for (const auto& u : o.units) {
        if (u.hp <= 0) continue;
        if (u.team == o.me) {
            own.push_back(&u);
            if (u.kind >= 0 && u.kind < 21) liveCount[u.kind]++;
            if (u.kind == Scout) scouts.push_back(&u);
            else if (u.kind == Medic) medics.push_back(&u);
            else if (u.kind >= Spear && u.kind <= Trebuchet) combat.push_back(&u);
        } else {
            enemies.push_back(&u);
        }
    }

    for (const auto& b : o.buildings) {
        if (b.team == o.me || b.hp <= 0 || b.kind != Base) continue;
        for (int t = 0; t < (int)o.bases.size() && t < 8; t++) {
            if (t == o.me) continue;
            if (hd(b.pos, o.bases[t]) <= 1) {
                g_enemyBaseHp[t] = b.hp;
                g_enemyBaseSeen[t] = o.round;
            }
        }
    }
    int ownBaseHp = baseMaxHp(o.age);
    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.hp > 0 && b.kind == Base && hd(b.pos, g_home) <= 1) {
            ownBaseHp = b.hp;
            break;
        }
    }
    double baseHpFrac = (double)ownBaseHp / (double)baseMaxHp(o.age);

    int threatPos = -1, nearestThreatD = 999, threatCount = 0;
    for (const Unit* e : enemies) {
        int d = hd(e->pos, g_home);
        if (d <= 14) {
            threatCount++;
            if (d < nearestThreatD) { nearestThreatD = d; threatPos = e->pos; }
        }
    }
    bool homeThreat = (threatCount > 0);

    g_targetTeam = chooseTargetTeamNow(o);
    int targetTeam = g_targetTeam;
    int enemyBasePos = (targetTeam >= 0 ? o.bases[targetTeam] : -1);
    int enemyBaseHpKnown = (targetTeam >= 0 ? g_enemyBaseHp[targetTeam] : -1);
    bool enemyWeak = (targetTeam >= 0 && enemyBaseHpKnown > 0 && enemyBaseHpKnown < 1400);

    int garGoal = g_ffa ? (o.age >= 3 ? 6 : 2) : (o.age >= 3 ? 2 : (o.age == 2 ? 1 : 0));
    int garCnt = 0, armyCnt = 0;
    for (const Unit* u : combat) {
        auto it = g_role.find(u->id);
        if (it == g_role.end()) continue;
        if (it->second == 2) garCnt++;
        else if (it->second == 1) armyCnt++;
    }
    for (const Unit* u : combat) {
        if (g_role.find(u->id) != g_role.end()) continue;
        if (garCnt < garGoal) { g_role[u->id] = 2; garCnt++; }
        else { g_role[u->id] = 1; armyCnt++; }
    }

    Field* homeField = getFieldRegion2(20000 + g_home, g_rally, -1, 2);
    Field* enemyField = nullptr;
    if (enemyBasePos >= 0) enemyField = getFieldRegion2(30000 + enemyBasePos, enemyBasePos, -1, 2);
    Field* threatField = nullptr;
    if (threatPos >= 0) threatField = getFieldExact(40000 + threatPos, threatPos);

    int ns = (int)o.sites.size();
    vector<int> guardCnt(ns, 0);
    for (const Unit* u : scouts) {
        auto it = g_scoutSite.find(u->id);
        if (it == g_scoutSite.end() || it->second < 0 || it->second >= ns) g_scoutSite[u->id] = -1;
        else guardCnt[it->second]++;
    }
    for (const Unit* u : scouts) {
        if (g_scoutSite[u->id] >= 0) continue;
        int bestS = -1, bestSc = -1000000000;
        for (int i = 0; i < ns; i++) {
            if (guardCnt[i] > 0) continue;
            const Site& s = o.sites[i];
            int sc = 0;
            if (s.owner != o.me) sc += 100;
            if (s.owner == -1) sc += 15;
            bool enHere = false;
            for (const Unit* e : enemies) {
                if (hd(e->pos, s.pos) <= 2 || (s.second >= 0 && hd(e->pos, s.second) <= 2)) { enHere = true; break; }
            }
            if (enHere) sc += (s.owner == o.me ? 80 : 40);
            sc -= hd(u->pos, s.pos) / 6;
            if (sc > bestSc) { bestSc = sc; bestS = i; }
        }
        if (bestS >= 0) { g_scoutSite[u->id] = bestS; guardCnt[bestS]++; }
    }

    unordered_map<int, const Unit*> combatMap;
    for (const Unit* u : combat) combatMap[u->id] = u;
    vector<int> enemyNearSite(ns, 0);
    for (int i = 0; i < ns; i++) {
        const Site& s = o.sites[i];
        for (const Unit* e : enemies) {
            if (hd(e->pos, s.pos) <= 2 || (s.second >= 0 && hd(e->pos, s.second) <= 2)) enemyNearSite[i]++;
        }
    }
    for (auto it = g_siteOrder.begin(); it != g_siteOrder.end();) {
        int uid = it->first, si = it->second;
        if (!combatMap.count(uid) || si < 0 || si >= ns) { it = g_siteOrder.erase(it); continue; }
        const Site& s = o.sites[si];
        if (s.owner == o.me && enemyNearSite[si] == 0) { it = g_siteOrder.erase(it); continue; }
        if (s.owner >= 0 && s.owner != o.me) {
            int en = enemyNearSite[si];
            int need = 24 + en * 3;
            if (en > 0 && armyCnt < need) { it = g_siteOrder.erase(it); continue; }
        }
        ++it;
    }
    vector<int> siteAssignedCnt(ns, 0);
    int siteAssignedTotal = 0;
    for (const auto& kv : g_siteOrder) {
        if (kv.second >= 0 && kv.second < ns) { siteAssignedCnt[kv.second]++; siteAssignedTotal++; }
    }
    int defendKeep = g_ffa ? garGoal + 1 : 5;
    auto assignToSite = [&](int si, int targetSize, int keep) {
        const Site& s = o.sites[si];
        while (siteAssignedCnt[si] < targetSize && (armyCnt - siteAssignedTotal) > keep) {
            int bestId = -1, bs = 1000000000;
            for (const Unit* u : combat) {
                auto rit = g_role.find(u->id);
                if (rit == g_role.end() || rit->second != 1) continue;
                if (g_siteOrder.count(u->id)) continue;
                if (u->kind == Ballista || u->kind == Trebuchet || u->kind == Sapper) continue;
                int sc = hd(u->pos, s.pos) * 3;
                if (arena::fast(u->kind)) sc -= 10;
                if (u->kind == Knight) sc -= 4;
                else if (u->kind == Rider) sc -= 3;
                else if (u->kind == Archer || u->kind == Gunner) sc += 2;
                else sc += 3;
                if (u->hp * 2 < unitMaxHp(u->kind, o.mask)) sc += 10;
                if (sc < bs) { bs = sc; bestId = u->id; }
            }
            if (bestId < 0) break;
            g_siteOrder[bestId] = si;
            siteAssignedCnt[si]++;
            siteAssignedTotal++;
        }
    };
    int ownDefBudget = g_ffa ? 3 : 4;
    int ownDefUsed = 0;
    for (int i = 0; i < ns; i++) {
        if (o.sites[i].owner != o.me || enemyNearSite[i] <= 0) continue;
        int en = enemyNearSite[i];
        int tsz = 0;
        if (en <= 2) tsz = min(3, en + 1);
        else if (armyCnt >= 8 + en * 2) tsz = min(5, en + 1);
        if (tsz <= 0 || ownDefUsed >= ownDefBudget) continue;
        int allow = min(tsz, ownDefBudget - ownDefUsed);
        int before = siteAssignedTotal;
        assignToSite(i, siteAssignedCnt[i] + allow, max(1, defendKeep - 2));
        ownDefUsed += siteAssignedTotal - before;
    }
    for (int i = 0; i < ns; i++) {
        if (o.sites[i].owner == -1 && guardCnt[i] > 0 && siteAssignedCnt[i] == 0) {
            assignToSite(i, 1, defendKeep);
        }
    }
    int activeSite = -1;
    for (int i = 0; i < ns; i++) {
        if (o.sites[i].owner != o.me && siteAssignedCnt[i] > 0) { activeSite = i; break; }
    }
    if (activeSite < 0) {
        int best = -1, bd = 1000000000;
        for (int i = 0; i < ns; i++) {
            const Site& s = o.sites[i];
            bool cand = ((s.owner >= 0 && s.owner != o.me) ||
                         (s.owner == -1 && guardCnt[i] == 0));
            if (!cand) continue;
            int d = hd(g_home, s.pos);
            if (d < bd) { bd = d; best = i; }
        }
        activeSite = best;
    }
    if (activeSite >= 0) {
        bool enemyOwned = (o.sites[activeSite].owner >= 0 && o.sites[activeSite].owner != o.me);
        bool unowned = (o.sites[activeSite].owner == -1);
        int en = enemyNearSite[activeSite];
        int tsz = 0;
        if (enemyOwned) {
            if (en == 0) {
                if (armyCnt >= 24) tsz = 4;
            } else {
                if (armyCnt >= 24 + en * 3) tsz = min(6, 4 + en);
            }
        } else if (unowned) {
            if (en == 0) {
                if (armyCnt >= 20) tsz = 3;
                else if (armyCnt >= 8) tsz = 2;
            } else {
                tsz = 2 + (en >= 2 ? 1 : 0);
            }
        } else {
            tsz = 2 + (en >= 2 ? 1 : 0);
        }
        if (tsz > 0) assignToSite(activeSite, tsz, max(3, defendKeep - 3));
    }

    int launchNeed = g_ffa ? (o.age >= 3 ? 30 : 28) : (o.age == 1 ? 16 : 30);
    if (enemyWeak) launchNeed = max(8, launchNeed - 8);
    int armyAvail = max(0, armyCnt - siteAssignedTotal);
    bool defenseNeeded = homeThreat && (baseHpFrac < 0.95 || nearestThreatD <= 8 || threatCount >= 3);
    bool activeDefense = homeThreat && (baseHpFrac < 0.95 || nearestThreatD <= 9 || threatCount >= 5);
    if (targetTeam < 0) g_launched = false;
    else {
        if (!g_launched && !defenseNeeded && armyAvail >= launchNeed) g_launched = true;
        if (g_launched && armyCnt == 0) g_launched = false;
        int regroupAt = max(4, launchNeed / 2);
        if (g_launched && armyCnt < regroupAt && !enemyWeak) g_launched = false;
    }
    bool recall = false;
    if (g_launched && defenseNeeded && targetTeam >= 0) {
        if (baseHpFrac < 0.92 || threatCount >= 3) recall = true;
        if (nearestThreatD <= 7) recall = true;
    }
    bool attackCtxGlobal = (targetTeam >= 0 && g_launched && !recall);

    bool built = false;
    int money = o.money;
    auto tryBuild = [&](int kind, BuildPick bp, int cost) -> bool {
        if (built || bp.pos < 0 || money < cost) return false;
        c.build(kind, bp.pos, bp.ore);
        money -= cost;
        built = true;
        return true;
    };

    int barTotal = 0, colTotal = 0, castleTotal = 0, workTotal = 0, acadTotal = 0, towerTotal = 0, cannonTotal = 0;
    bool barDone = false, barPending = false, castleDone = false, acadDone = false;
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.hp <= 0) continue;
        if (b.kind == Barracks) { barTotal++; if (b.left == 0) barDone = true; else barPending = true; }
        else if (b.kind == Collector) colTotal++;
        else if (b.kind == Castle) { castleTotal++; if (b.left == 0) castleDone = true; }
        else if (b.kind == Workshop) workTotal++;
        else if (b.kind == Academy) { acadTotal++; if (b.left == 0) acadDone = true; }
        else if (b.kind == Tower) towerTotal++;
        else if (b.kind == Cannon) cannonTotal++;
    }

    if (barTotal == 0 && money >= 65) {
        BuildPick bp = findLargeSite(o, Barracks);
        if (tryBuild(Barracks, bp, 65)) { barTotal++; barPending = true; }
    }
    if (o.age == 1 && colTotal < 3 && money >= 70 && !built) {
        BuildPick bp = findCollectorSite(o);
        if (tryBuild(Collector, bp, 70)) colTotal++;
    }

    bool issuedUpg12 = false;
    if (o.age == 1 && o.upgrade == 0 && barTotal >= 1 && (colTotal >= 3 || o.round >= 40) && money >= 280) {
        c.upgrade();
        money -= 280;
        issuedUpg12 = true;
    }
    if (o.age == 2 && castleTotal == 0 && money >= 260 && !built) {
        BuildPick bp = findLargeSite(o, Castle);
        if (tryBuild(Castle, bp, 260)) castleTotal++;
    }
    bool issuedUpg23 = false;
    if (o.age == 2 && o.upgrade == 0 && castleDone && money >= 520) {
        c.upgrade();
        money -= 520;
        issuedUpg23 = true;
    }
    if (o.age == 3 && acadTotal == 0 && money >= 180 && !built) {
        BuildPick bp = findLargeSite(o, Academy);
        if (tryBuild(Academy, bp, 180)) acadTotal++;
    }
    bool issuedRes = false;
    int nextTech = techChoice(o, colTotal);
    if (o.research < 0 && nextTech >= 0 && o.can_research(nextTech)) {
        int price = arena::tech_price(nextTech);
        if (price > 0 && money >= price) {
            c.research(nextTech);
            money -= price;
            issuedRes = true;
        }
    }

    bool allTech = (o.mask & ((1 << Mining) | (1 << Veterans) | (1 << Powder))) == ((1 << Mining) | (1 << Veterans) | (1 << Powder));
    int curPlannedArmy = 0;
    for (int k = 0; k <= Trebuchet; k++) if (k != Scout) curPlannedArmy += liveCount[k];
    for (const auto& kv : g_queues) {
        for (int k : kv.second) if (k != Scout && k >= 0 && k <= Trebuchet) curPlannedArmy++;
    }
    int reserve = 0;
    bool coreReady = true;
    bool age2SaveMode = false;
    if (o.age == 1) {
        if (o.upgrade > 0 || issuedUpg12) reserve = 110;
        else if (barTotal >= 1 && (colTotal >= 3 || o.round >= 40)) reserve = 230;
        else reserve = 0;
    } else if (o.age == 2) {
        if (castleTotal == 0) {
            if (barTotal < 2 || curPlannedArmy < (g_ffa ? 16 : 12)) reserve = 60;
            else reserve = 260;
        } else if (o.upgrade > 0 || issuedUpg23) reserve = 180;
        else {
            coreReady = (barTotal >= 2) || o.round >= 110;
            int saveWhen = (g_startAge >= 2 ? 12 : (g_ffa ? 34 : 14));
            int timeTrigger = (g_startAge >= 2 ? 60 : (g_ffa ? 220 : 190));
            bool enoughArmy = curPlannedArmy >= saveWhen;
            int minLate = (g_startAge >= 2 ? 14 : (g_ffa ? 20 : 12));
            bool lateSave = (o.round >= timeTrigger && curPlannedArmy >= minLate) || o.round >= timeTrigger + 70;
            if (!coreReady) reserve = 60;
            else if (enoughArmy || lateSave) {
                reserve = 520;
                age2SaveMode = true;
            } else reserve = 60;
        }
    } else {
        if (acadTotal == 0) reserve = 180;
        else if (allTech) reserve = 0;
        else if (o.research < 0 && nextTech >= 0) reserve = arena::tech_price(nextTech);
        else reserve = 140;
    }
    bool techSaving = (o.age == 3 && acadTotal > 0 && !allTech);
    bool criticalThreat = homeThreat && (baseHpFrac < 0.55);
    bool seriousThreat = homeThreat && (baseHpFrac < 0.78);
    if (criticalThreat) reserve = min(reserve, 50);
    else if (seriousThreat && !techSaving) reserve = min(reserve, 150);
    if (o.age >= 3 && curPlannedArmy < 4) reserve = min(reserve, 50);
    else if (o.age >= 3 && curPlannedArmy < 9) reserve = min(reserve, 80);

    int spend = max(0, money - reserve);
    int prodTotal = barTotal + castleTotal;
    int wantBars = (o.age == 1 ? 1 : (o.age == 2 ? 2 : 3));
    if (o.pop >= o.cap - 1 && !barPending && barTotal < 8) wantBars = max(wantBars, barTotal + 1);
    int wantW = (prodTotal >= 5 ? 2 : (prodTotal >= 2 ? 1 : 0));
    int wantCol = (o.age == 1 ? 3 : (o.age == 2 ? (g_ffa ? 5 : 4) : 8));
    int wantT = (g_ffa ? (o.age >= 3 ? 4 : (o.age == 2 ? 2 : 0)) : (o.age >= 3 ? 4 : (o.age == 2 ? 1 : 0)));
    int wantC = ((o.mask & (1 << Powder)) ? 2 : 0);
    bool preemptBuild = false;
    if (!built && spend > 0 && !age2SaveMode) {
        bool done = false;
        if (!done && barTotal < wantBars && spend >= 65) {
            BuildPick bp = findLargeSite(o, Barracks);
            if (bp.pos >= 0 && tryBuild(Barracks, bp, 65)) { barTotal++; barPending = true; spend -= 65; done = true; }
        }
        if (!done && workTotal < wantW && spend >= 120) {
            BuildPick bp = findWorkshopSite(o);
            if (bp.pos >= 0 && tryBuild(Workshop, bp, 120)) { workTotal++; spend -= 120; done = true; }
        }
        if (!done && o.round < 650 && colTotal < wantCol && spend >= 70) {
            BuildPick bp = findCollectorSite(o);
            if (bp.pos >= 0 && tryBuild(Collector, bp, 70)) { colTotal++; spend -= 70; done = true; }
        }
        if (!done && towerTotal < wantT && spend >= 110) {
            BuildPick bp = findDefenseSite(o, Tower);
            if (bp.pos >= 0 && tryBuild(Tower, bp, 110)) { towerTotal++; spend -= 110; done = true; }
        }
        if (!done && cannonTotal < wantC && spend >= 220) {
            BuildPick bp = findDefenseSite(o, Cannon);
            if (bp.pos >= 0 && tryBuild(Cannon, bp, 220)) { cannonTotal++; spend -= 220; done = true; }
        }
        if (!done && o.pop >= o.cap && !barPending && barTotal < 8 && spend >= 65) {
            BuildPick bp = findLargeSite(o, Barracks);
            if (bp.pos >= 0 && tryBuild(Barracks, bp, 65)) { barTotal++; barPending = true; spend -= 65; done = true; }
        }
    }
    if (!built && !age2SaveMode) {
        if (barTotal < wantBars && spend < 65) {
            BuildPick bp = findLargeSite(o, Barracks);
            if (bp.pos >= 0) preemptBuild = true;
        } else if (o.age <= 2 && workTotal < wantW && prodTotal >= 2 && spend < 120 && curPlannedArmy >= (g_startAge >= 2 ? 18 : 10)) {
            BuildPick bp = findWorkshopSite(o);
            if (bp.pos >= 0) preemptBuild = true;
        } else if (towerTotal < wantT && spend < 110 && curPlannedArmy >= (g_ffa ? 10 : (g_startAge >= 2 ? (towerTotal == 0 ? 4 : 18) : (towerTotal == 0 ? 4 : 10)))) {
            BuildPick bp = findDefenseSite(o, Tower);
            if (bp.pos >= 0) preemptBuild = true;
        } else if ((o.mask & (1 << Powder)) && cannonTotal < wantC && spend < 220 && curPlannedArmy >= (g_ffa ? 14 : 18)) {
            BuildPick bp = findDefenseSite(o, Cannon);
            if (bp.pos >= 0) preemptBuild = true;
        }
    }
    spend = max(0, money - reserve);
    if (preemptBuild) spend = 0;

    vector<const Building*> prod;
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.hp <= 0 || b.left != 0) continue;
        if (b.kind == Barracks || b.kind == Castle) prod.push_back(&b);
    }
    int queued[21], planned[21];
    for (int i = 0; i < 21; i++) { queued[i] = 0; planned[i] = 0; }
    int totalQueued = 0;
    for (const auto& p : prod) {
        auto it = g_queues.find(p->id);
        if (it == g_queues.end()) continue;
        for (int k : it->second) {
            if (k >= 0 && k < 21) { queued[k]++; totalQueued++; }
        }
    }
    for (int k = 0; k < 21; k++) planned[k] = liveCount[k] + queued[k];
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.hp <= 0) continue;
        auto it = g_queues.find(b.id);
        if (it == g_queues.end()) continue;
        for (int k : it->second) {
            if (k >= 0 && k < 21) {
                if (b.left == 0 && (b.kind == Barracks || b.kind == Castle)) {
                } else {
                    planned[k]++;
                }
            }
        }
    }
    (void)totalQueued;
    int room = o.cap - o.pop;
    if (room < 0) room = 0;
    int targetScouts = ns;

    auto pickBuilding = [&](int kind) -> int {
        int bestId = -1, bs = 1000000000;
        for (const Building* b : prod) {
            auto it = g_queues.find(b->id);
            int qn = (it == g_queues.end() ? 0 : (int)it->second.size());
            if (qn >= 5) continue;
            int sc = qn * 10;
            if (b->kind == Castle) sc -= 2;
            if ((kind == Trebuchet || kind == Ballista || kind == Gunner) && b->kind == Castle) sc -= 5;
            if (sc < bs) { bs = sc; bestId = b->id; }
        }
        return bestId;
    };
    auto issueTrain = [&](int bid, int kind) -> bool {
        int price = arena::prices[kind];
        int wt = arena::weight(kind);
        if (bid < 0 || spend < price || room < wt) return false;
        c.train(bid, kind);
        g_queues[bid].push_back(kind);
        planned[kind]++;
        room -= wt;
        spend -= price;
        money -= price;
        return true;
    };

    int scoutGoal = targetScouts;
    if (o.age == 1 && o.upgrade == 0 && !issuedUpg12) scoutGoal = targetScouts;
    while (planned[Scout] < scoutGoal && spend >= arena::prices[Scout] && room >= 1) {
        int bid = pickBuilding(Scout);
        if (bid < 0) break;
        if (!issueTrain(bid, Scout)) break;
    }
    bool allowArmy = !(o.age == 1 && o.upgrade == 0 && !issuedUpg12);
    int armyPlanned = 0;
    for (int k = 0; k <= Trebuchet; k++) if (k != Scout) armyPlanned += planned[k];
    for (int guard = 0; allowArmy && guard < 80 && spend > 0 && room > 0; guard++) {
        int kind = chooseNextKind(o, planned, spend, room);
        bool canFill = allowArmy && !age2SaveMode && !preemptBuild;
        bool needBodies = canFill || (homeThreat && (baseHpFrac < 0.85 || threatCount >= 4));
        if (kind < 0 && needBodies) {
            int cheap[6] = {Knight, Gunner, Rider, Archer, Shield, Spear};
            if (o.age == 1) { cheap[0] = Archer; cheap[1] = Shield; cheap[2] = Spear; cheap[3] = Spear; cheap[4] = Spear; cheap[5] = Spear; }
            for (int k : cheap) {
                if (!o.unlocked(k)) continue;
                if (arena::prices[k] > spend || arena::weight(k) > room) continue;
                if (pickBuilding(k) < 0) continue;
                kind = k;
                break;
            }
        }
        if (kind < 0) break;
        int bid = pickBuilding(kind);
        if (bid < 0) break;
        if (!issueTrain(bid, kind)) break;
        armyPlanned += arena::weight(kind);
    }

    for (int p = 0; p < NCELL; p++) g_resv[p] = false;
    g_finalDest.clear();

    struct Actor {
        const Unit* u;
        Field* f;
        int tpos;
        int maxSteps;
        bool allowPost;
        bool allowU;
        bool allowB;
        bool preferB;
        int sortKey;
    };
    vector<Actor> actors;

    for (const Unit* up : own) {
        const Unit& u = *up;
        if (u.kind == Scout) {
            int si = -1;
            auto it = g_scoutSite.find(u.id);
            if (it != g_scoutSite.end()) si = it->second;
            if (si >= 0 && si < ns) {
                const Site& s = o.sites[si];
                bool inside = (hd(u.pos, s.pos) <= 2) || (s.second >= 0 && hd(u.pos, s.second) <= 2);
                if (!inside) {
                    Field* sf = getFieldRegion2(50000 + si, s.pos, s.second, 2);
                    if (sf && fdAt(sf, u.pos) != 0) {
                        actors.push_back({up, sf, s.pos, 2, false, false, false, false, 0});
                    }
                }
            } else {
                Field* gf = attackCtxGlobal ? enemyField : homeField;
                int gp = attackCtxGlobal ? enemyBasePos : g_rally;
                if (gf && fdAt(gf, u.pos) != 0) actors.push_back({up, gf, gp, 2, false, false, false, false, 0});
            }
            continue;
        }
        if (u.kind == Medic) {
            bool healable = false;
            for (const Unit* e : own) {
                if (e->id == u.id) continue;
                if (e->hp < unitMaxHp(e->kind, o.mask) && hd(u.pos, e->pos) <= 2) { healable = true; break; }
            }
            if (healable) continue;
            const Unit* ally = nullptr;
            int bd = 999;
            if (g_launched) {
                for (const Unit* e : own) {
                    if (e->kind == Scout || e->kind == Medic) continue;
                    auto it = g_role.find(e->id);
                    if (it == g_role.end() || it->second != 1) continue;
                    int d = hd(u.pos, e->pos);
                    if (d < bd) { bd = d; ally = e; }
                }
            }
            if (!ally) {
                for (const Unit* e : own) {
                    if (e->id == u.id || e->kind == Medic) continue;
                    int d = hd(u.pos, e->pos);
                    if (d < bd) { bd = d; ally = e; }
                }
            }
            if (ally) {
                if (bd > 3) {
                    Field* ff = getFieldExact(60000 + ally->pos, ally->pos);
                    if (ff && fdAt(ff, u.pos) != 0) actors.push_back({up, ff, ally->pos, 1, false, false, false, false, 0});
                }
            } else if (homeField && fdAt(homeField, u.pos) != 0) {
                actors.push_back({up, homeField, g_rally, 1, false, false, false, false, 0});
            }
            continue;
        }
        bool forceThreat = false;
        {
            auto sit = g_siteOrder.find(u.id);
            if (sit != g_siteOrder.end()) {
                int si = sit->second;
                bool siteRecall = homeThreat && (baseHpFrac < 0.86 || threatCount >= 4 || (nearestThreatD <= 6 && baseHpFrac < 0.96));
                if (si >= 0 && si < ns && !siteRecall) {
                    const Site& s = o.sites[si];
                    bool inside = (hd(u.pos, s.pos) <= 2) || (s.second >= 0 && hd(u.pos, s.second) <= 2);
                    const Unit* ne = nullptr;
                    int ned = 999;
                    for (const Unit* e : enemies) {
                        if (hd(e->pos, s.pos) <= 2 || (s.second >= 0 && hd(e->pos, s.second) <= 2)) {
                            int d = hd(u.pos, e->pos);
                            if (d < ned) { ned = d; ne = e; }
                        }
                    }
                    int maxSteps = arena::fast(u.kind) ? 2 : 1;
                    bool allowPost = (u.kind == Knight || u.kind == Rider);
                    if (inside) {
                        if (ne) {
                            if (u.ready <= 0) {
                                AtkPick ap = chooseAttackAt(o, u, u.pos, true, false, false);
                                if (ap.target >= 0) {
                                    if (c.orders.size() < 500) c.attack(u.id, ap.target);
                                    continue;
                                }
                            }
                            Field* ef = getFieldExact(43000 + ne->pos, ne->pos);
                            if (ef && fdAt(ef, u.pos) != 0) {
                                int fd = fdAt(ef, u.pos);
                                int sk = (fd >= 0 ? fd : 10000 + hd(u.pos, ne->pos));
                                actors.push_back({up, ef, ne->pos, maxSteps, allowPost, true, false, false, sk});
                            }
                        }
                        continue;
                    } else {
                        Field* sf = getFieldRegion2(50000 + si, s.pos, s.second, 2);
                        if (sf) {
                            if (u.ready <= 0) {
                                AtkPick ap = chooseAttackAt(o, u, u.pos, true, false, false);
                                if (ap.target >= 0) {
                                    if (c.orders.size() < 500) c.attack(u.id, ap.target);
                                    continue;
                                }
                            }
                            int fd = fdAt(sf, u.pos);
                            if (fd != 0) {
                                int sk = (fd >= 0 ? fd : 10000 + hd(u.pos, s.pos));
                                actors.push_back({up, sf, s.pos, maxSteps, allowPost, true, false, false, sk});
                            }
                        }
                        continue;
                    }
                }
                if (si >= 0 && si < ns && siteRecall) forceThreat = true;
            }
        }
        auto rit = g_role.find(u.id);
        int role = (rit != g_role.end() ? rit->second : 1);
        bool useThreat = forceThreat || (activeDefense && (role == 2 || !g_launched || recall));
        Field* gf = nullptr;
        int gpos = g_rally;
        bool attackCtx = false;
        if (useThreat && threatField) { gf = threatField; gpos = threatPos; }
        else if (targetTeam >= 0 && g_launched && !recall && role == 1 && enemyField) {
            gf = enemyField; gpos = enemyBasePos; attackCtx = true;
        } else { gf = homeField; gpos = g_rally; }

        bool siege = (u.kind == Sapper || u.kind == Ballista || u.kind == Trebuchet);
        bool allowU = true, allowB = true, preferB = false;
        if (attackCtx && siege) { preferB = true; allowU = false; }

        if (u.ready <= 0) {
            AtkPick ap = chooseAttackAt(o, u, u.pos, allowU, allowB, preferB);
            if (ap.target >= 0) {
                if (c.orders.size() < 500) c.attack(u.id, ap.target);
                continue;
            }
        }
        if (u.kind == Ballista || u.kind == Trebuchet) {
            bool hold = attackCtx ? anyBuildingInRange(o, u, u.pos) : anyTargetInRange(o, u, u.pos);
            if (hold) continue;
        }
        if (u.kind == Trebuchet) {
            if (!attackCtx) {
                bool tooClose = false;
                for (const Unit* e : enemies) if (hd(u.pos, e->pos) < 4) { tooClose = true; break; }
                if (tooClose) continue;
            }
            if (attackCtx && enemyBasePos >= 0 && hd(u.pos, enemyBasePos) <= 5) continue;
        }
        if (!gf) continue;
        if (fdAt(gf, u.pos) == 0) continue;
        int maxSteps = arena::fast(u.kind) ? 2 : 1;
        bool allowPost = (u.kind == Knight || u.kind == Rider);
        Actor a;
        a.u = up; a.f = gf; a.tpos = gpos; a.maxSteps = maxSteps;
        a.allowPost = allowPost; a.allowU = allowU; a.allowB = allowB; a.preferB = preferB;
        int fd = fdAt(gf, u.pos);
        a.sortKey = (fd >= 0 ? fd : 10000 + hd(u.pos, gpos));
        actors.push_back(a);
    }

    sort(actors.begin(), actors.end(), [](const Actor& a, const Actor& b) {
        return a.sortKey < b.sortKey;
    });
    for (const Actor& a : actors) {
        if (c.orders.size() >= 506) break;
        MovePlan mp = planUnitMove(o, *a.u, a.f, a.tpos, a.maxSteps, a.allowPost, a.allowU, a.allowB, a.preferB);
        if (mp.p1 < 0) continue;
        int fin = (mp.p2 >= 0 ? mp.p2 : mp.p1);
        if (!freeCell(fin) || g_resv[fin]) continue;
        c.step(a.u->id, mp.p1, mp.p2);
        g_resv[fin] = true;
        g_finalDest[a.u->id] = fin;
        if (mp.attack >= 0 && c.orders.size() < 511) c.attack(a.u->id, mp.attack);
    }
}
