#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <map>
#include <vector>
using namespace arena;

namespace {
const int N = 2500;
const short FARD = 30000;
bool blk[N];
int occ[N];
bool claimedC[N], vacated[N], bld[N];
int oreLeft[N], oreAdj[N], oreBan[N];
struct Field { int goal; std::array<short, N> d; };
Field pool[40];
int nPool = 0;
short nbr[N][6];
int nbn[N];
bool nbInit = false;

const std::array<short, N>& field(int goal) {
    for (int i = 0; i < nPool; i++) if (pool[i].goal == goal) return pool[i].d;
    int idx = nPool < 40 ? nPool++ : 39;
    Field& f = pool[idx];
    f.goal = goal;
    f.d.fill(FARD);
    static int q[N + 16];
    if (!nbInit) {
        nbInit = true;
        for (int p = 0; p < N; p++) { nbn[p] = 0; for (int n : neighbors(p)) if (nbn[p] < 6) nbr[p][nbn[p]++] = (short)n; }
    }
    short* dd = f.d.data();
    int h = 0, t = 0;
    dd[goal] = 0; q[t++] = goal;
    if (blk[goal]) for (int i = 0; i < nbn[goal]; i++) { int n = nbr[goal][i]; dd[n] = 1; q[t++] = n; }
    while (h < t) {
        const int p = q[h++];
        const short nd = (short)(dd[p] + 1);
        const short* np = nbr[p];
        for (int i = 0, e = nbn[p]; i < e; i++) {
            const int n = np[i];
            if (!blk[n] && dd[n] > nd) { dd[n] = nd; q[t++] = n; }
        }
    }
    return f.d;
}

inline bool freeCell(int p) { return !blk[p] && !claimedC[p] && (occ[p] < 0 || vacated[p]); }
inline bool plain(char t) { return t == '.' || t == '^'; }

bool stepField(const Obs& o, Commands& c, const Unit& u, const std::array<short, N>& d, bool side) {
    int cur = u.pos, best = -1; short bd = FARD; int bkey = 1000000;
    for (int n : neighbors(cur)) if (freeCell(n)) {
        int key = d[n] * 2 - (o.tiles[n] == '^' ? 1 : 0);
        if (key < bkey) { bkey = key; bd = d[n]; best = n; }
    }
    if (best < 0) return false;
    if (bd > d[cur] || (bd == d[cur] && !side)) return false;
    int second = -1;
    if (fast(u.kind) && plain(o.tiles[best]) && bd > 0) {
        short b2 = bd;
        for (int n : neighbors(best)) if (n != cur && freeCell(n) && d[n] < b2) { b2 = d[n]; second = n; }
    }
    c.step(u.id, best, second);
    vacated[cur] = true; claimedC[best] = true;
    if (second >= 0) claimedC[second] = true;
    return true;
}

bool stepToward(Commands& c, const Unit& u, int target) {
    int cur = u.pos, best = -1, bd = distance(cur, target);
    for (int n : neighbors(cur)) if (freeCell(n)) { int v = distance(n, target); if (v < bd) { bd = v; best = n; } }
    if (best < 0) return false;
    c.step(u.id, best);
    vacated[cur] = true; claimedC[best] = true;
    return true;
}
}

void act(const Obs& o, Commands& c) {
    static std::vector<Order> lastOrders;
    static std::map<int, int> badSite;
    static std::map<int, int> garr;
    static int trained = 0, lastBeaconTry = -100, bigRetry = 0, collRetry = 0;
    const auto t0 = std::chrono::steady_clock::now();
    auto usSince = [&]() { return (int)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count(); };
    static int capBan[8] = {0};
    static int atkOn = 0, lastTgtSite = -1, bigRadius = 12, atkHold = 0;
    static int siteHold[8] = {0};
    static double siteThreat[8];
    for (int si = 0; si < 8; si++) siteThreat[si] *= 0.996;
    static int failCnt = 0, lastFail = 0;
    if (failCnt > 0 && o.round - lastFail > 120) { failCnt--; lastFail = o.round; }
    static std::map<int, std::array<int, 3>> atkMem;
    static double seenK[21];
    const int me = o.me;
    if (me < 0 || me >= (int)o.bases.size() || (int)o.tiles.size() < N) return;
    const int home = o.bases[me];

    for (int p = 0; p < N; p++) { blk[p] = !walkableTerrain(o.tiles[p]); occ[p] = -1; claimedC[p] = false; vacated[p] = false; bld[p] = false; }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); i++) if (o.alive[i] && valid(o.bases[i])) {
        blk[o.bases[i]] = true; bld[o.bases[i]] = true;
        for (int n : neighbors(o.bases[i])) { blk[n] = true; bld[n] = true; }
    }
    for (auto& b : o.buildings) {
        if (!valid(b.pos)) continue;
        bld[b.pos] = true;
        if (radius(b.kind)) for (int n : neighbors(b.pos)) bld[n] = true;
        if (b.team == me && b.kind == Wall && !b.left) continue;
        blk[b.pos] = true;
        if (radius(b.kind)) for (int n : neighbors(b.pos)) blk[n] = true;
    }
    for (size_t i = 0; i < o.units.size(); i++) if (valid(o.units[i].pos)) occ[o.units[i].pos] = (int)i;
    nPool = 0;

    for (auto& is : o.issues) {
        if (is.index < 0 || is.index >= (int)lastOrders.size()) continue;
        const Order& od = lastOrders[is.index];
        if (od.op == 4 && (is.reason == Problem::BadSite || is.reason == Problem::Conflict || is.reason == Problem::DuplicateBuild)) badSite[od.b] = o.round + 80;
    }

    std::vector<int> mine, foes;
    int cnt[21] = {0};
    for (size_t i = 0; i < o.units.size(); i++) {
        const Unit& u = o.units[i];
        if (u.team == me) { mine.push_back((int)i); if (u.kind >= 0 && u.kind < 21) cnt[u.kind]++; }
        else foes.push_back((int)i);
    }
    for (int k2 = 0; k2 < 21; k2++) seenK[k2] *= 0.99;
    for (int fi : foes) { int kk = o.units[fi].kind; if (kk >= 0 && kk < 21) seenK[kk] += 0.2; }
    int nBeacon = 0;
    for (auto& b : o.buildings) if (b.team == me && b.kind == Beacon) nBeacon++;
    static bool oreInit = false;
    if (!oreInit) {
        oreInit = true;
        lastOrders.reserve(1024);
        for (int p = 0; p < N; p++) oreAdj[p] = 0;
        for (int p = 0; p < N; p++) if (o.tiles[p] == '$' || o.tiles[p] == '*') {
            const int px = p % 50, py = p / 50;
            for (int y = std::max(0, py - 2); y <= std::min(49, py + 2); y++)
                for (int x = std::max(0, px - 2); x <= std::min(49, px + 2); x++)
                    if (distance(p, y * 50 + x) <= 2) oreAdj[y * 50 + x]++;
        }
    }
    for (int p = 0; p < N; p++) oreLeft[p] = -1;
    for (auto& m : o.ores) if (valid(m.pos)) oreLeft[m.pos] = m.left;
    {
        static std::map<int, int> collPrev;
        std::map<int, int> collNow;
        for (auto& b : o.buildings) if (b.team == me && b.kind == Collector && valid(b.ore)) collNow[b.pos] = b.ore;
        for (auto& pr : collPrev) if (!collNow.count(pr.first) && oreLeft[pr.second] != 0)
            oreBan[pr.second] = o.round + (distance(pr.second, home) <= 9 ? 10 : 30);
        collPrev.swap(collNow);
    }
    std::vector<const Building*> myB, foeB;
    int nBarr = 0, nBarrBuilding = 0, nColl = 0, nCastle = 0, nCastleDone = 0, nAcad = 0, nAcadDone = 0;
    for (auto& b : o.buildings) {
        if (b.team == me) {
            myB.push_back(&b);
            if (b.kind == Barracks) { nBarr++; if (b.left) nBarrBuilding++; }
            else if (b.kind == Collector) { if (!(valid(b.ore) && oreLeft[b.ore] == 0)) nColl++; }
            else if (b.kind == Castle) { nCastle++; if (!b.left) nCastleDone++; }
            else if (b.kind == Academy) { nAcad++; if (!b.left) nAcadDone++; }
            if (b.training >= 0 && b.training < 21) cnt[b.training]++;
        } else if (b.team >= 0 && valid(b.pos)) foeB.push_back(&b);
    }
    int ebase = -1, ebd = 1000000;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); i++) if ((int)i != me && o.alive[i]) {
        int d = distance(home, o.bases[i]);
        if (d < ebd) { ebd = d; ebase = o.bases[i]; }
    }
    int nThreat = 0, threatPos = -1, threatD = 99, nHomeT = 0, threatStr = 0;
    for (int fi : foes) {
        const Unit& e = o.units[fi];
        int best = 99;
        for (auto b : myB) { if (b->kind == Wall) continue; int d = distance(e.pos, b->pos); if (d < best) best = d; }
        if (best <= 6) { nThreat++; threatStr += prices[e.kind >= 0 && e.kind <= Cannon ? e.kind : 0]; if (best < threatD) { threatD = best; threatPos = e.pos; } }
        if (distance(e.pos, home) <= 10) nHomeT++;
    }
    const bool anyThreat = nThreat > 0;
    const int army = (int)mine.size();
    const bool threat = nHomeT >= 3 && army < nHomeT * 3 / 2 + 3;
    const int ns = (int)o.sites.size();

    // ---------------- economy ----------------
    int money = o.money;
    const int oreReach = o.round > 300 ? 36 : 26;
    std::vector<std::pair<int, int>> pend;
    std::vector<int> pendOre;
    auto okPend = [&](int k, int p, int ore) {
        auto it = badSite.find(p);
        if (it != badSite.end() && it->second > o.round) return false;
        for (auto& pr : pend) {
            int r2 = radius(pr.first), r = radius(k);
            int gap = distance(p, pr.second) - r - r2;
            if (gap <= int(r || r2)) return false;
        }
        if (ore >= 0) for (int po : pendOre) if (po == ore) return false;
        return true;
    };
    auto doBuild = [&](int k, int p, int ore) {
        c.build(k, p, ore); money -= prices[k]; pend.push_back({k, p});
        if (ore >= 0) pendOre.push_back(ore);
    };
    const int focus = ebase >= 0 ? ebase : 1275;
    auto findBig = [&](int k) -> int {
        if (o.round < bigRetry || (o.round > 1 && usSince() > 3000)) return -1;
        int best = -1;
        std::vector<std::pair<int, int>> cands;
        for (int p = 0; p < N; p++) {
            int dh = distance(p, home);
            if (dh > bigRadius || blk[p] || occ[p] >= 0 || neighbors(p).size() != 6 || !plain(o.tiles[p])) continue;
            bool bad = false;
            for (int n : neighbors(p)) {
                if (blk[n] || occ[n] >= 0 || !plain(o.tiles[n])) { bad = true; break; }
                for (int n2 : neighbors(n)) if (bld[n2]) { bad = true; break; }
                if (bad) break;
            }
            if (bad || !okPend(k, p, -1)) continue;
            int s = dh * 4 + distance(p, focus) + oreAdj[p] * 6;
            if (k == Castle) for (auto b : myB) if (b->kind == Collector && distance(b->pos, p) <= 6) s -= 5;
            cands.push_back({s, p});
        }
        std::sort(cands.begin(), cands.end());
        int tries = 0;
        for (auto& pr : cands) {
            if (o.can_build(k, pr.second)) { best = pr.second; break; }
            if (++tries >= 30) break;
        }
        if (best < 0) { bigRetry = o.round + 6; bigRadius = std::min(26, bigRadius + 4); }
        return best;
    };
    auto findColl = [&](int& oreOut) -> int {
        if (o.round < collRetry || (o.round > 1 && usSince() > 3000)) return -1;
        int best = -1, bs = 1000000;
        for (auto& m : o.ores) {
            if (m.left == 0 || m.owner >= 0 || !valid(m.pos) || oreBan[m.pos] > o.round) continue;
            int dh = distance(m.pos, home);
            if (dh > oreReach) continue;
            bool nearer = false;
            for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); i++)
                if ((int)i != me && o.alive[i] && distance(m.pos, o.bases[i]) < dh) nearer = true;
            if (nearer) continue;
            bool foeNear = false;
            for (int fi : foes) if (distance(o.units[fi].pos, m.pos) <= 6) { foeNear = true; break; }
            if (foeNear) continue;
            for (int p : neighbors(m.pos)) {
                if (blk[p] || occ[p] >= 0 || !plain(o.tiles[p])) continue;
                if (!o.can_build(Collector, p, m.pos) || !okPend(Collector, p, m.pos)) continue;
                int s = distance(p, home) * 2 - (o.tiles[m.pos] == '*' ? 5 : 0);
                if (s < bs) { bs = s; best = p; oreOut = m.pos; }
            }
        }
        if (best < 0) collRetry = o.round + 6;
        return best;
    };

    int reserve = 0;
    if (nBarr == 0 && money >= prices[Barracks]) {
        int p = findBig(Barracks);
        if (p >= 0) { doBuild(Barracks, p, -1); nBarr++; nBarrBuilding++; }
    }
    int collTarget = o.round < 4 ? 2 : 3;
    if (army >= 2) collTarget = 4;
    if (army >= 4) collTarget = 5;
    if (army >= 6 || o.round > 100) collTarget = 24;
    if (threat && nColl >= 2) collTarget = 0;
    bool collFail = o.round < collRetry;
    for (int guard = 0; guard < 3 && nColl < collTarget && money >= prices[Collector] && nBarr > 0 && !collFail; guard++) {
        int ore = -1;
        int p = findColl(ore);
        if (p < 0) { collFail = true; break; }
        doBuild(Collector, p, ore); nColl++;
    }
    int eArmyMax = 0;
    {
        int per[8] = {0};
        for (int fi : foes) { int t = o.units[fi].team; if (t >= 0 && t < 8) per[t]++; }
        for (auto& m : o.last_seen) if (m.team != me && m.team >= 0 && m.team < 8 && m.kind >= 0 && m.kind <= Trebuchet && o.round - m.round <= 60) per[m.team]++;
        for (int t = 0; t < 8; t++) eArmyMax = std::max(eArmyMax, per[t]);
    }
    if (collFail && nBeacon < (o.round > 300 ? 10 : 6) && money >= prices[Beacon] && !threat && o.round - lastBeaconTry >= 4) {
        lastBeaconTry = o.round;
        int bestOre = -1, bestD = 1000;
        for (auto& m : o.ores) {
            if (m.left == 0 || m.owner >= 0 || !valid(m.pos) || oreBan[m.pos] > o.round) continue;
            int dh = distance(m.pos, home);
            if (dh > oreReach) continue;
            bool nearer = false;
            for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); i++)
                if ((int)i != me && o.alive[i] && distance(m.pos, o.bases[i]) < dh) nearer = true;
            if (nearer) continue;
            int dmin = 1000;
            for (auto b : myB) if (extends(b->kind)) dmin = std::min(dmin, distance(m.pos, b->pos) - radius(b->kind));
            for (auto& pr : pend) if (extends(pr.first)) dmin = std::min(dmin, distance(m.pos, pr.second) - radius(pr.first));
            if (dmin > 6 && dmin < bestD) { bestD = dmin; bestOre = m.pos; }
        }
        if (bestOre >= 0) {
            int bp = -1;
            static int stamp[N];
            static int stampGen = 0;
            stampGen++;
            std::vector<std::pair<int, int>> cands;
            for (auto b : myB) {
                if (b->left || !extends(b->kind) || !valid(b->pos)) continue;
                const int R = 5 + radius(b->kind);
                const int bx = b->pos % 50, by = b->pos / 50;
                for (int y = std::max(0, by - R); y <= std::min(49, by + R); y++)
                    for (int x = std::max(0, bx - R); x <= std::min(49, bx + R); x++) {
                        const int p = y * 50 + x;
                        if (stamp[p] == stampGen || blk[p] || occ[p] >= 0 || !plain(o.tiles[p])) continue;
                        if (distance(p, b->pos) > R) continue;
                        stamp[p] = stampGen;
                        int dO = distance(p, bestOre);
                        if (dO >= bestD - 1 || dO < 2 || !okPend(Beacon, p, -1)) continue;
                        cands.push_back({dO * 10 + distance(p, home), p});
                    }
            }
            std::sort(cands.begin(), cands.end());
            int tries = 0;
            for (auto& pr : cands) {
                if (o.can_build(Beacon, pr.second)) { bp = pr.second; break; }
                if (++tries >= 12) break;
            }
            if (bp >= 0) { doBuild(Beacon, bp, -1); nBeacon++; }
        }
    }
    if (o.upgrade == 0) {
        if (o.age == 1 && ((army >= 5 && (nColl >= 4 || collFail)) || o.round > 110)) {
            if (money >= 280) { c.upgrade(); money -= 280; }
            else if (!threat) reserve = std::max(reserve, 280);
        } else if (o.age == 2 && nCastleDone > 0 && o.round > 40 && (army >= 14 || o.round > 260)) {
            if (money >= 520) { c.upgrade(); money -= 520; }
            else if (!threat) reserve = std::max(reserve, 520);
        }
    }
    if (o.age >= 2 && nCastle == 0 && (army >= 8 || o.round > 180)) {
        if (money >= prices[Castle]) {
            int p = findBig(Castle);
            if (p >= 0) { doBuild(Castle, p, -1); nCastle++; }
        } else if (!threat) reserve = std::max(reserve, prices[Castle]);
    }
    if (o.age >= 3 && nAcad == 0) {
        if (money >= prices[Academy]) {
            int p = findBig(Academy);
            if (p >= 0) { doBuild(Academy, p, -1); nAcad++; }
        } else if (!threat) reserve = std::max(reserve, prices[Academy]);
    }
    if (nAcadDone > 0 && o.research < 0) {
        const bool vetFirst = army >= 20 || nColl < 4;
        const int techOrder[3] = {vetFirst ? Veterans : Mining, vetFirst ? Mining : Veterans, Powder};
        for (int t : techOrder) if (!(o.mask & (1 << t))) {
            if (t == Powder && army < 34 && money < 520) break;
            if (money >= tech_price(t)) { c.research(t); money -= tech_price(t); }
            else if (!threat) reserve = std::max(reserve, tech_price(t));
            break;
        }
    }
    {
        const int ageCap = o.age == 1 ? 45 : o.age == 2 ? 75 : 110;
        bool popTight = o.pop >= o.cap - 2 && o.cap < ageCap;
        bool busy = true;
        for (auto b : myB) if ((b->kind == Barracks || b->kind == Castle) && !b->left && b->queue < 2) busy = false;
        if (nBarr > 0 && nBarr < 8 && nBarrBuilding == 0 && (popTight || (busy && (money >= reserve + 150 || (threat && money >= 90)))) && money >= prices[Barracks]) {
            int p = findBig(Barracks);
            if (p >= 0) { doBuild(Barracks, p, -1); nBarr++; }
        }
        if (o.age >= 2 && nCastle >= 1 && nCastle < 3 && nCastle == nCastleDone && o.pop >= o.cap - 3 && money >= reserve + prices[Castle] + 250) {
            int p = findBig(Castle);
            if (p >= 0) { doBuild(Castle, p, -1); nCastle++; }
        }
    }
    {
        double tot = 0.001;
        for (int k2 = 0; k2 <= Trebuchet; k2++) tot += seenK[k2];
        const double shA = (seenK[Archer] + seenK[Rider] + seenK[Gunner]) / tot, shK = seenK[Knight] / tot, shS = seenK[Spear] / tot, shSh = seenK[Shield] / tot;
        double w[21] = {0};
        w[Spear] = std::max(0.15, 1.0 + 2.0 * shK - 1.0 * shA);
        w[Shield] = 0.25 + 2.0 * shA;
        w[Archer] = std::max(0.3, 1.0 + shS - shSh - 0.5 * shK);
        if (o.age >= 2) w[Knight] = std::max(0.3, 2.0 + shA + shSh - 2.0 * shS - 4.0 * std::max(0.0, shS - 0.25));
        if (o.unlocked(Gunner)) w[Gunner] = 0.3 + shSh + (o.pop >= 95 ? 1.0 : 0.0);
        auto pickKind = [&]() -> int {
            if (o.age == 1 && trained < 2 && ns >= 2) return Scout;
            const int wantMed = army < 8 ? 0 : std::min(6, 1 + (army - 8) / 11);
            if (cnt[Medic] < wantMed) return Medic;
            int best = Spear; double bv = 1e18;
            for (int k2 : {Spear, Shield, Archer, Knight, Gunner}) if (w[k2] > 0) {
                double v = (cnt[k2] + 0.5) / w[k2];
                if (v < bv) { bv = v; best = k2; }
            }
            return best;
        };
        int pop = o.pop;
        const int minArmy = o.age == 1 ? 6 : 10;
        for (auto b : myB) {
            if (b->left || (b->kind != Barracks && b->kind != Castle)) continue;
            int q = b->queue;
            while (q < 2) {
                int k = pickKind();
                if (threat && money < prices[k] && money >= prices[Spear]) k = Spear;
                if (pop + weight(k) > o.cap || money < prices[k]) break;
                if (money - prices[k] < reserve && !threat && army >= minArmy && (o.age == 1 || army >= std::min(eArmyMax, 12))) break;
                c.train(b->id, k); money -= prices[k]; pop += weight(k); cnt[k]++; q++; trained++;
            }
        }
    }

    // ---------------- military ----------------
    const auto& fh = field(home);
    std::vector<int> ord;
    for (int i = 0; i < ns; i++) if (o.sites[i].pos >= 0 && o.sites[i].pos < N && fh[o.sites[i].pos] < FARD) ord.push_back(i);
    std::sort(ord.begin(), ord.end(), [&](int a, int b) { return fh[o.sites[a].pos] < fh[o.sites[b].pos]; });
    auto contested = [&](const Site& s) {
        if (s.owner == me && s.claim >= 0 && s.claim != me && s.progress > 0) return true;
        if (s.owner == me && s.claim == me && s.progress > 0 && s.progress < 12) return true;
        for (int fi : foes) {
            int ep = o.units[fi].pos;
            if (distance(ep, s.pos) <= 3 || (s.second >= 0 && distance(ep, s.second) <= 3)) return true;
        }
        return false;
    };
    {
        std::vector<int> ids;
        for (int i : mine) ids.push_back(o.units[i].id);
        std::sort(ids.begin(), ids.end());
        for (auto it = garr.begin(); it != garr.end();) {
            bool ok = std::binary_search(ids.begin(), ids.end(), it->first) && it->second < ns;
            if (!ok) {
                if (it->second >= 0 && it->second < ns && it->second < 8 && o.sites[it->second].owner != me) capBan[it->second] = o.round + 150;
                it = garr.erase(it);
            } else ++it;
        }
        for (int si : ord) {
            const Site& s = o.sites[si];
            const bool mineS = s.owner == me;
            int G;
            if (mineS) G = army >= 50 ? 3 : army >= 14 ? 2 : 1;
            else G = (contested(s) || (si < 8 && capBan[si] > o.round)) ? 0 : 1;
            int have = 0;
            for (auto& g : garr) if (g.second == si) have++;
            while (have < G) {
                int best = -1, bs = 1000000;
                for (int i : mine) {
                    const Unit& u = o.units[i];
                    if (garr.count(u.id) || u.kind == Medic) continue;
                    int s2 = distance(u.pos, s.pos);
                    if (mineS) s2 += fast(u.kind) ? 8 : 0; else s2 -= (u.kind == Scout ? 40 : 0);
                    if (s2 < bs) { bs = s2; best = i; }
                }
                if (best < 0 || (mineS && bs > 14)) break;
                garr[o.units[best].id] = si; have++;
            }
        }
    }
    int mainN = 0;
    for (int i : mine) if (!garr.count(o.units[i].id)) mainN++;
    static int sitePrev[8][3];
    static int siteStuck[8];
    for (int si = 0; si < ns && si < 8; si++) {
        const Site& s = o.sites[si];
        if (sitePrev[si][0] == s.owner && sitePrev[si][1] == s.claim && sitePrev[si][2] == s.progress) siteStuck[si]++;
        else siteStuck[si] = 0;
        sitePrev[si][0] = s.owner; sitePrev[si][1] = s.claim; sitePrev[si][2] = s.progress;
    }
    int tgt = -1; bool attackMode = false;
    int myStr = 0;
    for (int i : mine) if (!garr.count(o.units[i].id)) myStr += prices[o.units[i].kind];
    std::vector<int> defGoal(o.units.size(), -1);
    if (anyThreat && threatPos >= 0) {
        std::vector<std::pair<int, int>> cand;
        int nHome = 0;
        for (int fi : foes) if (distance(o.units[fi].pos, home) <= 8) nHome++;
        const int lim = nHome >= 4 ? 100 : 26;
        for (int i : mine) if (!garr.count(o.units[i].id) && distance(o.units[i].pos, threatPos) <= lim) cand.push_back({distance(o.units[i].pos, threatPos), i});
        std::sort(cand.begin(), cand.end());
        int K = std::min((int)cand.size(), nHome >= 4 ? 3 * nThreat + 4 : 2 * nThreat + 2);
        int defStr = 0;
        for (int j = 0; j < K; j++) defStr += prices[o.units[cand[j].second].kind];
        if (nHomeT >= 2 || defStr * 10 >= threatStr * 12)
            for (int j = 0; j < K; j++) defGoal[cand[j].second] = threatPos;
    }
    auto enemyStrAt = [&](int pos, int r) {
        int s = 0;
        for (int fi : foes) if (distance(o.units[fi].pos, pos) <= r) s += prices[o.units[fi].kind];
        for (auto b : foeB) if ((b->kind == Castle || b->kind == Tower || b->kind == Cannon) && distance(b->pos, pos) <= r + 3)
            s += b->kind == Castle ? 350 : b->kind == Cannon ? 250 : 120;
        for (auto& m : o.last_seen) {
            if (m.team == me || m.kind < 0 || m.kind > Cannon || distance(m.pos, pos) > r + 1) continue;
            if (m.kind <= Trebuchet) { if (o.round - m.round <= 50) s += prices[m.kind]; }
            else if (m.kind == Castle) s += 350;
            else if (m.kind == Cannon) s += 250;
            else if (m.kind == Tower) s += 120;
        }
        return s;
    };
    {
        const int thr[3] = {1, 4, 8};
        int ownCnt[8] = {0};
        for (auto& s : o.sites) if (s.owner >= 0 && s.owner < 8) ownCnt[s.owner]++;
        int maxOther = 0;
        for (int t = 0; t < 8; t++) if (t != me) maxOther = std::max(maxOther, ownCnt[t]);
        const bool desperate = o.round >= 560 && (me < 8 ? ownCnt[me] : 0) < maxOther;
        int firstOwned = -1, fwdOwned = -1, fwdD = 1000000, needFirst = -1, tgtSite = -1; bool allMine = true;
        std::vector<int> secured;
        for (size_t k = 0; k < ord.size(); k++) {
            const Site& s = o.sites[ord[k]];
            const bool cont = contested(s);
            int gc = 0;
            for (auto& g : garr) if (g.second == ord[k]) gc++;
            const bool capturing = s.owner != me && !cont && gc > 0;
            bool need = (s.owner != me && !capturing) || cont;
            if (!need) {
                secured.push_back(s.pos);
                if (firstOwned < 0) firstOwned = s.pos;
                if (s.owner == me) {
                    int de = ebase >= 0 ? distance(s.pos, ebase) : 0;
                    if (de < fwdD) { fwdD = de; fwdOwned = s.pos; }
                } else allMine = false;
                continue;
            }
            const int si = ord[k];
            const int es7 = enemyStrAt(s.pos, 7);
            bool held = si < 8 && siteHold[si] > o.round;
            int myLocal = 0, myNear = 0;
            for (int i : mine) {
                const Unit& u = o.units[i];
                if (garr.count(u.id)) continue;
                const int dd = distance(u.pos, s.pos);
                if (dd <= 9) myLocal += prices[u.kind];
                if (dd <= 18) myNear += prices[u.kind];
            }
            int esg = es7;
            if (si < 8) {
                if (myLocal > 0) siteThreat[si] = es7;
                else if (es7 > siteThreat[si]) siteThreat[si] = es7;
                esg = std::max(es7, (int)siteThreat[si]);
            }
            if (!held && es7 > 0 && si < 8 && myLocal > 0 && myLocal * 10 < es7 * 6 && myNear * 10 < es7 * 9) {
                siteHold[si] = o.round + 30; held = true;
                failCnt = std::min(failCnt + 1, 4); lastFail = o.round;
            }
            if (cont && !held) {
                const int needStr = enemyStrAt(s.pos, 5) * 3 / 2 + 30;
                if (needStr * 2 <= myStr) {
                    int goalP = s.pos;
                    for (int fi : foes) {
                        int ep = o.units[fi].pos;
                        if (distance(ep, s.pos) <= 3 || (s.second >= 0 && distance(ep, s.second) <= 3)) { goalP = ep; break; }
                    }
                    std::vector<std::pair<int, int>> cand;
                    for (int i : mine) {
                        const Unit& u = o.units[i];
                        if (garr.count(u.id) || defGoal[i] >= 0 || u.kind == Medic || u.kind == Scout) continue;
                        cand.push_back({distance(u.pos, s.pos), i});
                    }
                    std::sort(cand.begin(), cand.end());
                    int acc = 0;
                    for (auto& pr : cand) {
                        if (acc >= needStr) break;
                        defGoal[pr.second] = goalP; acc += prices[o.units[pr.second].kind];
                    }
                    if (acc >= needStr) {
                        if (s.owner == me) {
                            secured.push_back(s.pos);
                            if (firstOwned < 0) firstOwned = s.pos;
                        } else allMine = false;
                        continue;
                    }
                }
            }
            allMine = false;
            if (needFirst < 0) needFirst = s.pos;
            const int needN = desperate ? thr[std::min<int>((int)k, 2)] : std::max(thr[std::min<int>((int)k, 2)], 10 * failCnt);
            if (!held && tgt < 0 && mainN >= needN && (desperate || myStr * 10 >= esg * ((si == lastTgtSite ? 8 : 12) + 5 * failCnt))) { tgt = s.pos; tgtSite = si; }
        }
        lastTgtSite = tgtSite;
        if (tgtSite >= 0) atkOn = 0;
        if (tgtSite >= 0) {
            const Site& s = o.sites[tgtSite];
            bool nearP = false, nearS = false;
            for (int fi : foes) {
                int ep = o.units[fi].pos;
                if (distance(ep, s.pos) <= 3) nearP = true;
                if (s.second >= 0 && distance(ep, s.second) <= 3) nearS = true;
            }
            int fortP = -1, fortD = 8;
            for (auto b : foeB) if ((b->kind == Castle || b->kind == Tower || b->kind == Cannon) && !b->left && valid(b->pos)) {
                int df = distance(b->pos, s.pos) - radius(b->kind);
                if (s.second >= 0) df = std::min(df, distance(b->pos, s.second) - radius(b->kind));
                if (df < fortD) { fortD = df; fortP = b->pos; }
            }
            if (fortP >= 0 && !nearP && !nearS) tgt = fortP;
            else if (nearS && !nearP && s.second < N) tgt = s.second;
            else if (!nearP && !nearS && tgtSite < 8 && siteStuck[tgtSite] >= 8) {
                int bq = -1, bqd = 2;
                for (int a : {s.pos, s.second}) {
                    if (a < 0 || a >= N) continue;
                    for (int q = 0; q < N; q++) {
                        if (blk[q] || distance(q, a) > 2) continue;
                        int md = 99;
                        for (int i : mine) md = std::min(md, distance(q, o.units[i].pos));
                        if (md > bqd) { bqd = md; bq = q; }
                    }
                }
                if (bq >= 0) tgt = bq;
            }
        }
        if (!secured.empty()) {
            if (mainN < 4) firstOwned = secured[0];
            else if (needFirst >= 0) {
                int bdn = 1000000;
                for (int sp : secured) {
                    int dn = distance(sp, needFirst);
                    if (dn < bdn) { bdn = dn; firstOwned = sp; }
                }
            } else firstOwned = secured[std::min<size_t>(1, secured.size() - 1)];
        }
        if (tgt < 0) {
            const int eb = ebase >= 0 ? enemyStrAt(ebase, 9) : 0;
            if (atkOn && ebase >= 0 && eb > 0) {
                int myLocal = 0, myNear = 0;
                for (int i : mine) {
                    const Unit& u = o.units[i];
                    if (garr.count(u.id)) continue;
                    const int dd = distance(u.pos, ebase);
                    if (dd <= 12) myLocal += prices[u.kind];
                    if (dd <= 22) myNear += prices[u.kind];
                }
                if (myLocal > 0 && myLocal * 10 < eb * 6 && myNear * 10 < eb * 9) {
                    atkHold = o.round + 40; atkOn = 0;
                    failCnt = std::min(failCnt + 1, 4); lastFail = o.round;
                }
            }
            const bool canAtk = ebase >= 0 && o.round >= atkHold && (allMine || (o.round > 450 && mainN >= 24)) &&
                (atkOn ? (mainN >= 8 && myStr * 10 >= eb * 8) : (mainN >= 18 && myStr * 10 >= eb * 15));
            if (canAtk) {
                tgt = ebase; attackMode = true; atkOn = 1;
                int bestC = -1, bcd = FARD;
                for (auto b : foeB) if ((b->kind == Castle || b->kind == Tower || b->kind == Cannon) && !b->left && valid(b->pos) && distance(b->pos, ebase) <= 14) {
                    int dc = FARD;
                    for (int n : neighbors(b->pos)) {
                        if (fh[n] < dc) dc = fh[n];
                        if (radius(b->kind)) for (int n2 : neighbors(n)) if (fh[n2] < dc) dc = fh[n2];
                    }
                    if (dc < bcd) { bcd = dc; bestC = b->pos; }
                }
                if (bestC >= 0) tgt = bestC;
            }
            else if (allMine && fwdOwned >= 0) { atkOn = 0; tgt = fwdOwned; }
            else if (firstOwned >= 0) tgt = firstOwned;
            else if (ord.empty() && ebase >= 0) { tgt = ebase; attackMode = true; }
            else tgt = home;
        }
    }
    struct Plan { int ui, goal, role, dg; };
    std::vector<Plan> plans;
    std::vector<int> ds;
    for (int i : mine) {
        const Unit& u = o.units[i];
        Plan p{i, tgt, 0, 0};
        auto it = garr.find(u.id);
        if (it != garr.end()) { p.goal = o.sites[it->second].pos; p.role = 1; }
        else if (defGoal[i] >= 0) { p.goal = defGoal[i]; p.role = 2; }
        p.dg = field(p.goal)[u.pos];
        if (p.role == 0 && p.dg < FARD && u.kind != Medic) ds.push_back(p.dg);
        plans.push_back(p);
    }
    int ref = 0;
    if (!ds.empty()) { std::sort(ds.begin(), ds.end()); ref = ds[std::min<size_t>(ds.size() / 2, 15)]; }
    std::sort(plans.begin(), plans.end(), [](const Plan& a, const Plan& b) { return a.dg < b.dg; });

    std::vector<int> pendDmg(o.units.size(), 0);
    const bool powder = (o.mask & (1 << Powder)) != 0;
    std::vector<int> nearF;
    int iterN = 0;
    std::vector<int> heldPos;
    for (int si = 0; si < ns && si < 8; si++) if (siteHold[si] > o.round && valid(o.sites[si].pos)) heldPos.push_back(o.sites[si].pos);
    auto stallCheck = [&](int uid, int tid, int thp) {
        auto& am = atkMem[uid];
        if (am[0] == tid && thp >= am[1]) am[2]++; else am[2] = 0;
        am[0] = tid; am[1] = thp;
        if (am[2] >= 12) am[2] = 0;
        return am[2] >= 4;
    };
    for (auto& pl : plans) {
        if ((++iterN & 7) == 0 && o.round > 1 && usSince() > 5000) break;
        const Unit& u = o.units[pl.ui];
        const int k = u.kind;
        int rng = ranges[k];
        if (powder && (k == Archer || k == Rider || k == Gunner)) rng++;
        const int pw = combatPower(k, o.mask);
        auto tscore = [&](int fi) {
            const Unit& e = o.units[fi];
            int dmg = counterDamage(k, e.kind, pw);
            if ((k == Archer || k == Rider) && e.kind == Shield) dmg /= 2;
            int rem = e.hp - pendDmg[fi];
            if (rem <= 0) return -100000 + dmg;
            if (dmg >= rem) return 50000 + rem;
            return dmg * 50 - rem;
        };
        int bestT = -1, bestS = -10000000, nearE = -1, nearD = 99;
        nearF.clear();
        for (int fi : foes) {
            const Unit& e = o.units[fi];
            int d = distance(u.pos, e.pos);
            if (d < nearD) { nearD = d; nearE = fi; }
            if (d <= 3) nearF.push_back(fi);
            if (rng > 0 && d <= rng && (k != Trebuchet || d >= 4)) {
                int s = tscore(fi);
                if (s > bestS) { bestS = s; bestT = fi; }
            }
        }
        if (k == Scout && nearE >= 0 && nearD <= 4) {
            int nf = 0; bool danger = false;
            for (int fi : foes) if (distance(u.pos, o.units[fi].pos) <= 4) {
                nf++;
                if (o.units[fi].kind != Scout && o.units[fi].kind != Medic) danger = true;
            }
            if (danger || nf >= 2) { stepField(o, c, u, fh, true); continue; }
        }
        if (k == Medic) {
            if (nearE >= 0 && nearD <= 2) { stepField(o, c, u, fh, true); continue; }
            bool healable = false; int bestF = -1, bestFd = 99;
            for (int j : mine) {
                if (j == pl.ui) continue;
                const Unit& f = o.units[j];
                if (f.hp >= veteranStat(f.kind, health[f.kind], o.mask)) continue;
                int d2 = distance(u.pos, f.pos);
                if (d2 <= 2) { healable = true; break; }
                if (d2 < bestFd) { bestFd = d2; bestF = j; }
            }
            if (healable) continue;
            if (bestF >= 0 && bestFd <= 8) { if (stepToward(c, u, o.units[bestF].pos)) continue; }
            const auto& dm = field(pl.goal);
            int dgm = dm[u.pos];
            if (dgm < FARD && dgm > 2 && dgm >= ref + 1) stepField(o, c, u, dm, u.stationary >= 2);
            continue;
        }
        if (pl.role == 1 && nearE >= 0 && nearD <= 6) {
            int es = 0, fs = 0;
            for (int fi : foes) if (distance(u.pos, o.units[fi].pos) <= 6) es += prices[o.units[fi].kind];
            for (int j : mine) if (distance(u.pos, o.units[j].pos) <= 5) fs += prices[o.units[j].kind];
            if (es > fs * 2 + 20) { stepField(o, c, u, fh, true); continue; }
        }
        bool retreating = false;
        if (pl.role == 0 && !attackMode) for (int hp : heldPos) if (hp != pl.goal && distance(u.pos, hp) <= 11) { retreating = true; break; }
        if (retreating) {
            const auto& dr = field(pl.goal);
            if (dr[u.pos] < FARD && dr[u.pos] > 1 && stepField(o, c, u, dr, true)) continue;
        }
        if (bestT >= 0) {
            if (rng <= 1 || !stallCheck(u.id, o.units[bestT].id, o.units[bestT].hp)) {
                c.attack(u.id, o.units[bestT].id);
                pendDmg[bestT] += counterDamage(k, o.units[bestT].kind, pw);
                continue;
            }
        }
        if (k == Knight && !nearF.empty()) {
            int b1 = -1, b2 = -1, bt = -1, bsc = -10000000;
            for (int n1 : neighbors(u.pos)) {
                if (!freeCell(n1) || !plain(o.tiles[n1])) continue;
                for (int fi : nearF) if (distance(n1, o.units[fi].pos) == 1) {
                    int s = tscore(fi) + 10;
                    if (s > bsc) { bsc = s; b1 = n1; b2 = -1; bt = fi; }
                }
                for (int n2 : neighbors(n1)) {
                    if (n2 == u.pos || !freeCell(n2) || !plain(o.tiles[n2])) continue;
                    for (int fi : nearF) if (distance(n2, o.units[fi].pos) == 1) {
                        int s = tscore(fi);
                        if (s > bsc) { bsc = s; b1 = n1; b2 = n2; bt = fi; }
                    }
                }
            }
            if (bt >= 0) {
                c.step_attack(u.id, b1, o.units[bt].id, b2);
                vacated[u.pos] = true; claimedC[b1] = true;
                if (b2 >= 0) claimedC[b2] = true;
                pendDmg[bt] += counterDamage(k, o.units[bt].kind, pw);
                continue;
            }
        }
        const int aggro = pl.role == 1 ? 3 : (k == Knight ? 6 : 5);
        if (nearE >= 0 && nearD <= aggro) {
            if (stepToward(c, u, o.units[nearE].pos)) continue;
        }
        if (rng > 0) {
            int bestB = -1, bbs = -10000000;
            for (size_t bi = 0; bi < foeB.size(); bi++) {
                const Building* b = foeB[bi];
                int d = distance(u.pos, b->pos) - radius(b->kind);
                if (d > rng || (k == Trebuchet && d < 4)) continue;
                int pri = (b->kind == Tower || b->kind == Cannon || b->kind == Castle) ? 7 : b->kind == Base ? 6 : b->kind == Barracks ? 3 : b->kind == Wall ? 0 : 1;
                int s = pri * 10000 - b->hp;
                if (s > bbs) { bbs = s; bestB = (int)bi; }
            }
            if (bestB >= 0) {
                int bk = foeB[bestB]->kind;
                bool important = bk == Tower || bk == Cannon || bk == Castle || bk == Base || bk == Barracks;
                if ((important || (pl.role == 0 && attackMode)) && (rng <= 1 || !stallCheck(u.id, foeB[bestB]->id, foeB[bestB]->hp))) { c.attack(u.id, foeB[bestB]->id); continue; }
            }
        }
        const auto& d = field(pl.goal);
        int dg = d[u.pos];
        if (dg >= FARD) { stepToward(c, u, pl.goal); continue; }
        if (dg <= (pl.role == 1 ? 1 : 0)) continue;
        if (pl.role == 0 && dg < ref - 4 && dg > 2) continue;
        stepField(o, c, u, d, u.stationary >= 2 && dg > 2);
    }
    lastOrders = c.orders;
}
