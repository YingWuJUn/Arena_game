#include "arena_sdk.hpp"

// Economy (collectors, barracks, upgrades), shrine garrisons and a gather-then-push army.
// Movement uses breadth-first distance fields over the walkable grid.
namespace {

using arena::Building;
using arena::Commands;
using arena::CommandIssue;
using arena::Obs;
using arena::Ore;
using arena::Problem;
using arena::Unit;

constexpr int NC = 2500;
constexpr int INF = 1 << 28;

// ---- state kept across rounds (one process per game) ----
int g_mode = 0;                 // 0 = gather at home, 1 = push the enemy base
int g_enemy = -1;               // team index of the base being pushed
int g_badUntil[NC];             // build sites skipped while round < value
struct SentBuild { int order; int pos; };
std::vector<SentBuild> g_sent;  // build orders sent last turn
struct Post { int id; int site; };          // a fighter posted at a shrine
std::vector<Post> g_posts;
std::vector<std::vector<int>> g_siteField;  // BFS distance field around each shrine
int g_capTarget = -1;                       // site index of the capture target, -1 when none
bool g_ffa = false;                         // more than two teams alive: defend at home, never push
int g_castleFail = -1000;                   // round of the last castle attempt that found no site

// ---- per-turn grid ----
bool g_pass[NC];                // walkable: terrain, buildings, live bases
bool g_occ[NC];                 // occupied by any unit
bool g_claim[NC];               // already used as a destination this turn
int g_fieldPush[NC];            // BFS distance to the enemy base ring
int g_fieldRally[NC];           // BFS distance to the rally cell

inline int hd(int a, int b) { return arena::distance(a, b); }
inline bool inMap(int p) { return p >= 0 && p < NC; }
inline char tileOf(const Obs& o, int p) {
    return (inMap(p) && p < static_cast<int>(o.tiles.size())) ? o.tiles[p] : '#';
}
inline bool isLand(const Obs& o, int p) {
    const char t = tileOf(o, p);
    return t == '.' || t == '^';
}
inline bool isCombat(int k) {
    return k >= arena::Spear && k <= arena::Trebuchet && k != arena::Medic;
}
inline bool freeCell(int p) { return inMap(p) && g_pass[p] && !g_occ[p] && !g_claim[p]; }

int countKind(const Obs& ob, int kind, bool doneOnly) {
    int n = 0;
    for (const Building& b : ob.buildings)
        if (b.team == ob.me && b.kind == kind && b.hp > 0 && (!doneOnly || b.left == 0)) ++n;
    return n;
}

void blockCell(int p) {
    if (inMap(p)) g_pass[p] = false;
}

void blockFootprint(int p, int r) {
    blockCell(p);
    if (r > 0)
        for (int n : arena::neighbors(p)) blockCell(n);
}

void buildGrid(const Obs& o) {
    for (int p = 0; p < NC; ++p) {
        g_pass[p] = arena::walkableTerrain(tileOf(o, p));
        g_occ[p] = false;
        g_claim[p] = false;
    }
    for (const Building& b : o.buildings) {
        if (b.hp <= 0) continue;
        if (b.team == o.me && b.kind == arena::Wall && b.left == 0) continue;
        blockFootprint(b.pos, arena::radius(b.kind));
    }
    const int nb = static_cast<int>(std::min(o.bases.size(), o.alive.size()));
    for (int i = 0; i < nb; ++i)
        if (o.alive[i]) blockFootprint(o.bases[i], 1);
    for (const Unit& u : o.units)
        if (inMap(u.pos)) g_occ[u.pos] = true;
}

void bfs(int* dist, const std::vector<int>& src) {
    std::vector<int> q;
    q.reserve(NC);
    for (int p = 0; p < NC; ++p) dist[p] = -1;
    for (int s : src)
        if (inMap(s) && g_pass[s] && dist[s] < 0) {
            dist[s] = 0;
            q.push_back(s);
        }
    for (int h = 0; h < static_cast<int>(q.size()); ++h) {
        const int u = q[h];
        for (int v : arena::neighbors(u))
            if (inMap(v) && g_pass[v] && dist[v] < 0) {
                dist[v] = dist[u] + 1;
                q.push_back(v);
            }
    }
}

// Chooses one step (or two when twoSteps) that strictly lowers score(); lower is closer.
template <class Score>
int pickSteps(int from, bool twoSteps, int& n1, int& n2, Score score) {
    n1 = -1;
    n2 = -1;
    const int cur = score(from);
    if (cur <= 0) return 0;
    int best = -1, bestS = cur;
    for (int v : arena::neighbors(from)) {
        if (!freeCell(v)) continue;
        const int s = score(v);
        if (s < bestS) {
            bestS = s;
            best = v;
        }
    }
    if (best < 0) return 0;
    n1 = best;
    g_claim[n1] = true;
    if (!twoSteps) return 1;
    int best2 = -1, bestS2 = bestS;
    for (int v : arena::neighbors(n1)) {
        if (!freeCell(v)) continue;
        const int s = score(v);
        if (s < bestS2) {
            bestS2 = s;
            best2 = v;
        }
    }
    if (best2 < 0) return 1;
    n2 = best2;
    g_claim[n2] = true;
    return 2;
}

void computeFields(int myC, int enC) {
    // Push field: ring two hexes around the enemy base centre (three if that ring is empty).
    std::vector<int> ring;
    for (int p = 0; p < NC; ++p)
        if (g_pass[p] && hd(p, enC) == 2) ring.push_back(p);
    if (ring.empty())
        for (int p = 0; p < NC; ++p)
            if (g_pass[p] && hd(p, enC) == 3) ring.push_back(p);
    bfs(g_fieldPush, ring);

    // Rally cell: three or four hexes from home, on the side facing the enemy.
    int rally = -1, best = INF;
    for (int p = 0; p < NC; ++p) {
        if (!g_pass[p]) continue;
        const int d = hd(p, myC);
        if (d < 3 || d > 4) continue;
        const int s = hd(p, enC) * 8 + d;
        if (s < best) {
            best = s;
            rally = p;
        }
    }
    if (rally < 0) rally = myC;
    bfs(g_fieldRally, std::vector<int>{rally});
}

int pickEnemy(const Obs& o) {
    const int n = static_cast<int>(std::min(o.bases.size(), o.alive.size()));
    if (g_enemy >= 0 && g_enemy < n && g_enemy != o.me && o.alive[g_enemy]) return g_enemy;
    int best = -1, bd = INF;
    for (int i = 0; i < n; ++i) {
        if (i == o.me || !o.alive[i]) continue;
        const int d = hd(o.bases[o.me], o.bases[i]);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

// ---- economy and production (on a planning copy of the observation) ----
bool issueBuild(Obs& ob, Commands& c, int kind, int pos, int ore) {
    if (!ob.can_build(kind, pos, ore)) return false;
    g_sent.push_back(SentBuild{static_cast<int>(c.orders.size()), pos});
    c.build(kind, pos, ore);
    ob.money -= arena::prices[kind];
    ob.buildings.push_back(Building{-1, ob.me, pos, kind, 1, 1, 0, ore, 0});
    return true;
}

bool tryCollector(Obs& ob, Commands& c) {
    if (ob.money < arena::prices[arena::Collector] || ob.bases.empty()) return false;
    const int my = ob.bases[ob.me];
    struct Cand { int key; int ore; };
    std::vector<Cand> cands;
    for (const Ore& r : ob.ores) {
        if (r.left == 0 || r.owner >= 0 || !inMap(r.pos)) continue;
        if (g_badUntil[r.pos] > ob.round) continue;
        const int d = hd(r.pos, my);
        if (d > 40) continue;
        int key = d * 2;
        if (tileOf(ob, r.pos) == '*') key -= 3;  // rich ore yields more
        if (r.owner == -2) key += 4;             // ownership unknown: try it last
        cands.push_back(Cand{key, r.pos});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.key < b.key; });
    for (const Cand& cd : cands) {
        for (int p : arena::neighbors(cd.ore)) {
            if (!issueBuild(ob, c, arena::Collector, p, cd.ore)) continue;
            for (Ore& r : ob.ores)
                if (r.pos == cd.ore) r.owner = ob.me;
            return true;
        }
    }
    return false;
}

bool tryBuildNear(Obs& ob, Commands& c, int kind, int maxD = 9) {
    if (ob.money < arena::prices[kind] || ob.bases.empty()) return false;
    const int my = ob.bases[ob.me];
    const int en = g_enemy >= 0 ? ob.bases[g_enemy] : my;
    struct Cand { int key; int pos; };
    std::vector<Cand> cands;
    for (int p = 0; p < NC; ++p) {
        const int d = hd(p, my);
        if (d < 3 || d > maxD || !isLand(ob, p) || g_badUntil[p] > ob.round) continue;
        cands.push_back(Cand{d * 10 - hd(p, en), p});  // close to home, far from the enemy
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.key < b.key; });
    for (const Cand& cd : cands)
        if (issueBuild(ob, c, kind, cd.pos, -1)) return true;
    return false;
}

// Watch tower on the enemy-facing side of home (towers shoot soldiers only).
bool tryTower(Obs& ob, Commands& c) {
    if (ob.money < arena::prices[arena::Tower] || ob.bases.empty()) return false;
    const int my = ob.bases[ob.me];
    const int en = g_enemy >= 0 ? ob.bases[g_enemy] : my;
    struct Cand { int key; int pos; };
    std::vector<Cand> cands;
    for (int p = 0; p < NC; ++p) {
        const int d = hd(p, my);
        if (d < 3 || d > 6 || !isLand(ob, p) || g_badUntil[p] > ob.round) continue;
        cands.push_back(Cand{hd(p, en), p});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.key < b.key; });
    for (const Cand& cd : cands)
        if (issueBuild(ob, c, arena::Tower, cd.pos, -1)) return true;
    return false;
}

// Beacons are cheap extenders: when no collector site is in reach, put one within four hexes of
// the nearest free ore that a completed building can reach, so collectors can follow.
bool tryBeacon(Obs& ob, Commands& c) {
    if (ob.money < arena::prices[arena::Beacon] || ob.bases.empty()) return false;
    if (countKind(ob, arena::Beacon, false) >= 6) return false;
    if (countKind(ob, arena::Beacon, false) > countKind(ob, arena::Beacon, true)) return false;
    const int my = ob.bases[ob.me];
    struct Cand { int key; int ore; };
    std::vector<Cand> ores;
    for (const Ore& r : ob.ores) {
        if (r.left == 0 || r.owner >= 0 || !inMap(r.pos)) continue;
        const int d = hd(r.pos, my);
        if (d > 40) continue;
        ores.push_back(Cand{d, r.pos});
    }
    std::sort(ores.begin(), ores.end(), [](const Cand& a, const Cand& b) { return a.key < b.key; });
    int tried = 0;
    for (const Cand& oc : ores) {
        if (++tried > 8) break;
        struct Spot { int key; int pos; };
        std::vector<Spot> spots;
        for (int p = 0; p < NC; ++p) {
            const int d = hd(p, oc.ore);
            if (d < 2 || d > 4 || !isLand(ob, p) || g_badUntil[p] > ob.round) continue;
            spots.push_back(Spot{d * 100 + hd(p, my), p});
        }
        std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.key < b.key; });
        for (const Spot& sp : spots)
            if (issueBuild(ob, c, arena::Beacon, sp.pos, -1)) return true;
    }
    return false;
}

void planEconomy(Obs& ob, Commands& c) {
    if (countKind(ob, arena::Collector, false) < 2) tryCollector(ob, c);
    if (countKind(ob, arena::Barracks, false) < 1) tryBuildNear(ob, c, arena::Barracks);
    if (countKind(ob, arena::Collector, false) < 4) tryCollector(ob, c);
    if (ob.age <= 1 && ob.upgrade == 0 && ob.money >= 280) {
        c.upgrade();
        ob.money -= 280;
        ob.upgrade = 1;
    }
    // Production throughput: one more barracks every 25 rounds, up to four (age 1) or six, one at a time.
    const int wantBar = std::min(ob.age <= 1 ? 4 : (ob.age == 2 ? 6 : 8), 1 + ob.round / 25);
    const int pendBar = countKind(ob, arena::Barracks, false) - countKind(ob, arena::Barracks, true);
    if (countKind(ob, arena::Barracks, false) < wantBar && pendBar < 1) {
        if (!tryBuildNear(ob, c, arena::Barracks, 9)) tryBuildNear(ob, c, arena::Barracks, 13);
    }
    if (countKind(ob, arena::Collector, false) < 12 && ob.money >= 70) {
        if (!tryCollector(ob, c)) tryBeacon(ob, c);
    }
    const int pendCastle = countKind(ob, arena::Castle, false) - countKind(ob, arena::Castle, true);
    // A castle also gates the Hegemon upgrade, so look further out when the ground near home is full.
    if (ob.age >= 2 && ob.cap < (ob.age >= 3 ? 110 : 75) && pendCastle < 1 && countKind(ob, arena::Castle, false) < 2 &&
        (countKind(ob, arena::Collector, false) >= 3 || ob.money >= 600) && ob.money >= 300) {
        const bool placed = tryBuildNear(ob, c, arena::Castle, 9) || tryBuildNear(ob, c, arena::Castle, 13);
        if (!placed) g_castleFail = ob.round;
    }
    const int wantTowers = ob.money >= 800 ? 4 : 2;
    if (ob.round > 40 && countKind(ob, arena::Tower, false) < wantTowers && ob.money >= 400) tryTower(ob, c);
    if (ob.age == 2 && ob.upgrade == 0 && countKind(ob, arena::Castle, true) > 0 && ob.money >= 520) {
        c.upgrade();
        ob.money -= 520;
        ob.upgrade = 1;
    }
}

// Hegemon age with money left after training: an Academy, then Veterans (combat stats) and Mining.
void planResearch(Obs& ob, Commands& c) {
    if (ob.age < 3 || ob.research >= 0 || ob.bases.empty()) return;
    if (countKind(ob, arena::Academy, false) == 0) {
        if (ob.money >= arena::prices[arena::Academy] + 100) {
            if (!tryBuildNear(ob, c, arena::Academy, 9)) tryBuildNear(ob, c, arena::Academy, 13);
        }
        return;
    }
    if (countKind(ob, arena::Academy, true) == 0) return;  // still under construction
    const int techs[2] = {arena::Veterans, arena::Mining};
    for (int t : techs) {
        if (ob.mask & (1 << t)) continue;
        const int price = arena::tech_price(t);
        if (price < 0 || ob.money < price) return;  // save up for it
        c.research(t);
        ob.money -= price;
        ob.research = t;
        return;
    }
}

void planTraining(Obs& ob, Commands& c, int reserve) {
    int cnt[32] = {};
    for (const Unit& u : ob.units)
        if (u.team == ob.me && u.kind >= 0 && u.kind < 32) ++cnt[u.kind];
    // Visible enemy combat units by kind: the mix leans toward the kinds that beat them.
    int ec[32] = {};
    int etot = 0;
    for (const Unit& u : ob.units)
        if (u.team != ob.me && u.kind >= 0 && u.kind < 32 && isCombat(u.kind)) {
            ++ec[u.kind];
            ++etot;
        }

    struct Opt { int kind; int w; };
    Opt opts[6] = {};
    int n = 0;
    // Knights give the most combat value per coin, so the King-age mix is Knight-heavy.
    if (ob.age <= 1) {
        opts[n++] = Opt{arena::Spear, 3};
        opts[n++] = Opt{arena::Shield, 2};
        opts[n++] = Opt{arena::Archer, 1};
        opts[n++] = Opt{arena::Medic, 1};
    } else {
        opts[n++] = Opt{arena::Knight, 4};
        opts[n++] = Opt{arena::Archer, 2};
        opts[n++] = Opt{arena::Shield, 4};
        opts[n++] = Opt{arena::Spear, 1};
        opts[n++] = Opt{arena::Medic, 2};
    }

    for (size_t i = 0; i < ob.buildings.size(); ++i) {
        Building& b = ob.buildings[i];
        if (b.team != ob.me || b.hp <= 0 || b.left != 0) continue;
        if (b.kind != arena::Barracks && b.kind != arena::Castle) continue;
        while (b.queue < 2) {
            int bestK = -1, bestS = INF;
            for (int j = 0; j < n; ++j) {
                const int k = opts[j].kind;
                if (!ob.unlocked(k)) continue;
                if (ob.pop + arena::weight(k) > ob.cap) continue;
                int beat = 0;  // visible enemy units this kind beats
                for (int e = 0; e < 32; ++e)
                    if (ec[e] > 0 && arena::counterDamage(k, e, 10) > 10) beat += ec[e];
                const int s = (cnt[k] + 1) * 100 * (etot + 1) / (opts[j].w * (etot + 1 + 3 * beat));
                if (s < bestS) {
                    bestS = s;
                    bestK = k;
                }
            }
            // Save up for the preferred unit rather than spending on a cheaper one.
            if (bestK < 0 || ob.money - reserve < arena::prices[bestK]) break;
            c.train(b.id, bestK);
            ob.money -= arena::prices[bestK];
            ob.pop += arena::weight(bestK);
            ++cnt[bestK];
            ++b.queue;
        }
    }
}

// ---- shrine duty ----
// Every shrine we hold keeps a garrison of two fighters, filled first. One capture target (the
// nearest shrine we do not hold) gets a squad of six. Posts are sticky until the fighter dies.
int siteOf(int id) {
    for (const Post& p : g_posts)
        if (p.id == id) return p.site;
    return -1;
}

void planShrine(const Obs& o) {
    const int ns = static_cast<int>(o.sites.size());
    int army = 0;
    for (const Unit& u : o.units)
        if (u.team == o.me && u.hp > 0 && isCombat(u.kind)) ++army;
    if (army < 6 || ns == 0) {
        g_posts.clear();
        g_capTarget = -1;
        return;
    }

    // Drop posts whose fighter died.
    std::vector<Post> live;
    for (const Post& p : g_posts)
        for (const Unit& u : o.units)
            if (u.id == p.id && u.team == o.me && u.hp > 0) {
                live.push_back(p);
                break;
            }
    g_posts.swap(live);

    // Capture target: keep it while we do not hold it, else take the nearest shrine we do not hold.
    const int myC = o.bases[o.me];
    if (g_capTarget < 0 || g_capTarget >= ns || o.sites[g_capTarget].owner == o.me) {
        g_capTarget = -1;
        int bd = INF;
        for (int i = 0; i < ns; ++i) {
            if (o.sites[i].owner == o.me) continue;
            const int d = hd(o.sites[i].pos, myC);
            if (d < bd) {
                bd = d;
                g_capTarget = i;
            }
        }
    }

    // Distance field around every shrine: cells beside either anchor (wider if none are open).
    g_siteField.resize(ns);
    for (int i = 0; i < ns; ++i) {
        const arena::Site& s = o.sites[i];
        std::vector<int> src;
        for (int r = 1; r <= 3 && src.empty(); ++r)
            for (int p = 0; p < NC; ++p)
                if (g_pass[p] && (hd(p, s.pos) <= r || (s.second >= 0 && hd(p, s.second) <= r)))
                    src.push_back(p);
        g_siteField[i].assign(NC, -1);
        bfs(g_siteField[i].data(), src);
    }

    // Fighters each post needs: two per shrine we hold, six for the capture target.
    std::vector<int> need(ns, 0);
    for (int i = 0; i < ns; ++i)
        if (o.sites[i].owner == o.me) need[i] = 2;
    if (g_capTarget >= 0) need[g_capTarget] = 6;

    // Release posts that are no longer needed or are over-filled.
    std::vector<int> kept(ns, 0);
    std::vector<Post> keep;
    for (const Post& p : g_posts)
        if (p.site >= 0 && p.site < ns && kept[p.site] < need[p.site]) {
            keep.push_back(p);
            ++kept[p.site];
        }
    g_posts.swap(keep);

    // Fill open posts with the nearest free fighters: garrisons first, then the capture squad.
    std::vector<int> order;
    for (int i = 0; i < ns; ++i)
        if (i != g_capTarget && need[i] > 0) order.push_back(i);
    if (g_capTarget >= 0) order.push_back(g_capTarget);
    for (int s : order) {
        const int sp = o.sites[s].pos;
        for (int open = need[s] - kept[s]; open > 0; --open) {
            int bestId = -1, bd = INF;
            for (const Unit& u : o.units) {
                if (u.team != o.me || u.hp <= 0 || !isCombat(u.kind) || siteOf(u.id) >= 0) continue;
                const int d = hd(u.pos, sp);
                if (d < bd) {
                    bd = d;
                    bestId = u.id;
                }
            }
            if (bestId < 0) break;
            g_posts.push_back(Post{bestId, s});
        }
    }
}

// ---- units ----
void emitStep(Commands& c, int id, int n1, int n2) {
    if (n2 >= 0) c.step(id, n1, n2);
    else c.step(id, n1);
}

// Knight: one or two steps onto a cell beside the target, then melee (no swamp or forest).
bool tryCharge(const Obs& o, Commands& c, const Unit& u, const Unit& e) {
    auto chargeOk = [&](int p) {
        const char t = tileOf(o, p);
        return t != '~' && t != 'T' && freeCell(p);
    };
    for (int v : arena::neighbors(u.pos)) {
        if (!chargeOk(v) || hd(v, e.pos) != 1) continue;
        g_claim[v] = true;
        c.step_attack(u.id, v, e.id);
        return true;
    }
    for (int v : arena::neighbors(u.pos)) {
        if (!chargeOk(v)) continue;
        for (int w : arena::neighbors(v)) {
            if (w == u.pos || !chargeOk(w) || hd(w, e.pos) != 1) continue;
            g_claim[v] = true;
            g_claim[w] = true;
            c.step_attack(u.id, v, e.id, w);
            return true;
        }
    }
    return false;
}

void orderFighter(const Obs& o, Commands& c, const Unit& u, const int* field) {
    const int R = arena::ranges[u.kind];
    const bool twoSteps = arena::fast(u.kind);

    const Unit* ne = nullptr;  // nearest visible enemy unit
    int nd = INF;
    for (const Unit& e : o.units) {
        if (e.team == o.me || e.hp <= 0) continue;
        const int d = hd(u.pos, e.pos);
        if (d < nd) {
            nd = d;
            ne = &e;
        }
    }

    // 1) fire without moving: weakest enemy unit in reach first
    const Unit* tu = nullptr;
    for (const Unit& e : o.units) {
        if (e.team == o.me || e.hp <= 0 || hd(u.pos, e.pos) > R) continue;
        if (!tu || e.hp < tu->hp) tu = &e;
    }
    if (tu) {
        c.attack(u.id, tu->id);
        return;
    }

    // 2) then an enemy building in reach (walls ignored)
    const Building* tb = nullptr;
    for (const Building& b : o.buildings) {
        if (b.team == o.me || b.hp <= 0 || b.kind == arena::Wall) continue;
        if (hd(u.pos, b.pos) - arena::radius(b.kind) > R) continue;
        if (!tb || b.hp < tb->hp) tb = &b;
    }
    if (tb) {
        c.attack(u.id, tb->id);
        return;
    }

    // 3) move-and-fire
    if (ne && u.kind == arena::Knight && nd <= 3 && tryCharge(o, c, u, *ne)) return;
    if (ne && u.kind == arena::Rider && nd <= R + 1) {
        for (int v : arena::neighbors(u.pos)) {
            if (!freeCell(v) || hd(v, ne->pos) > R) continue;
            g_claim[v] = true;
            c.step_attack(u.id, v, ne->id);
            return;
        }
    }

    // 4) chase enemies close by (fast units may take two steps), else march along the field one step
    int n1 = -1, n2 = -1;
    if (ne && nd <= (g_mode == 1 ? 6 : 4)) {
        const int tp = ne->pos;
        if (pickSteps(u.pos, twoSteps, n1, n2, [tp](int p) { return hd(p, tp); }) > 0) {
            emitStep(c, u.id, n1, n2);
            return;
        }
    }
    if (pickSteps(u.pos, false, n1, n2, [field](int p) { return field[p] < 0 ? INF : field[p]; }) > 0)
        emitStep(c, u.id, n1, n2);
    // otherwise no order: the unit holds and fires at whatever comes into range
}

void orderMedic(const Obs& o, Commands& c, const Unit& m) {
    // Someone hurt within 2: stay put with no order so the medic heals.
    for (const Unit& f : o.units) {
        if (f.team != o.me || f.id == m.id || f.hp <= 0) continue;
        if (f.hp < arena::health[f.kind] && hd(f.pos, m.pos) <= 2) return;
    }
    // Otherwise trail the nearest fighter that is more than 2 hexes away.
    const Unit* tgt = nullptr;
    int bd = INF;
    for (const Unit& f : o.units) {
        if (f.team != o.me || f.hp <= 0 || !isCombat(f.kind)) continue;
        const int d = hd(m.pos, f.pos);
        if (d > 2 && d < bd) {
            bd = d;
            tgt = &f;
        }
    }
    if (!tgt) return;
    const int tp = tgt->pos;
    int n1 = -1, n2 = -1;
    if (pickSteps(m.pos, false, n1, n2, [tp](int p) { return hd(p, tp); }) > 0) c.step(m.id, n1);
}

void orderUnits(const Obs& o, Commands& c) {
    int army = 0;
    for (const Unit& u : o.units)
        if (u.team == o.me && isCombat(u.kind)) ++army;
    // With a real army, fighters without a post contest the capture target as well.
    const bool duty = !g_ffa && army >= 16 && g_capTarget >= 0;
    if (!g_ffa && g_mode == 0 && army >= 26) g_mode = 1;
    else if (g_mode == 1 && (army <= 10 || g_ffa)) g_mode = 0;

    for (const Unit& u : o.units) {
        if (u.team != o.me || u.hp <= 0) continue;
        if (u.kind == arena::Medic) {
            orderMedic(o, c, u);
        } else if (isCombat(u.kind)) {
            const int s = siteOf(u.id);
            const int* field = g_fieldRally;
            if (s >= 0)
                field = g_siteField[s].data();
            else if (g_mode == 1)
                field = g_fieldPush;
            else if (duty)
                field = g_siteField[g_capTarget].data();
            orderFighter(o, c, u, field);
        }
    }
}

}  // namespace

void act(const arena::Obs& o, arena::Commands& c) {
    // Sites the engine refused last turn are skipped for a while.
    for (const CommandIssue& is : o.issues) {
        if (is.reason != Problem::BadSite && is.reason != Problem::DuplicateBuild &&
            is.reason != Problem::Conflict)
            continue;
        for (const SentBuild& s : g_sent)
            if (s.order == is.index && inMap(s.pos)) g_badUntil[s.pos] = o.round + 30;
    }
    g_sent.clear();

    if (o.me < 0 || o.me >= static_cast<int>(o.bases.size())) return;
    g_enemy = pickEnemy(o);
    if (g_enemy < 0) return;
    int aliveTeams = 0;
    for (size_t i = 0; i < o.alive.size(); ++i)
        if (o.alive[i]) ++aliveTeams;
    g_ffa = aliveTeams > 2;

    buildGrid(o);
    const int myC = o.bases[o.me];
    const int enC = o.bases[g_enemy];
    computeFields(myC, enC);

    bool enemyNear = false;
    for (const Unit& e : o.units)
        if (e.team != o.me && hd(e.pos, myC) <= 12) {
            enemyNear = true;
            break;
        }

    Obs ob = o;
    planEconomy(ob, c);
    int reserve = 0;
    // Save for the King upgrade once a small army exists; under threat keep training unless the army is decent.
    if (ob.age <= 1 && ob.pop >= 10 && (!enemyNear || ob.pop >= 16) && countKind(ob, arena::Barracks, true) >= 1)
        reserve = 280;
    else if (ob.age == 2 && ob.upgrade == 0 && ob.pop >= 30) {
        // Castle first (it gates Hegemon), then keep the Hegemon price. A castle with no site pauses saving.
        const bool castleUp = countKind(ob, arena::Castle, true) > 0;
        const bool castlePending = countKind(ob, arena::Castle, false) > countKind(ob, arena::Castle, true);
        if (castleUp)
            reserve = 520;
        else if (!castlePending && ob.round - g_castleFail > 40 && countKind(ob, arena::Collector, false) >= 3)
            reserve = 260;
    }
    planTraining(ob, c, reserve);
    planResearch(ob, c);
    planShrine(o);
    orderUnits(o, c);
    c.think(g_mode ? "push" : "gather");
}
