#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace arena;

constexpr int MAP_N = 2500;
constexpr int INF = 100000000;

struct EnemyBldgMem {
    int id = -1;
    int team = -1;
    int pos = -1;
    int kind = -1;
    int hp = 0;
    int round_seen = 0;
};

struct BuildOrderRec {
    int order_idx = -1;
    int pos = -1;
    int ore = -1;
};

struct State {
    int last_round = 0;
    std::array<int, MAP_N> last_vis_round{};
    std::array<int, MAP_N> bad_build_until{};
    std::array<int, MAP_N> bad_ore_until{};
    std::vector<BuildOrderRec> last_build_orders;
    std::vector<EnemyBldgMem> enemy_bldgs;

    void reset() {
        last_round = 0;
        last_vis_round.fill(0);
        bad_build_until.fill(0);
        bad_ore_until.fill(0);
        last_build_orders.clear();
        enemy_bldgs.clear();
    }
};

State G;

int eff_range(int kind, int mask) {
    if (kind < 0 || kind > Cannon) return 0;
    int r = ranges[kind];
    if ((mask & (1 << Powder)) &&
        (kind == Archer || kind == Rider || kind == Gunner || kind == Tower || kind == Castle)) {
        r += 1;
    }
    if (kind == Base) return 5;
    return r;
}

int min_range(int kind) {
    return (kind == Trebuchet) ? 4 : 1;
}

bool is_ranged_unit(int kind) {
    return kind == Archer || kind == Ballista || kind == Rider || kind == Gunner || kind == Trebuchet;
}

bool is_normal_ranged(int kind) {
    return kind == Archer || kind == Rider || kind == Tower || kind == Castle || kind == Base;
}

bool is_mech(int kind) {
    return kind == Ballista || kind == Trebuchet;
}

bool is_high_bldg(int kind) {
    return kind == Tower || kind == Castle || kind == Beacon || kind == Cannon || kind == Base;
}

bool is_combat_unit(int kind) {
    return kind >= Spear && kind <= Trebuchet && kind != Medic;
}

bool slow_stop_tile(const Obs& o, int p, const std::array<uint8_t, MAP_N>& my_done_wall) {
    char t = o.tiles[p];
    return t == '~' || t == 'T' || my_done_wall[p] != 0;
}

int max_hp(int kind, int mask, int age = 1) {
    if (kind == Base) {
        if (age >= 3) return 3200;
        if (age == 2) return 2400;
        return 1800;
    }
    return veteranStat(kind, health[kind], mask);
}

int est_unit_vs_unit_dmg(const Obs& o, const Unit& att, int att_pos, const Unit& def) {
    int pwr = combatPower(att.kind, o.mask);
    if (pwr <= 0) return 0;
    int dmg = counterDamage(att.kind, def.kind, pwr);
    char at = o.tiles[att_pos];
    char dt = o.tiles[def.pos];
    if (at == '^' && dt != '^') {
        dmg = dmg * 5 / 4;
    }
    if (dt == 'T' && !is_mech(def.kind) && is_normal_ranged(att.kind)) {
        dmg = dmg * 4 / 5;
    }
    if (def.kind == Shield && is_normal_ranged(att.kind)) {
        dmg /= 2;
    }
    return std::max(1, dmg);
}

int est_unit_vs_bldg_dmg(const Obs& o, const Unit& att, int att_pos, const Building& b) {
    int dmg = 0;
    if (att.kind == Sapper) {
        dmg = veteranStat(Sapper, 54, o.mask);
    } else if (att.kind == Ballista) {
        dmg = veteranStat(Ballista, 84, o.mask);
        if (o.mask & (1 << Powder)) dmg = dmg * 6 / 5;
    } else if (att.kind == Trebuchet) {
        dmg = 210;
        if (o.mask & (1 << Powder)) dmg = dmg * 6 / 5;
    } else if (att.kind == Gunner) {
        dmg = (o.mask & (1 << Powder)) ? 45 : 37;
    } else if (att.kind == Archer || att.kind == Rider) {
        dmg = combatPower(att.kind, o.mask) / 2;
    } else {
        dmg = combatPower(att.kind, o.mask);
    }
    if (o.tiles[att_pos] == '^' && o.tiles[b.pos] != '^') {
        dmg = dmg * 5 / 4;
    }
    return std::max(1, dmg);
}

void cube_coords(int p, int& x, int& y, int& z) {
    x = axial(p);
    z = p / 50;
    y = -x - z;
}

int cube_to_pos(int x, int z) {
    if (z < 0 || z >= 50) return -1;
    int col = x + (z / 2);
    if (col < 0 || col >= 50) return -1;
    return z * 50 + col;
}

bool has_direct_los(const Obs& o, int from, int to, bool from_high_bldg = false) {
    int d = distance(from, to);
    if (d <= 1) return true;
    bool elevated = from_high_bldg || (o.tiles[from] == '^' || o.tiles[to] == '^');
    int x1, y1, z1, x2, y2, z2;
    cube_coords(from, x1, y1, z1);
    cube_coords(to, x2, y2, z2);
    for (int i = 1; i < d; ++i) {
        double t = double(i) / double(d);
        double fx = x1 + (x2 - x1) * t + 1e-6;
        double fy = y1 + (y2 - y1) * t + 1e-6;
        double fz = z1 + (z2 - z1) * t - 2e-6;
        int rx = int(std::round(fx));
        int ry = int(std::round(fy));
        int rz = int(std::round(fz));
        double dx = std::abs(rx - fx);
        double dy = std::abs(ry - fy);
        double dz = std::abs(rz - fz);
        if (dx > dy && dx > dz) rx = -ry - rz;
        else if (dy > dz) ry = -rx - rz;
        else rz = -rx - ry;
        int mid = cube_to_pos(rx, rz);
        if (!valid(mid)) continue;
        char mt = o.tiles[mid];
        if (mt == '#') return false;
        if (!elevated && (mt == 'T' || mt == '^')) return false;
    }
    return true;
}

bool can_unit_fire_now(const Unit& u) {
    if (u.kind == Medic || u.ready > 0) return false;
    if (u.kind == Ballista && u.stationary < 1) return false;
    if (u.kind == Trebuchet && u.stationary < 2) return false;
    return true;
}

void bfs_multi(const std::vector<int>& sources,
               const std::array<uint8_t, MAP_N>& walkable,
               std::array<int, MAP_N>& dist_out) {
    dist_out.fill(INF);
    static std::array<int, MAP_N> q;
    int head = 0, tail = 0;
    for (int s : sources) {
        if (valid(s) && dist_out[s] == INF) {
            dist_out[s] = 0;
            q[tail++] = s;
        }
    }
    while (head < tail) {
        int u = q[head++];
        int nd = dist_out[u] + 1;
        for (int v : neighbors(u)) {
            if (dist_out[v] == INF && walkable[v]) {
                dist_out[v] = nd;
                q[tail++] = v;
            }
        }
    }
}

void bfs_to_targets(const std::vector<int>& targets,
                    const std::array<uint8_t, MAP_N>& walkable,
                    std::array<int, MAP_N>& dist_out) {
    dist_out.fill(INF);
    static std::array<int, MAP_N> q;
    int head = 0, tail = 0;
    auto seed = [&](int p, int d) {
        if (valid(p) && walkable[p] && dist_out[p] > d) {
            dist_out[p] = d;
            q[tail++] = p;
        }
    };
    for (int t : targets) {
        if (!valid(t)) continue;
        if (walkable[t]) {
            seed(t, 0);
        } else {
            dist_out[t] = 0;
            for (int nb : neighbors(t)) {
                if (walkable[nb]) {
                    seed(nb, 1);
                } else {
                    for (int nb2 : neighbors(nb)) {
                        seed(nb2, 2);
                    }
                }
            }
        }
    }
    while (head < tail) {
        int u = q[head++];
        int nd = dist_out[u] + 1;
        for (int v : neighbors(u)) {
            if (walkable[v] && dist_out[v] > nd) {
                dist_out[v] = nd;
                q[tail++] = v;
            }
        }
    }
}

// Wall-breach-aware Dijkstra using small cyclic buckets (max step cost <= 10)
void dijkstra_breach(const std::vector<int>& targets,
                     const std::array<uint8_t, MAP_N>& step_cost,
                     std::array<int, MAP_N>& dist_out) {
    dist_out.fill(INF);
    constexpr int B = 16;
    static std::array<std::vector<int>, B> buckets;
    for (auto& b : buckets) b.clear();

    int count = 0;
    auto seed = [&](int p, int d) {
        if (valid(p) && step_cost[p] > 0 && dist_out[p] > d) {
            dist_out[p] = d;
            buckets[d % B].push_back(p);
            ++count;
        }
    };
    for (int t : targets) {
        if (!valid(t)) continue;
        if (step_cost[t] > 0) {
            seed(t, 0);
        } else {
            dist_out[t] = 0;
            for (int nb : neighbors(t)) {
                if (step_cost[nb] > 0) {
                    seed(nb, step_cost[nb]);
                } else {
                    for (int nb2 : neighbors(nb)) {
                        if (step_cost[nb2] > 0) {
                            seed(nb2, step_cost[nb2] + 1);
                        }
                    }
                }
            }
        }
    }

    int cur_d = 0;
    while (count > 0) {
        while (buckets[cur_d % B].empty()) {
            ++cur_d;
        }
        auto& active = buckets[cur_d % B];
        while (!active.empty()) {
            int u = active.back();
            active.pop_back();
            --count;
            if (dist_out[u] < cur_d) continue;
            for (int v : neighbors(u)) {
                int c = step_cost[v];
                if (c == 0) continue;
                int nd = cur_d + c;
                if (nd < dist_out[v]) {
                    dist_out[v] = nd;
                    buckets[nd % B].push_back(v);
                    ++count;
                }
            }
        }
        ++cur_d;
    }
}

struct PlannedBuild {
    int kind;
    int pos;
    int ore;
};

bool can_build_planned(const Obs& o, int kind, int pos, int ore, int avail_money,
                       const std::vector<PlannedBuild>& planned) {
    if (avail_money < prices[kind] || !valid(pos)) return false;
    if (G.bad_build_until[pos] > o.round) return false;
    if (kind == Collector && valid(ore) && G.bad_ore_until[ore] > o.round) return false;
    int r = radius(kind);
    for (const auto& m : G.enemy_bldgs) {
        int gap = distance(pos, m.pos) - r - radius(m.kind);
        if (gap <= (m.kind == Wall ? 3 : 9)) return false;
    }
    for (const auto& pb : planned) {
        int gap = distance(pos, pb.pos) - r - radius(pb.kind);
        if (gap <= int(r || radius(pb.kind))) return false;
        if (kind == Collector && ore == pb.ore) return false;
    }
    return o.can_build(kind, pos, ore);
}

} // namespace
namespace {

struct TurnCtx {
    const Obs& o;
    Commands& c;
    int my_base = -1;
    bool is_ffa = false;
    int avail_money = 0;
    std::vector<PlannedBuild> planned_builds;
    std::vector<BuildOrderRec> cur_build_orders;
    std::array<uint8_t, MAP_N> is_visible{};
    std::array<uint8_t, MAP_N> in_ext_range{};
    std::array<uint8_t, MAP_N> near_ore_r0{};
    std::array<uint8_t, MAP_N> near_ore_r1{};
    std::array<uint8_t, MAP_N> my_done_wall{};
    std::array<uint8_t, MAP_N> walkable{};
    std::array<uint8_t, MAP_N> breach_cost{};
    std::array<int, MAP_N> unit_threat{};
    std::array<int, MAP_N> fort_threat{};
    std::vector<const Unit*> my_units;
    std::vector<const Unit*> enemy_units;
    std::vector<const Building*> my_bldgs;
    std::vector<const Building*> vis_enemy_bldgs;

    TurnCtx(const Obs& obs, Commands& cmds) : o(obs), c(cmds) {}

    bool orders_full(int need = 1) const {
        return int(c.orders.size()) + need > 505;
    }

    bool do_build(int kind, int pos, int ore = -1) {
        if (orders_full(1)) return false;
        if (!can_build_planned(o, kind, pos, ore, avail_money, planned_builds)) return false;
        int ord_idx = int(c.orders.size());
        c.build(kind, pos, ore);
        avail_money -= prices[kind];
        planned_builds.push_back({kind, pos, ore});
        cur_build_orders.push_back({ord_idx, pos, ore});
        return true;
    }
};

void update_memory(TurnCtx& ctx) {
    const Obs& o = ctx.o;
    if (o.round <= 1 || o.round < G.last_round) {
        G.reset();
    }
    // Blacklist any build site rejected last turn due to hidden obstacle / simultaneous conflict
    if (o.round == G.last_round + 1) {
        for (const auto& iss : o.issues) {
            if (iss.reason == Problem::Conflict || iss.reason == Problem::BadSite || iss.reason == Problem::DuplicateBuild) {
                for (const auto& rec : G.last_build_orders) {
                    if (rec.order_idx == iss.index) {
                        if (valid(rec.pos)) G.bad_build_until[rec.pos] = o.round + 35;
                        if (valid(rec.ore)) G.bad_ore_until[rec.ore] = o.round + 35;
                    }
                }
            }
        }
    }
    G.last_build_orders.clear();
    G.last_round = o.round;

    ctx.is_visible.fill(0);
    for (int p : o.visible) {
        if (valid(p)) {
            ctx.is_visible[p] = 1;
            G.last_vis_round[p] = o.round;
        }
    }

    ctx.my_done_wall.fill(0);
    for (const auto& u : o.units) {
        if (u.team == o.me) ctx.my_units.push_back(&u);
        else ctx.enemy_units.push_back(&u);
    }
    for (const auto& b : o.buildings) {
        if (b.team == o.me) {
            ctx.my_bldgs.push_back(&b);
            if (b.kind == Base && !valid(ctx.my_base)) ctx.my_base = b.pos;
            if (b.kind == Wall && b.left == 0 && valid(b.pos)) {
                ctx.my_done_wall[b.pos] = 1;
            }
        } else {
            ctx.vis_enemy_bldgs.push_back(&b);
        }
    }

    std::vector<EnemyBldgMem> next_mem;
    next_mem.reserve(G.enemy_bldgs.size() + ctx.vis_enemy_bldgs.size());
    for (const auto& m : G.enemy_bldgs) {
        if (!valid(m.pos)) continue;
        if (m.team >= 0 && m.team < int(o.alive.size()) && !o.alive[m.team]) continue;
        if (ctx.is_visible[m.pos]) continue;
        next_mem.push_back(m);
    }
    for (const auto* b : ctx.vis_enemy_bldgs) {
        next_mem.push_back({b->id, b->team, b->pos, b->kind, b->hp, o.round});
    }
    G.enemy_bldgs.swap(next_mem);

    ctx.walkable.fill(0);
    ctx.breach_cost.fill(0);
    for (int p = 0; p < MAP_N; ++p) {
        if (o.walk(p)) {
            ctx.walkable[p] = 1;
            char t = o.tiles[p];
            ctx.breach_cost[p] = (t == '~' || t == 'T') ? 2 : 1;
        }
    }
    for (const auto& m : G.enemy_bldgs) {
        if (!ctx.is_visible[m.pos]) {
            int r = radius(m.kind);
            if (valid(m.pos)) {
                ctx.walkable[m.pos] = 0;
                ctx.breach_cost[m.pos] = 0;
            }
            if (r > 0) {
                for (int nb : neighbors(m.pos)) {
                    ctx.walkable[nb] = 0;
                    ctx.breach_cost[nb] = 0;
                }
            }
        }
        // Enemy walls can be breached if blocking a choke!
        if (m.kind == Wall && valid(m.pos) && walkableTerrain(o.tiles[m.pos])) {
            ctx.breach_cost[m.pos] = 9;
        }
    }

    ctx.unit_threat.fill(0);
    ctx.fort_threat.fill(0);
    for (const auto* eu : ctx.enemy_units) {
        int rng = eff_range(eu->kind, 0) + (fast(eu->kind) ? 2 : 1);
        int pwr = std::max(8, attackPower[eu->kind]);
        if (pwr <= 0) continue;
        for (int dy = -rng - 1; dy <= rng + 1; ++dy) {
            int y = (eu->pos / 50) + dy;
            if (y < 0 || y >= 50) continue;
            for (int dx = -rng - 1; dx <= rng + 1; ++dx) {
                int x = (eu->pos % 50) + dx;
                if (x < 0 || x >= 50) continue;
                int p = y * 50 + x;
                if (distance(eu->pos, p) <= rng) {
                    ctx.unit_threat[p] += pwr;
                }
            }
        }
    }

    // Known enemy fortifications + unseen alive enemy bases (after round 85 assume Age 2+ base self-defense!)
    for (const auto& m : G.enemy_bldgs) {
        int rng = eff_range(m.kind, (1 << Powder)); // conservative +1 range for enemy forts
        int pwr = (m.kind == Castle) ? 56 : (m.kind == Cannon ? 74 : (m.kind == Tower ? 20 : (m.kind == Base ? 20 : 0)));
        if (pwr <= 0 || rng <= 0) continue;
        int r = radius(m.kind);
        int max_d = rng + r;
        for (int dy = -max_d - 1; dy <= max_d + 1; ++dy) {
            int y = (m.pos / 50) + dy;
            if (y < 0 || y >= 50) continue;
            for (int dx = -max_d - 1; dx <= max_d + 1; ++dx) {
                int x = (m.pos % 50) + dx;
                if (x < 0 || x >= 50) continue;
                int p = y * 50 + x;
                if (distance(m.pos, p) - r <= rng) {
                    ctx.fort_threat[p] += pwr;
                }
            }
        }
    }
    if (o.round >= 85) {
        for (size_t t = 0; t < o.bases.size() && t < o.alive.size(); ++t) {
            if (int(t) == o.me || !o.alive[t]) continue;
            int bpos = o.bases[t];
            if (!valid(bpos) || ctx.is_visible[bpos]) continue;
            int max_d = 6;
            for (int dy = -max_d - 1; dy <= max_d + 1; ++dy) {
                int y = (bpos / 50) + dy;
                if (y < 0 || y >= 50) continue;
                for (int dx = -max_d - 1; dx <= max_d + 1; ++dx) {
                    int x = (bpos % 50) + dx;
                    if (x < 0 || x >= 50) continue;
                    int p = y * 50 + x;
                    if (distance(bpos, p) - 1 <= 5) {
                        ctx.fort_threat[p] += 20;
                    }
                }
            }
        }
    }
    // Precompute extension zone & ore proximity masks so find_best_build_tile is 500x faster!
    ctx.in_ext_range.fill(0);
    for (const auto* b : ctx.my_bldgs) {
        if (b->left == 0 && extends(b->kind)) {
            int max_d = 6 + radius(b->kind);
            for (int dy = -max_d - 1; dy <= max_d + 1; ++dy) {
                int y = (b->pos / 50) + dy;
                if (y < 0 || y >= 50) continue;
                for (int dx = -max_d - 1; dx <= max_d + 1; ++dx) {
                    int x = (b->pos % 50) + dx;
                    if (x < 0 || x >= 50) continue;
                    int p = y * 50 + x;
                    if (distance(b->pos, p) - radius(b->kind) <= 6) {
                        ctx.in_ext_range[p] = 1;
                    }
                }
            }
        }
    }
    ctx.near_ore_r0.fill(0);
    ctx.near_ore_r1.fill(0);
    for (const auto& ore : o.ores) {
        if (ore.left == 0) continue;
        for (int nb : neighbors(ore.pos)) {
            ctx.near_ore_r0[nb] = 1;
            ctx.near_ore_r1[nb] = 1;
            for (int nb2 : neighbors(nb)) {
                ctx.near_ore_r1[nb2] = 1;
            }
        }
    }
}

int find_best_build_tile(TurnCtx& ctx, int kind, int prefer_near, int second_near = -1, bool avoid_danger = true) {
    const Obs& o = ctx.o;
    if (ctx.avail_money < prices[kind] || !o.unlocked(kind)) return -1;
    int r = radius(kind);
    int best_p = -1;
    int best_score = -INF;
    for (int p = 0; p < MAP_N; ++p) {
        if (!ctx.in_ext_range[p]) continue;
        char t = o.tiles[p];
        if (t != '.' && t != '^') continue;
        int danger = ctx.unit_threat[p] + ctx.fort_threat[p];
        if (avoid_danger && danger > 15) continue;

        int score = -danger * 2;
        if (valid(prefer_near)) score -= distance(p, prefer_near) * 12;
        if (valid(second_near)) score -= distance(p, second_near) * 5;
        if ((kind == Tower || kind == Castle || kind == Cannon) && t == '^') {
            score += 40;
        }
        if (r == 1 && valid(ctx.my_base)) {
            int db = distance(p, ctx.my_base);
            if (db >= 4 && db <= 8) score += 10;
        }
        if (r == 1 ? ctx.near_ore_r1[p] : ctx.near_ore_r0[p]) {
            score -= 30;
        }
        // Only call the expensive can_build_planned check if score beats best_score!
        if (score <= best_score) continue;
        if (!can_build_planned(o, kind, p, -1, ctx.avail_money, ctx.planned_builds)) continue;
        best_score = score;
        best_p = p;
    }
    return best_p;
}

void run_economy_and_production(TurnCtx& ctx, bool emergency_defense) {
    const Obs& o = ctx.o;
    int n_barracks = 0, n_barracks_done = 0;
    int n_castle = 0, n_castle_done = 0;
    int n_collector = 0, n_collector_done = 0;
    int n_workshop = 0;
    int n_academy = 0, n_academy_done = 0, academy_min_left = 999;
    int n_beacon_building = 0;
    int n_tower = 0;

    for (const auto* b : ctx.my_bldgs) {
        if (b->kind == Barracks) { ++n_barracks; if (b->left == 0) ++n_barracks_done; }
        else if (b->kind == Castle) { ++n_castle; if (b->left == 0) ++n_castle_done; }
        else if (b->kind == Collector) { ++n_collector; if (b->left == 0) ++n_collector_done; }
        else if (b->kind == Workshop) { ++n_workshop; }
        else if (b->kind == Academy) {
            ++n_academy;
            academy_min_left = std::min(academy_min_left, b->left);
            if (b->left == 0) ++n_academy_done;
        }
        else if (b->kind == Beacon && b->left > 0) { ++n_beacon_building; }
        else if (b->kind == Tower || b->kind == Cannon) { ++n_tower; }
    }

    // Pre-count units & enemy threats for rush-proof reservations
    std::array<int, 11> my_cnt{};
    int my_combat_pwr = 0;
    for (const auto* u : ctx.my_units) {
        if (u->kind >= 0 && u->kind < 11) {
            my_cnt[u->kind]++;
            if (is_combat_unit(u->kind) && u->kind != Scout) my_combat_pwr += prices[u->kind];
        }
    }
    for (const auto* b : ctx.my_bldgs) {
        if ((b->kind == Barracks || b->kind == Castle) && b->training >= 0 && b->training < 11) {
            my_cnt[b->training]++;
            if (is_combat_unit(b->training) && b->training != Scout) my_combat_pwr += prices[b->training];
        }
    }

    std::array<int, 11> enemy_cnt{};
    int known_enemy_pwr = 0;
    for (const auto* u : ctx.enemy_units) {
        if (u->kind >= 0 && u->kind < 11) {
            enemy_cnt[u->kind]++;
            if (is_combat_unit(u->kind) && u->kind != Scout) known_enemy_pwr += prices[u->kind];
        }
    }
    for (const auto& mem : o.last_seen) {
        if (o.round - mem.round <= 35 && mem.kind >= 0 && mem.kind < 11) {
            enemy_cnt[mem.kind]++;
            if (o.round - mem.round <= 20 && is_combat_unit(mem.kind) && mem.kind != Scout) {
                known_enemy_pwr += prices[mem.kind] / 2;
            }
        }
    }
    bool rush_alert = emergency_defense || (o.round <= 150 && known_enemy_pwr > my_combat_pwr + 75);

    int center_pos = 25 * 50 + 25;
    if (!o.sites.empty()) center_pos = o.sites[0].pos;

    // 1. Always ensure at least 1 Barracks/Castle immediately
    if (n_barracks + n_castle == 0 && ctx.avail_money >= prices[Barracks]) {
        int bp = find_best_build_tile(ctx, Barracks, ctx.my_base, center_pos, true);
        if (!valid(bp)) bp = find_best_build_tile(ctx, Barracks, ctx.my_base, center_pos, false);
        if (valid(bp) && ctx.do_build(Barracks, bp)) {
            ++n_barracks;
        }
    }

    // Emergency defensive Tower if rushed early!
    if (rush_alert && n_tower == 0 && n_castle_done == 0 && ctx.avail_money >= prices[Tower] + 30) {
        int tp = find_best_build_tile(ctx, Tower, ctx.my_base, center_pos, false);
        if (valid(tp) && distance(tp, ctx.my_base) <= 6 && ctx.do_build(Tower, tp)) {
            ++n_tower;
        }
    }

    // 2. Build Collectors on all safe reachable ores (Rich ores first, closer to base first)
    struct OreCand {
        int ore_pos;
        int build_pos;
        int score;
    };
    std::vector<OreCand> ore_cands;
    for (const auto& ore : o.ores) {
        if (ore.left == 0 || ore.owner >= 0 || G.bad_ore_until[ore.pos] > o.round) continue;
        bool rich = (o.tiles[ore.pos] == '*');
        int best_adj = -1;
        int best_adj_score = -INF;
        for (int nb : neighbors(ore.pos)) {
            if (!ctx.in_ext_range[nb]) continue;
            if (ctx.unit_threat[nb] + ctx.fort_threat[nb] > 0) continue;
            int sc = -distance(nb, valid(ctx.my_base) ? ctx.my_base : nb) * 4;
            if (sc <= best_adj_score) continue;
            if (!can_build_planned(o, Collector, nb, ore.pos, std::max(ctx.avail_money, prices[Collector]), ctx.planned_builds)) continue;
            best_adj_score = sc;
            best_adj = nb;
        }
        if (valid(best_adj)) {
            int sc = (rich ? 200 : 0) + best_adj_score;
            ore_cands.push_back({ore.pos, best_adj, sc});
        }
    }
    std::sort(ore_cands.begin(), ore_cands.end(), [](const OreCand& a, const OreCand& b) {
        return a.score > b.score;
    });
    for (const auto& oc : ore_cands) {
        if (ctx.avail_money < prices[Collector]) break;
        if (rush_alert && int(ctx.my_units.size()) < 10) break;
        if (ctx.do_build(Collector, oc.build_pos, oc.ore_pos)) {
            ++n_collector;
        }
    }

    // 3. Extend toward nearest safe unclaimed ore with a Beacon if needed
    if (ore_cands.empty() && n_beacon_building == 0 && n_barracks + n_castle >= 1 && !rush_alert &&
        ctx.avail_money >= prices[Beacon] + (o.age == 1 && n_collector < 2 ? 0 : 35)) {
        int target_ore = -1;
        int best_d = INF;
        for (const auto& ore : o.ores) {
            if (ore.left == 0 || ore.owner >= 0 || G.bad_ore_until[ore.pos] > o.round) continue;
            if (ctx.unit_threat[ore.pos] + ctx.fort_threat[ore.pos] > 0) continue;
            int min_ext_d = INF;
            for (const auto* b : ctx.my_bldgs) {
                if (b->left == 0 && extends(b->kind)) {
                    min_ext_d = std::min(min_ext_d, distance(b->pos, ore.pos) - radius(b->kind));
                }
            }
            bool near_enemy_base = false;
            for (size_t t = 0; t < o.bases.size() && t < o.alive.size(); ++t) {
                if (int(t) != o.me && o.alive[t] && distance(o.bases[t], ore.pos) <= 13) {
                    near_enemy_base = true;
                    break;
                }
            }
            if (near_enemy_base) continue;
            if (min_ext_d >= 6 && min_ext_d <= 15) {
                int weighted_d = min_ext_d - (o.tiles[ore.pos] == '*' ? 3 : 0);
                if (weighted_d < best_d) {
                    best_d = weighted_d;
                    target_ore = ore.pos;
                }
            }
        }
        if (valid(target_ore)) {
            int bp = -1;
            int best_step_d = INF;
            for (int p = 0; p < MAP_N; ++p) {
                if (!ctx.in_ext_range[p]) continue;
                char t = o.tiles[p];
                if (t != '.' && t != '^') continue;
                if (ctx.unit_threat[p] + ctx.fort_threat[p] > 0) continue;
                int d = distance(p, target_ore);
                if (d >= best_step_d) continue;
                if (!can_build_planned(o, Beacon, p, -1, ctx.avail_money, ctx.planned_builds)) continue;
                best_step_d = d;
                bp = p;
            }
            if (valid(bp) && best_step_d < best_d + 2) {
                ctx.do_build(Beacon, bp);
            }
        }
    }

    // 4. Research technologies at Academy AND reserve funds so Academy is NEVER idle!
    int next_tech = -1;
    if (o.age >= 3 && o.research < 0) {
        int tech_order[3] = {Veterans, Powder, Mining};
        for (int t : tech_order) {
            if (!(o.mask & (1 << t)) && o.round + tech_rounds(t) <= 999) {
                next_tech = t;
                break;
            }
        }
        if (next_tech >= 0 && n_academy_done > 0 && !ctx.orders_full(1)) {
            if (ctx.avail_money >= tech_price(next_tech) && o.can_research(next_tech)) {
                ctx.c.research(next_tech);
                ctx.avail_money -= tech_price(next_tech);
                next_tech = -1;
            }
        }
    }

    // 5. Age upgrades, Castle, Academy, and Tech Reservations
    int reserve_money = 0;
    if (next_tech >= 0 && (n_academy_done > 0 || academy_min_left <= 10) && !emergency_defense) {
        reserve_money = std::max(reserve_money, tech_price(next_tech));
    }

    if (o.age == 1 && o.upgrade == 0 && o.round + 30 <= 999) {
        bool ready_for_age2 = (n_barracks >= 1 && (n_collector >= 2 || o.round >= 32) &&
                               (!rush_alert || ctx.avail_money >= 280) &&
                               (int(ctx.my_units.size()) >= 7 || o.round >= 50 || ctx.avail_money >= 280));
        if (ready_for_age2) {
            if (ctx.avail_money >= 280 && !ctx.orders_full(1)) {
                ctx.c.upgrade();
                ctx.avail_money -= 280;
            } else {
                reserve_money = std::max(reserve_money, 280);
            }
        }
    } else if (o.age >= 2 && n_castle == 0) {
        if (ctx.avail_money >= prices[Castle]) {
            int cp = find_best_build_tile(ctx, Castle, center_pos, ctx.my_base, true);
            if (!valid(cp)) cp = find_best_build_tile(ctx, Castle, ctx.my_base, center_pos, false);
            if (valid(cp) && ctx.do_build(Castle, cp)) {
                ++n_castle;
            }
        } else if (!rush_alert && (my_cnt[Knight] >= 2 || int(ctx.my_units.size()) >= 9 || o.round >= 108)) {
            reserve_money = std::max(reserve_money, prices[Castle]);
        }
    } else if (o.age == 2 && o.upgrade == 0 && n_castle_done > 0 && o.round + 45 <= 999) {
        bool ready_for_age3 = (!rush_alert && (o.income >= 15 || o.round >= 145) && int(ctx.my_units.size()) >= 9);
        if (ready_for_age3) {
            if (ctx.avail_money >= 520 && !ctx.orders_full(1)) {
                ctx.c.upgrade();
                ctx.avail_money -= 520;
            } else if (o.income >= 16 || ctx.avail_money >= 260) {
                reserve_money = std::max(reserve_money, 520);
            }
        }
    } else if (o.age >= 3 && n_academy == 0 && o.round <= 950) {
        if (ctx.avail_money >= prices[Academy]) {
            int ap = find_best_build_tile(ctx, Academy, ctx.my_base, center_pos, true);
            if (!valid(ap)) ap = find_best_build_tile(ctx, Academy, ctx.my_base, center_pos, false);
            if (valid(ap) && ctx.do_build(Academy, ap)) {
                ++n_academy;
            }
        } else if (!emergency_defense) {
            reserve_money = std::max(reserve_money, prices[Academy]);
        }
    }

    // 6. Population cap, extra production, and late-game overflow wealth fortifications!
    int age_max_cap = (o.age == 1) ? 45 : (o.age == 2 ? 75 : 110);
    int pending_cap = 12 + n_barracks * 10 + n_castle * 15;
    int desired_prod = std::max(1, o.income / 11);
    bool rich_overflow = (ctx.avail_money - reserve_money >= 550);
    if (ctx.avail_money - reserve_money >= prices[Barracks]) {
        bool need_cap = (o.pop + 5 >= o.cap && pending_cap < age_max_cap);
        bool need_prod = (n_barracks + n_castle < desired_prod && pending_cap < age_max_cap + 15);
        if (need_cap || need_prod || (rich_overflow && n_castle < 5 && o.age >= 2)) {
            int max_castles = rich_overflow ? 5 : 2;
            if (o.age >= 2 && n_castle < max_castles && ctx.avail_money - reserve_money >= prices[Castle]) {
                int cp = find_best_build_tile(ctx, Castle, center_pos, ctx.my_base, true);
                if (valid(cp) && ctx.do_build(Castle, cp)) ++n_castle;
            } else if (need_cap || need_prod) {
                int bp = find_best_build_tile(ctx, Barracks, center_pos, ctx.my_base, true);
                if (valid(bp) && ctx.do_build(Barracks, bp)) ++n_barracks;
            }
        }
    }

    if (o.age >= 2 && n_workshop < (rich_overflow ? 2 : 1) && (n_castle >= 1 || n_barracks >= 2) &&
        ctx.avail_money - reserve_money >= prices[Workshop] + 80) {
        int anchor = ctx.my_base;
        for (const auto* b : ctx.my_bldgs) {
            if (b->kind == Castle) { anchor = b->pos; break; }
            if (b->kind == Barracks) { anchor = b->pos; }
        }
        int wp = find_best_build_tile(ctx, Workshop, anchor, ctx.my_base, true);
        if (valid(wp) && distance(wp, anchor) <= 5) {
            ctx.do_build(Workshop, wp);
        }
    }

    int max_towers = rich_overflow ? (ctx.is_ffa ? 9 : 6) : (ctx.is_ffa ? 4 : 2);
    if (o.age >= 2 && n_tower < max_towers && ctx.avail_money - reserve_money >= 280) {
        int def_kind = (o.unlocked(Cannon) && ctx.avail_money - reserve_money >= prices[Cannon] + 60) ? Cannon : Tower;
        int anchor = center_pos;
        for (const auto& s : o.sites) {
            if (s.owner == o.me) { anchor = s.pos; break; }
        }
        int tp = find_best_build_tile(ctx, def_kind, anchor, ctx.my_base, true);
        if (valid(tp) && distance(tp, anchor) <= 8) {
            ctx.do_build(def_kind, tp);
        }
    }

    // 7. Smart Counter-Aware Unit Training
    int enemy_cav = enemy_cnt[Knight] + enemy_cnt[Rider] + enemy_cnt[Scout];
    int enemy_spear = enemy_cnt[Spear];
    int enemy_arch = enemy_cnt[Archer] + enemy_cnt[Rider];
    int enemy_forts = 0;
    for (const auto& m : G.enemy_bldgs) {
        if (m.kind == Tower || m.kind == Castle || m.kind == Cannon || m.kind == Wall) enemy_forts++;
    }

    std::vector<const Building*> prods;
    for (const auto* b : ctx.my_bldgs) {
        if ((b->kind == Castle || b->kind == Barracks) && b->left == 0 && b->queue < 5) {
            prods.push_back(b);
        }
    }
    std::sort(prods.begin(), prods.end(), [](const Building* a, const Building* b) {
        if ((a->kind == Castle) != (b->kind == Castle)) return a->kind == Castle;
        return a->queue < b->queue;
    });

    int sim_pop = o.pop;
    auto pick_unit = [&](int spend_budget) -> int {
        int total_combat = 0;
        for (int k = 0; k < 11; ++k) if (k != Scout) total_combat += my_cnt[k];

        int desired_scouts = (o.round < 80) ? 2 : 1;
        if (my_cnt[Scout] < desired_scouts && !emergency_defense) {
            return Scout;
        }
        if (total_combat >= 6 && my_cnt[Medic] * 7 < total_combat) {
            return Medic;
        }
        // Age 3 Trebuchet: essential for smashing Castles, Cannons, Towers, and Bases from range 9!
        int desired_trebs = (enemy_forts > 0) ? 4 : 3;
        if (o.unlocked(Trebuchet) && sim_pop + 2 <= o.cap &&
            my_cnt[Trebuchet] < desired_trebs && total_combat >= 7 && !emergency_defense) {
            return Trebuchet;
        }
        // Age 3 Gunner (with Powder): melts Spears (90) and Shields (100)!
        if (o.unlocked(Gunner) && my_cnt[Gunner] * 3 < total_combat + 3) {
            return Gunner;
        }
        // Age 2+ composition: Knights + Riders/Gunners + counter-units (NEVER spam Spears into Archers!)
        if (o.age >= 2) {
            if (enemy_forts >= 2 && !o.unlocked(Trebuchet) && my_cnt[Ballista] < 2 && total_combat >= 8 && !emergency_defense) {
                return Ballista;
            }
            if (enemy_cav >= 3 && my_cnt[Spear] * 2 < enemy_cav && my_cnt[Spear] * 4 < total_combat + 2) {
                return Spear;
            }
            if (enemy_spear >= 3 && my_cnt[Rider] + my_cnt[Gunner] < enemy_spear) {
                return o.unlocked(Gunner) ? Gunner : Rider;
            }
            if (my_cnt[Rider] + my_cnt[Gunner] < total_combat / 3) {
                return o.unlocked(Gunner) ? Gunner : Rider;
            }
            // If enemy masses Archers and budget is tight, Shield (30m, 50% ranged dmg reduction!) is great filler; otherwise save for Knight!
            if (spend_budget < prices[Knight] && enemy_arch >= 4 && my_cnt[Shield] * 4 < total_combat) {
                return Shield;
            }
            return Knight;
        }
        // Age 1 composition: counter enemy Archers with Shields, Cavalry with Spears!
        if (enemy_arch >= 2 && my_cnt[Shield] <= enemy_arch) {
            return Shield;
        }
        if (enemy_cav >= 2 && my_cnt[Spear] < enemy_cav + 2) {
            return Spear;
        }
        int r = total_combat % 5;
        if (r == 0) return Shield;
        if (r == 1 || r == 3) return Archer;
        return Spear;
    };

    for (const auto* b : prods) {
        int max_q = (b->kind == Castle) ? 2 : 1;
        if (ctx.avail_money - reserve_money > 450) max_q = 3;
        if (b->queue >= max_q) continue;

        int spend_limit = ctx.avail_money - (emergency_defense ? 0 : reserve_money);
        if (spend_limit < 25) continue;

        int kind = pick_unit(spend_limit);
        if (kind < 0 || !o.unlocked(kind)) continue;
        int w = weight(kind);
        if (sim_pop + w > o.cap) {
            if (w == 2 && sim_pop + 1 <= o.cap) {
                kind = o.unlocked(Gunner) ? Gunner : (o.unlocked(Knight) ? Knight : Spear);
                w = 1;
            } else {
                continue;
            }
        }
        if (spend_limit < prices[kind]) {
            if (emergency_defense && spend_limit >= prices[Shield]) {
                kind = (enemy_cav > enemy_arch) ? Spear : Shield;
                w = 1;
            } else {
                // Wait 1-2 turns to afford Knight/Trebuchet instead of wasting money on T1 trash!
                continue;
            }
        }
        if (ctx.orders_full(1)) break;
        ctx.c.train(b->id, kind);
        ctx.avail_money -= prices[kind];
        sim_pop += w;
        my_cnt[kind]++;
    }
}

} // namespace
namespace {

void run_building_attacks(TurnCtx& ctx, std::vector<int>& enemy_sim_hp) {
    const Obs& o = ctx.o;
    for (const auto* b : ctx.my_bldgs) {
        if (b->left > 0 || b->ready > 0) continue;
        bool can_shoot = (b->kind == Tower || b->kind == Castle || b->kind == Cannon ||
                          (b->kind == Base && o.age >= 2));
        if (!can_shoot) continue;
        if (ctx.orders_full(1)) break;

        int rng = eff_range(b->kind, o.mask);
        int r = radius(b->kind);
        int best_idx = -1;
        int best_score = -INF;
        for (size_t i = 0; i < ctx.enemy_units.size(); ++i) {
            const Unit* eu = ctx.enemy_units[i];
            int edge_d = distance(b->pos, eu->pos) - r;
            if (edge_d > rng) continue;
            if (b->kind != Cannon && !has_direct_los(o, b->pos, eu->pos, is_high_bldg(b->kind))) continue;

            int hp_left = enemy_sim_hp[i];
            int pwr = (b->kind == Cannon) ? combatPower(Cannon, o.mask)
                    : (b->kind == Castle ? 28 : 20);
            if (eu->kind == Shield && is_normal_ranged(b->kind)) pwr /= 2;

            int sc = 0;
            if (hp_left > 0 && hp_left <= pwr) sc += 550;
            else if (hp_left <= 0) sc -= 450;
            sc += prices[eu->kind] * 2 - std::max(0, hp_left);
            if (eu->kind == Sapper || eu->kind == Trebuchet || eu->kind == Ballista || eu->kind == Gunner || eu->kind == Medic) {
                sc += 130;
            }
            if (sc > best_score) {
                best_score = sc;
                best_idx = int(i);
            }
        }
        if (best_idx >= 0) {
            ctx.c.attack(b->id, ctx.enemy_units[best_idx]->id);
            int pwr = (b->kind == Cannon) ? combatPower(Cannon, o.mask)
                    : (b->kind == Castle ? 28 : 20);
            if (ctx.enemy_units[best_idx]->kind == Shield && is_normal_ranged(b->kind)) pwr /= 2;
            enemy_sim_hp[best_idx] -= pwr;
        }
    }
}

void assess_defense(const TurnCtx& ctx, std::vector<int>& defense_targets, bool& emergency_out) {
    const Obs& o = ctx.o;
    defense_targets.clear();
    int near_enemy_pwr = 0;
    int near_base_pwr = 0;
    for (const auto* eu : ctx.enemy_units) {
        bool near_bldg = false;
        if (valid(ctx.my_base) && distance(eu->pos, ctx.my_base) <= 13) {
            near_bldg = true;
            if (distance(eu->pos, ctx.my_base) <= 7) near_base_pwr += prices[eu->kind];
        }
        if (!near_bldg) {
            for (const auto* mb : ctx.my_bldgs) {
                if (distance(eu->pos, mb->pos) <= 6) {
                    near_bldg = true;
                    break;
                }
            }
        }
        if (near_bldg) {
            defense_targets.push_back(eu->pos);
            if (is_combat_unit(eu->kind)) near_enemy_pwr += prices[eu->kind];
        }
    }
    int my_pwr = 0;
    for (const auto* u : ctx.my_units) {
        if (is_combat_unit(u->kind) && u->kind != Scout) my_pwr += prices[u->kind];
    }
    (void)o;
    emergency_out = (near_base_pwr >= 70 && my_pwr < 260) ||
                    (near_enemy_pwr >= 140 && near_enemy_pwr * 3 >= my_pwr * 2);
}

void run_tactics_and_movement(TurnCtx& ctx, std::vector<int>& enemy_sim_hp,
                              const std::vector<int>& defense_targets) {
    const Obs& o = ctx.o;
    bool has_def_targets = !defense_targets.empty();

    int my_combat_power = 0;
    int my_combat_count = 0;
    int n_my_trebs = 0;
    for (const auto* u : ctx.my_units) {
        if (u->kind == Trebuchet) ++n_my_trebs;
        if (is_combat_unit(u->kind) && u->kind != Scout) {
            my_combat_power += prices[u->kind];
            my_combat_count++;
        }
    }
    int vis_enemy_power = 0;
    for (const auto* eu : ctx.enemy_units) {
        if (is_combat_unit(eu->kind)) vis_enemy_power += prices[eu->kind];
    }

    // Count shrine ownership
    int my_shrines = 0;
    int max_other_shrines = 0;
    std::array<int, 8> team_shrines{};
    for (const auto& s : o.sites) {
        if (s.owner == o.me) ++my_shrines;
        else if (s.owner >= 0 && s.owner < 8) {
            team_shrines[s.owner]++;
            max_other_shrines = std::max(max_other_shrines, team_shrines[s.owner]);
        }
    }

    bool late_asset_preserve = (o.round >= 935);
    bool should_push = false;
    if (!late_asset_preserve) {
        if (!ctx.is_ffa) {
            should_push = (my_combat_count >= 9 && my_combat_power >= vis_enemy_power + 140) ||
                          (o.pop >= o.cap - 4 && o.age >= 2 && my_combat_count >= 13) ||
                          (o.pop >= 36);
        } else {
            should_push = (o.pop >= o.cap - 4 && o.age >= 3 && my_combat_count >= 22) ||
                          (o.pop >= 62) ||
                          (my_combat_power >= vis_enemy_power * 2 + 380 && my_combat_count >= 16);
        }
    } else {
        // After R935, only push if we are overwhelmingly stronger or already knocking down a low-HP base
        should_push = (my_combat_power >= vis_enemy_power * 2 + 600 && n_my_trebs >= 2);
    }

    std::vector<int> attack_targets;
    // Around R500+, if behind on shrines, contesting shrines is higher priority than diving bases!
    if (o.round >= 480 && my_shrines < std::max(2, max_other_shrines)) {
        for (const auto& s : o.sites) {
            if (s.owner != o.me && ctx.fort_threat[s.pos] == 0) {
                attack_targets.push_back(s.pos);
            }
        }
    }
    if (should_push && attack_targets.empty()) {
        int best_enemy_team = -1;
        int best_team_score = -INF;
        for (size_t t = 0; t < o.bases.size() && t < o.alive.size(); ++t) {
            if (int(t) == o.me || !o.alive[t]) continue;
            int bpos = o.bases[t];
            int sc = -distance(valid(ctx.my_base) ? ctx.my_base : 1225, bpos) * 4;
            for (const auto* eb : ctx.vis_enemy_bldgs) {
                if (eb->team == int(t) && eb->kind == Base) {
                    sc += (3200 - eb->hp) / 8;
                }
            }
            if (sc > best_team_score) {
                best_team_score = sc;
                best_enemy_team = int(t);
            }
        }
        // Prefer unfortified collectors/barracks first if we don't have Trebuchets yet!
        std::vector<int> soft_targets, hard_targets;
        for (const auto& m : G.enemy_bldgs) {
            if (m.kind == Wall) continue;
            if (best_enemy_team >= 0 && m.team != best_enemy_team && ctx.is_ffa) continue;
            if (ctx.fort_threat[m.pos] == 0 && (m.kind == Collector || m.kind == Barracks || m.kind == Academy || m.kind == Beacon)) {
                soft_targets.push_back(m.pos);
            } else {
                hard_targets.push_back(m.pos);
            }
        }
        if (!soft_targets.empty() && n_my_trebs == 0 && my_combat_count < 22) {
            attack_targets = soft_targets;
        } else {
            attack_targets = soft_targets;
            attack_targets.insert(attack_targets.end(), hard_targets.begin(), hard_targets.end());
        }
        if (attack_targets.empty() && best_enemy_team >= 0) {
            attack_targets.push_back(o.bases[best_enemy_team]);
        }
    }

    int rally_pos = valid(ctx.my_base) ? ctx.my_base : 1225;
    int best_rally_sc = -INF;
    for (const auto* b : ctx.my_bldgs) {
        if (b->kind == Castle || b->kind == Tower || b->kind == Barracks) {
            int sc = (b->kind == Castle ? 50 : 20) - distance(b->pos, 1225);
            if (sc > best_rally_sc) {
                best_rally_sc = sc;
                rally_pos = b->pos;
            }
        }
    }
    for (const auto& s : o.sites) {
        int d_base = valid(ctx.my_base) ? distance(s.pos, ctx.my_base) : 20;
        if ((s.owner == o.me || d_base <= 24) && ctx.fort_threat[s.pos] == 0) {
            int sc = 65 - d_base * 2;
            if (sc > best_rally_sc) {
                best_rally_sc = sc;
                rally_pos = s.pos;
            }
        }
    }

    static std::array<int, MAP_N> dist_def, dist_push, dist_rally;
    if (has_def_targets) bfs_to_targets(defense_targets, ctx.walkable, dist_def);
    else dist_def.fill(INF);

    if (!attack_targets.empty()) dijkstra_breach(attack_targets, ctx.breach_cost, dist_push);
    else dist_push.fill(INF);

    bfs_to_targets({rally_pos}, ctx.walkable, dist_rally);

    int n_sites = std::min(3, int(o.sites.size()));
    static std::array<std::array<int, MAP_N>, 3> dist_site;
    for (int si = 0; si < n_sites; ++si) {
        std::vector<int> anchors;
        for (int p = 0; p < MAP_N; ++p) {
            if (!ctx.walkable[p] || ctx.fort_threat[p] > 0) continue;
            if (distance(p, o.sites[si].pos) <= 2 ||
                (o.sites[si].second >= 0 && distance(p, o.sites[si].second) <= 2)) {
                anchors.push_back(p);
            }
        }
        bfs_multi(anchors, ctx.walkable, dist_site[si]);
    }

    std::array<uint8_t, MAP_N> blocked_build{};
    for (const auto& pb : ctx.planned_builds) {
        int r = radius(pb.kind);
        blocked_build[pb.pos] = 1;
        if (r > 0) {
            for (int nb : neighbors(pb.pos)) blocked_build[nb] = 1;
        }
    }

    std::array<int, MAP_N> res_step1;
    std::array<int, MAP_N> res_final;
    res_step1.fill(-1);
    res_final.fill(-1);

    std::array<uint8_t, MAP_N> has_enemy_unit{};
    std::array<int, MAP_N> enemy_idx_at;
    enemy_idx_at.fill(-1);
    bool has_enemy_splash = false;
    std::vector<int> skirmish_sources;
    for (size_t i = 0; i < ctx.enemy_units.size(); ++i) {
        const auto* eu = ctx.enemy_units[i];
        if (valid(eu->pos)) {
            has_enemy_unit[eu->pos] = 1;
            enemy_idx_at[eu->pos] = int(i);
            if (should_push || ctx.fort_threat[eu->pos] == 0) {
                skirmish_sources.push_back(eu->pos);
            }
        }
        if (eu->kind == Ballista || eu->kind == Trebuchet) has_enemy_splash = true;
    }
    for (const auto* eb : ctx.vis_enemy_bldgs) {
        if (eb->kind == Cannon) has_enemy_splash = true;
    }

    static std::array<int, MAP_N> dist_skirmish;
    if (!skirmish_sources.empty()) bfs_to_targets(skirmish_sources, ctx.walkable, dist_skirmish);
    else dist_skirmish.fill(INF);

    int n_my = int(ctx.my_units.size());
    std::vector<uint8_t> acted(n_my, 0);

    // Precompute local friendly combat count within radius 6 for cohesive pushes
    std::vector<int> local_allies(n_my, 0);
    for (int i = 0; i < n_my; ++i) {
        int cnt = 0;
        int pi = ctx.my_units[i]->pos;
        for (int j = 0; j < n_my; ++j) {
            if (is_combat_unit(ctx.my_units[j]->kind) && ctx.my_units[j]->kind != Scout &&
                distance(pi, ctx.my_units[j]->pos) <= 6) {
                ++cnt;
            }
        }
        local_allies[i] = cnt;
    }

    auto score_unit_target = [&](const Unit& u, int from_pos, int i) -> int {
        const Unit* eu = ctx.enemy_units[i];
        int dmg = est_unit_vs_unit_dmg(o, u, from_pos, *eu);
        int hp_left = enemy_sim_hp[i];
        int sc = dmg * 4;
        if (hp_left > 0 && hp_left <= dmg) sc += 650;
        else if (hp_left <= 0) sc -= 550;
        sc += prices[eu->kind] - std::max(0, hp_left) / 2;
        if (eu->kind == Ballista || eu->kind == Trebuchet) {
            sc += (u.kind == Knight) ? 240 : 180;
        } else if (eu->kind == Medic || eu->kind == Gunner || eu->kind == Sapper) {
            sc += 100;
        }
        return sc;
    };

    auto find_best_unit_target = [&](const Unit& u, int from_pos, bool check_min_rng) -> int {
        int rng = eff_range(u.kind, o.mask);
        int best_i = -1;
        int best_sc = -INF;
        // Fast O(6) lookup for melee units!
        if (rng == 1) {
            for (int nb : neighbors(from_pos)) {
                int i = enemy_idx_at[nb];
                if (i < 0) continue;
                int sc = score_unit_target(u, from_pos, i);
                if (sc > best_sc) {
                    best_sc = sc;
                    best_i = i;
                }
            }
            return best_i;
        }
        int mrng = check_min_rng ? min_range(u.kind) : 1;
        for (size_t i = 0; i < ctx.enemy_units.size(); ++i) {
            const Unit* eu = ctx.enemy_units[i];
            int d = distance(from_pos, eu->pos);
            if (d < mrng || d > rng) continue;
            if (is_ranged_unit(u.kind) && u.kind != Trebuchet && !has_direct_los(o, from_pos, eu->pos, false)) continue;
            int sc = score_unit_target(u, from_pos, int(i));
            if (sc > best_sc) {
                best_sc = sc;
                best_i = int(i);
            }
        }
        return best_i;
    };

    auto find_best_bldg_target = [&](const Unit& u, int from_pos) -> const Building* {
        int rng = eff_range(u.kind, o.mask);
        int mrng = min_range(u.kind);
        const Building* best_b = nullptr;
        int best_sc = -INF;
        for (const auto* eb : ctx.vis_enemy_bldgs) {
            int center_d = distance(from_pos, eb->pos);
            int edge_d = std::max(1, center_d - radius(eb->kind));
            bool in_rng = (u.kind == Trebuchet)
                        ? (edge_d >= mrng && center_d <= rng)
                        : (rng == 1 ? edge_d <= 1 : center_d <= rng);
            if (!in_rng) continue;
            if (is_ranged_unit(u.kind) && u.kind != Trebuchet && !has_direct_los(o, from_pos, eb->pos, false)) continue;

            int dmg = est_unit_vs_bldg_dmg(o, u, from_pos, *eb);
            int sc = dmg * 3 - eb->hp / 8;
            if (eb->hp <= dmg) sc += 500;
            if (eb->kind == Castle || eb->kind == Cannon || eb->kind == Tower) sc += 280;
            else if (eb->kind == Base) sc += 260;
            else if (eb->kind == Academy || eb->kind == Collector || eb->kind == Barracks) sc += 160;
            else if (eb->kind == Wall) sc -= 120;
            if (sc > best_sc) {
                best_sc = sc;
                best_b = eb;
            }
        }
        return best_b;
    };

    // PASS 1: Stationary actions (Main Attack, Medic Heal, Siege Setup/Fire)
    for (int idx = 0; idx < n_my; ++idx) {
        const Unit& u = *ctx.my_units[idx];

        // Wounded expensive unit under immediate threat: let Pass 2 retreat it toward Medics unless finishing a kill!
        bool want_retreat = (prices[u.kind] >= 65 && !is_mech(u.kind) &&
                             u.hp * 4 <= max_hp(u.kind, o.mask) &&
                             (ctx.unit_threat[u.pos] + ctx.fort_threat[u.pos] > 0));

        if (u.kind == Medic) {
            bool can_heal = false;
            for (const auto* ally : ctx.my_units) {
                if (!is_mech(ally->kind) && distance(u.pos, ally->pos) <= 2 &&
                    ally->hp < max_hp(ally->kind, o.mask)) {
                    can_heal = true;
                    break;
                }
            }
            bool in_fort = (ctx.fort_threat[u.pos] > 0);
            bool melee_adj = false;
            for (const auto* eu : ctx.enemy_units) {
                if (distance(u.pos, eu->pos) <= 1) { melee_adj = true; break; }
            }
            if (can_heal && !in_fort && (!melee_adj || u.hp > 35)) {
                acted[idx] = 1;
                res_step1[u.pos] = u.id;
                res_final[u.pos] = u.id;
                continue;
            }
        }

        if (is_mech(u.kind)) {
            int eu_i = find_best_unit_target(u, u.pos, true);
            const Building* eb = find_best_bldg_target(u, u.pos);
            bool danger_close = (ctx.fort_threat[u.pos] > 0 && u.kind == Trebuchet);
            if (!danger_close) {
                for (const auto* eu : ctx.enemy_units) {
                    if (distance(u.pos, eu->pos) <= (u.kind == Trebuchet ? 2 : 1)) {
                        danger_close = true;
                        break;
                    }
                }
            }
            if ((eu_i >= 0 || eb != nullptr) && !danger_close) {
                if (can_unit_fire_now(u) && !ctx.orders_full(1)) {
                    // Trebuchets prioritize enemy fortifications/bases over cheap units!
                    if (u.kind == Trebuchet && eb != nullptr) {
                        ctx.c.attack(u.id, eb->id);
                    } else if (eu_i >= 0) {
                        ctx.c.attack(u.id, ctx.enemy_units[eu_i]->id);
                        enemy_sim_hp[eu_i] -= est_unit_vs_unit_dmg(o, u, u.pos, *ctx.enemy_units[eu_i]);
                    } else if (eb != nullptr) {
                        ctx.c.attack(u.id, eb->id);
                    }
                }
                acted[idx] = 1;
                res_step1[u.pos] = u.id;
                res_final[u.pos] = u.id;
                continue;
            }
        }

        if (!want_retreat && can_unit_fire_now(u) && u.kind != Scout) {
            int eu_i = find_best_unit_target(u, u.pos, true);
            if (eu_i >= 0) {
                // Rider kites if any melee enemy is within 2 hexes (or fast melee within 3)!
                bool rider_kite = false;
                if (u.kind == Rider) {
                    for (const auto* eu : ctx.enemy_units) {
                        int lim = (eu->kind == Knight || eu->kind == Scout) ? 3 : 2;
                        if (eff_range(eu->kind, 0) == 1 && distance(u.pos, eu->pos) <= lim) {
                            rider_kite = true;
                            break;
                        }
                    }
                }
                // Also step out of fort_threat if we weren't supposed to dive forts!
                bool step_out_of_fort = (!should_push && ctx.fort_threat[u.pos] > 0 && !has_def_targets);
                if (!rider_kite && !step_out_of_fort && !ctx.orders_full(1)) {
                    ctx.c.attack(u.id, ctx.enemy_units[eu_i]->id);
                    enemy_sim_hp[eu_i] -= est_unit_vs_unit_dmg(o, u, u.pos, *ctx.enemy_units[eu_i]);
                    acted[idx] = 1;
                    res_step1[u.pos] = u.id;
                    res_final[u.pos] = u.id;
                    continue;
                }
            } else {
                const Building* eb = find_best_bldg_target(u, u.pos);
                if (eb != nullptr && !ctx.orders_full(1)) {
                    ctx.c.attack(u.id, eb->id);
                    acted[idx] = 1;
                    res_step1[u.pos] = u.id;
                    res_final[u.pos] = u.id;
                    continue;
                }
            }
        }
    }

    // Assign Shrine capture / defense roles
    std::vector<int> unit_shrine(n_my, -1);
    for (int si = 0; si < n_sites; ++si) {
        const auto& s = o.sites[si];
        int shrine_enemy_pwr = 0;
        for (const auto* eu : ctx.enemy_units) {
            if (distance(eu->pos, s.pos) <= 5 || (s.second >= 0 && distance(eu->pos, s.second) <= 5)) {
                shrine_enemy_pwr += prices[eu->kind];
            }
        }
        if (shrine_enemy_pwr > 160 && !should_push && o.round < 500) continue;

        bool fully_ours = (s.owner == o.me && s.claim == -1 && s.progress == 0);
        int need_units = fully_ours ? ((o.round >= 520) ? 1 : 0) : ((o.round >= 500) ? 3 : 2);
        if (need_units == 0) continue;

        for (int c_iter = 0; c_iter < need_units; ++c_iter) {
            int best_u = -1;
            int best_d = INF;
            for (int idx = 0; idx < n_my; ++idx) {
                const Unit& u = *ctx.my_units[idx];
                if (unit_shrine[idx] >= 0) continue;
                if (u.kind == Medic || is_mech(u.kind)) continue;
                int d = dist_site[si][u.pos];
                if (fast(u.kind)) d = d * 2 / 3;
                if (d < best_d && d <= 36) {
                    best_d = d;
                    best_u = idx;
                }
            }
            if (best_u >= 0) unit_shrine[best_u] = si;
        }
    }

    std::array<int, MAP_N> curr_ally_idx;
    curr_ally_idx.fill(-1);
    for (int idx = 0; idx < n_my; ++idx) {
        curr_ally_idx[ctx.my_units[idx]->pos] = idx;
    }

    auto tile_free_for_move = [&](int p, int step_no) -> bool {
        if (!valid(p) || !ctx.walkable[p] || has_enemy_unit[p] || blocked_build[p]) return false;
        int occ = curr_ally_idx[p];
        if (occ >= 0) return false; // avoid chain-stops through occupied tiles
        if (step_no == 1 && res_step1[p] >= 0) return false;
        if (res_final[p] >= 0) return false;
        return true;
    };

    auto fort_penalty = [&](const Unit& u, int idx, int p) -> int {
        int ft = ctx.fort_threat[p];
        if (ft <= 0) return 0;
        if (u.kind == Trebuchet || u.kind == Medic || u.kind == Scout) return ft * 16;
        if (has_def_targets && valid(ctx.my_base) && distance(p, ctx.my_base) <= 14) return 0;
        if (!should_push) return ft * 12;
        // Wait outside fort range while group is small; once grouped (or near max pop), ZERO penalty -> decisive all-in crush!
        int req_mass = (n_my_trebs > 0 && o.pop < 85) ? 13 : 8;
        if (local_allies[idx] < req_mass) return ft * 10;
        return 0;
    };

    auto splash_pen = [&](int p) -> int {
        if (!has_enemy_splash) return 0;
        int adj = 0;
        for (int nb : neighbors(p)) {
            if (res_final[nb] >= 0) ++adj;
        }
        return adj * 7;
    };

    // Prioritize Siege & High-value combat units first in Pass 2 so Trebuchets never get blocked by infantry!
    std::vector<int> move_order(n_my);
    for (int i = 0; i < n_my; ++i) move_order[i] = i;
    auto move_prio = [&](int idx) -> int {
        int k = ctx.my_units[idx]->kind;
        if (k == Trebuchet) return 0;
        if (k == Ballista) return 1;
        if (k == Gunner) return 2;
        if (k == Rider) return 3;
        if (k == Knight) return 4;
        if (k == Medic) return 5;
        return 6;
    };
    std::sort(move_order.begin(), move_order.end(), [&](int a, int b) {
        int pa = move_prio(a), pb = move_prio(b);
        if (pa != pb) return pa < pb;
        return a < b;
    });

    // PASS 2: Movement & Mobile Attacks
    for (int ord_i = 0; ord_i < n_my; ++ord_i) {
        int idx = move_order[ord_i];
        if (acted[idx]) continue;
        const Unit& u = *ctx.my_units[idx];
        if (ctx.orders_full(2) || o.remaining_us() < 1200) {
            res_step1[u.pos] = u.id;
            res_final[u.pos] = u.id;
            acted[idx] = 1;
            continue;
        }

        // 2A. Wounded expensive unit retreat toward Medic / Castle / Base!
        bool want_retreat = (prices[u.kind] >= 65 && !is_mech(u.kind) &&
                             u.hp * 4 <= max_hp(u.kind, o.mask) &&
                             (ctx.unit_threat[u.pos] + ctx.fort_threat[u.pos] > 0));
        if (want_retreat) {
            int safe_anchor = valid(ctx.my_base) ? ctx.my_base : u.pos;
            int best_ad = distance(u.pos, safe_anchor);
            for (const auto* ally : ctx.my_units) {
                if (ally->kind == Medic && distance(u.pos, ally->pos) < best_ad) {
                    safe_anchor = ally->pos;
                    best_ad = distance(u.pos, ally->pos);
                }
            }
            int cur_danger = ctx.unit_threat[u.pos] + ctx.fort_threat[u.pos] * 2;
            int best_p1 = -1, best_p2 = -1, best_sc = -cur_danger * 10 - distance(u.pos, safe_anchor) * 8;
            for (int p1 : neighbors(u.pos)) {
                if (!tile_free_for_move(p1, 1)) continue;
                int d1 = ctx.unit_threat[p1] + ctx.fort_threat[p1] * 2;
                int sc1 = -d1 * 10 - distance(p1, safe_anchor) * 8;
                if (sc1 > best_sc) { best_sc = sc1; best_p1 = p1; best_p2 = -1; }
                if (fast(u.kind) && !slow_stop_tile(o, p1, ctx.my_done_wall)) {
                    for (int p2 : neighbors(p1)) {
                        if (p2 == u.pos || !tile_free_for_move(p2, 2)) continue;
                        int d2 = ctx.unit_threat[p2] + ctx.fort_threat[p2] * 2;
                        int sc2 = -d2 * 10 - distance(p2, safe_anchor) * 8;
                        if (sc2 > best_sc) { best_sc = sc2; best_p1 = p1; best_p2 = p2; }
                    }
                }
            }
            if (valid(best_p1)) {
                ctx.c.step(u.id, best_p1, best_p2);
                int final_p = valid(best_p2) ? best_p2 : best_p1;
                res_step1[best_p1] = u.id;
                res_final[final_p] = u.id;
                curr_ally_idx[u.pos] = -1;
                acted[idx] = 1;
                continue;
            }
        }

        // 2B. Knight 1-step or 2-step mobile charge!
        if (u.kind == Knight) {
            int best_p1 = -1, best_p2 = -1, best_ti = -1, best_sc = -INF;
            for (int p1 : neighbors(u.pos)) {
                if (!tile_free_for_move(p1, 1)) continue;
                if (!slow_stop_tile(o, p1, ctx.my_done_wall)) {
                    int fpen1 = fort_penalty(u, idx, p1);
                    if (fpen1 < 200) {
                        int ti = find_best_unit_target(u, p1, false);
                        if (ti >= 0) {
                            int sc = 320 + prices[ctx.enemy_units[ti]->kind] - ctx.unit_threat[p1] / 2 - fpen1;
                            if (sc > best_sc) { best_sc = sc; best_p1 = p1; best_p2 = -1; best_ti = ti; }
                        }
                    }
                    for (int p2 : neighbors(p1)) {
                        if (p2 == u.pos || !tile_free_for_move(p2, 2)) continue;
                        if (slow_stop_tile(o, p2, ctx.my_done_wall)) continue;
                        int fpen2 = fort_penalty(u, idx, p2);
                        if (fpen2 >= 200) continue;
                        int ti = find_best_unit_target(u, p2, false);
                        if (ti >= 0) {
                            int sc = 300 + prices[ctx.enemy_units[ti]->kind] - ctx.unit_threat[p2] / 2 - fpen2;
                            if (sc > best_sc) { best_sc = sc; best_p1 = p1; best_p2 = p2; best_ti = ti; }
                        }
                    }
                }
            }
            if (best_ti >= 0 && valid(best_p1)) {
                ctx.c.step_attack(u.id, best_p1, ctx.enemy_units[best_ti]->id, best_p2);
                int final_p = valid(best_p2) ? best_p2 : best_p1;
                res_step1[best_p1] = u.id;
                res_final[final_p] = u.id;
                curr_ally_idx[u.pos] = -1;
                enemy_sim_hp[best_ti] -= est_unit_vs_unit_dmg(o, u, final_p, *ctx.enemy_units[best_ti]);
                acted[idx] = 1;
                continue;
            }
        }

        // 2C. Rider 1-step & shoot (perfect kiting at distance 3 from melee!)
        if (u.kind == Rider && u.ready == 0) {
            int best_p1 = -1, best_ti = -1, best_sc = -INF;
            for (int p1 : neighbors(u.pos)) {
                if (!tile_free_for_move(p1, 1)) continue;
                int fpen = fort_penalty(u, idx, p1);
                if (fpen >= 200) continue;
                int ti = find_best_unit_target(u, p1, false);
                if (ti >= 0) {
                    int min_melee_d = 99;
                    for (const auto* eu : ctx.enemy_units) {
                        if (eff_range(eu->kind, 0) == 1) min_melee_d = std::min(min_melee_d, distance(p1, eu->pos));
                    }
                    int sc = std::min(4, min_melee_d) * 55 - ctx.unit_threat[p1] - fpen + (o.tiles[p1] == '^' ? 30 : 0);
                    if (sc > best_sc) { best_sc = sc; best_p1 = p1; best_ti = ti; }
                }
            }
            if (best_ti >= 0 && valid(best_p1)) {
                ctx.c.step_attack(u.id, best_p1, ctx.enemy_units[best_ti]->id, -1);
                res_step1[best_p1] = u.id;
                res_final[best_p1] = u.id;
                curr_ally_idx[u.pos] = -1;
                enemy_sim_hp[best_ti] -= est_unit_vs_unit_dmg(o, u, best_p1, *ctx.enemy_units[best_ti]);
                acted[idx] = 1;
                continue;
            }
        }

        // 2D. Gunner reload kiting (free step on ready > 0!)
        if (u.kind == Gunner && u.ready > 0) {
            int min_enemy_d = 99;
            int nearest_epos = -1;
            for (const auto* eu : ctx.enemy_units) {
                int d = distance(u.pos, eu->pos);
                if (d < min_enemy_d) { min_enemy_d = d; nearest_epos = eu->pos; }
            }
            if ((min_enemy_d <= 3 && valid(nearest_epos)) || ctx.fort_threat[u.pos] > 0) {
                int best_p1 = -1, best_sc = -INF;
                for (int p1 : neighbors(u.pos)) {
                    if (!tile_free_for_move(p1, 1)) continue;
                    int d = valid(nearest_epos) ? distance(p1, nearest_epos) : 5;
                    int sc = d * 50 - ctx.unit_threat[p1] - fort_penalty(u, idx, p1) + (o.tiles[p1] == '^' ? 25 : 0);
                    if (sc > best_sc) { best_sc = sc; best_p1 = p1; }
                }
                if (valid(best_p1)) {
                    ctx.c.step(u.id, best_p1);
                    res_step1[best_p1] = u.id;
                    res_final[best_p1] = u.id;
                    curr_ally_idx[u.pos] = -1;
                    acted[idx] = 1;
                    continue;
                }
            }
        }

        // Stay on shrine if assigned, inside radius 2, and safe from forts
        if (unit_shrine[idx] >= 0) {
            int si = unit_shrine[idx];
            if (dist_site[si][u.pos] == 0 && !blocked_build[u.pos] && ctx.fort_threat[u.pos] == 0) {
                res_step1[u.pos] = u.id;
                res_final[u.pos] = u.id;
                acted[idx] = 1;
                continue;
            }
        }

        auto eval_pos = [&](int p) -> int {
            int fpen = fort_penalty(u, idx, p);

            if (u.kind == Scout && unit_shrine[idx] < 0) {
                int best_unseen = INF;
                for (const auto& ore : o.ores) {
                    if (G.last_vis_round[ore.pos] == 0) {
                        best_unseen = std::min(best_unseen, distance(p, ore.pos));
                    }
                }
                if (best_unseen < INF) {
                    return -best_unseen * 22 - ctx.unit_threat[p] * 4 - fpen;
                }
            }

            if (u.kind == Medic) {
                int best_ally_d = INF;
                for (const auto* ally : ctx.my_units) {
                    if (ally->id == u.id || is_mech(ally->kind) || ally->kind == Scout) continue;
                    int d = distance(p, ally->pos);
                    if (ally->hp < max_hp(ally->kind, o.mask)) d -= 5;
                    best_ally_d = std::min(best_ally_d, d);
                }
                return -best_ally_d * 22 - ctx.unit_threat[p] * 2 - fpen;
            }

            if (has_def_targets && dist_def[p] < INF) {
                int d = dist_def[p];
                if (u.kind == Trebuchet && d < 5) return -(5 - d) * 35 - fpen;
                return -d * 26 - fpen + (o.tiles[p] == '^' && is_ranged_unit(u.kind) ? 15 : 0);
            }

            if (unit_shrine[idx] >= 0 && dist_site[unit_shrine[idx]][p] < INF) {
                return -dist_site[unit_shrine[idx]][p] * 25 - ctx.unit_threat[p] / 2 - fpen;
            }

            int nearest_eu_d = dist_skirmish[p];
            if (nearest_eu_d <= 8 && (should_push || my_combat_power >= vis_enemy_power)) {
                if (u.kind == Trebuchet && nearest_eu_d < 5) return -(5 - nearest_eu_d) * 35 - fpen - splash_pen(p);
                int terr = (o.tiles[p] == '^' && is_ranged_unit(u.kind)) ? 18
                         : (o.tiles[p] == 'T' && u.kind != Knight && !is_mech(u.kind) ? 8 : 0);
                return -nearest_eu_d * 22 - fpen - splash_pen(p) + terr;
            }

            if ((should_push || !attack_targets.empty()) && dist_push[p] < INF) {
                int d = dist_push[p];
                if (u.kind == Trebuchet && d < 6) return -(6 - d) * 35 - fpen - splash_pen(p);
                return -d * 20 - fpen - splash_pen(p);
            }

            if (dist_rally[p] < INF) {
                int d = dist_rally[p];
                int ring_pen = (d < 2) ? (2 - d) * 8 : d * 18;
                return -ring_pen - ctx.unit_threat[p] - fpen - splash_pen(p);
            }
            return -ctx.unit_threat[p] - fpen - splash_pen(p);
        };

        int stay_sc = blocked_build[u.pos] ? (-INF / 2) : eval_pos(u.pos);
        int best_p1 = -1, best_p2 = -1;
        int best_sc = stay_sc + 4;

        for (int p1 : neighbors(u.pos)) {
            if (!tile_free_for_move(p1, 1)) continue;
            int sc1 = eval_pos(p1);
            if (sc1 > best_sc) {
                best_sc = sc1;
                best_p1 = p1;
                best_p2 = -1;
            }
            if (fast(u.kind) && !slow_stop_tile(o, p1, ctx.my_done_wall)) {
                for (int p2 : neighbors(p1)) {
                    if (p2 == u.pos || !tile_free_for_move(p2, 2)) continue;
                    int sc2 = eval_pos(p2);
                    if (sc2 > best_sc) {
                        best_sc = sc2;
                        best_p1 = p1;
                        best_p2 = p2;
                    }
                }
            }
        }

        if (valid(best_p1)) {
            ctx.c.step(u.id, best_p1, best_p2);
            int final_p = valid(best_p2) ? best_p2 : best_p1;
            res_step1[best_p1] = u.id;
            res_final[final_p] = u.id;
            curr_ally_idx[u.pos] = -1;
        } else {
            res_step1[u.pos] = u.id;
            res_final[u.pos] = u.id;
        }
        acted[idx] = 1;
    }
}

} // namespace

void act(const arena::Obs& o, arena::Commands& c) {
    TurnCtx ctx(o, c);
    if (o.me >= 0 && o.me < int(o.bases.size())) {
        ctx.my_base = o.bases[o.me];
    }
    int alive_teams = 0;
    for (int a : o.alive) if (a) ++alive_teams;
    ctx.is_ffa = (o.bases.size() > 2 && alive_teams > 2);
    ctx.avail_money = o.money;

    update_memory(ctx);

    std::vector<int> defense_targets;
    bool emergency_defense = false;
    assess_defense(ctx, defense_targets, emergency_defense);

    // Run economy & builds first so planned_builds keep units off new building footprints!
    run_economy_and_production(ctx, emergency_defense);

    std::vector<int> enemy_sim_hp(ctx.enemy_units.size(), 0);
    for (size_t i = 0; i < ctx.enemy_units.size(); ++i) {
        enemy_sim_hp[i] = ctx.enemy_units[i]->hp;
    }

    run_building_attacks(ctx, enemy_sim_hp);
    run_tactics_and_movement(ctx, enemy_sim_hp, defense_targets);
    G.last_build_orders = std::move(ctx.cur_build_orders);
}
