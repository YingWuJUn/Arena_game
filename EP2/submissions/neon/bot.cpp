#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
using namespace arena;

constexpr int MAP_W = 50;
constexpr int MAP_H = 50;
constexpr int MAP_N = 2500;
constexpr int INF_D = 1000000;

inline int px(int p) { return p % MAP_W; }
inline int py(int p) { return p / MAP_W; }

inline bool is_bio(int k) {
    return k >= Spear && k <= Gunner && k != Ballista;
}
inline bool is_machine(int k) {
    return k == Ballista || k == Trebuchet;
}
inline bool is_ranged_normal(int k) {
    return k == Archer || k == Rider || k == Tower || k == Castle || k == Base;
}
inline bool is_direct_fire(int k) {
    return k == Archer || k == Rider || k == Gunner || k == Ballista ||
           k == Tower || k == Castle || k == Cannon || k == Base;
}
inline bool is_melee_unit(int k) {
    return k == Spear || k == Shield || k == Scout || k == Sapper || k == Knight;
}
inline bool is_fort_bldg(int k) {
    return k == Tower || k == Castle || k == Cannon || k == Base;
}
inline int effective_range(int k, int mask, int age) {
    if (k == Base) return age >= 2 ? 5 : 0;
    int r = ranges[k];
    if (r == 0) return 0;
    if ((mask & (1 << Powder)) &&
        (k == Archer || k == Rider || k == Gunner || k == Tower || k == Castle)) {
        r += 1;
    }
    return r;
}
inline int effective_min_range(int k) {
    return k == Trebuchet ? 4 : 1;
}
inline int max_hp_unit(int k, int mask) {
    return veteranStat(k, health[k], mask);
}
inline int max_cap_for_age(int age) {
    if (age >= 3) return 110;
    if (age == 2) return 75;
    return 45;
}
inline bool stops_on_entry(const Obs& o, int p, const std::array<uint8_t, MAP_N>& own_wall) {
    char t = o.tiles[p];
    return t == '~' || t == 'T' || own_wall[p];
}
inline int bldg_edge_dist(int p, const Building& b) {
    return std::max(0, distance(p, b.pos) - radius(b.kind));
}

// Fast pure-integer hex line-of-sight check (zero floating-point overhead!).
inline bool has_direct_los(const Obs& o, int p, int q, bool elevated_src) {
    int d = distance(p, q);
    if (d <= 1) return true;
    int x1 = axial(p), z1 = py(p), y1 = -x1 - z1;
    int x2 = axial(q), z2 = py(q), y2 = -x2 - z2;
    int dx_tot = x2 - x1, dy_tot = y2 - y1, dz_tot = z2 - z1;
    bool src_high = elevated_src || o.tiles[p] == '^';
    bool dst_high = o.tiles[q] == '^';
    // Fixed-point scale S = 256 * d; nudge avoids exact hex-edge ties consistently.
    const int S = d * 256;
    const int halfS = S / 2;
    for (int i = 1; i < d; ++i) {
        int fx = x1 * S + dx_tot * (i * 256) + 1;
        int fy = y1 * S + dy_tot * (i * 256) + 1;
        int fz = z1 * S + dz_tot * (i * 256) - 2;
        auto round_div = [&](int v) -> int {
            return v >= 0 ? (v + halfS) / S : -((-v + halfS) / S);
        };
        int rx = round_div(fx);
        int ry = round_div(fy);
        int rz = round_div(fz);
        int ex = std::abs(rx * S - fx);
        int ey = std::abs(ry * S - fy);
        int ez = std::abs(rz * S - fz);
        if (ex > ey && ex > ez) rx = -ry - rz;
        else if (ey > ez) ry = -rx - rz;
        else rz = -rx - ry;
        int cx = rx + (rz >= 0 ? rz / 2 : (rz - 1) / 2);
        if (cx < 0 || cx >= MAP_W || rz < 0 || rz >= MAP_H) return false;
        int mid = rz * MAP_W + cx;
        char ch = o.tiles[mid];
        if (ch == '#') return false;
        if (!src_high && !dst_high && (ch == 'T' || ch == '^')) return false;
    }
    return true;
}

inline int estimate_damage_unit(const Obs& o, int atk_kind, int atk_pos, int atk_mask,
                                const Unit& target, const std::array<uint8_t, MAP_N>& enemy_wall_adj) {
    int pwr = combatPower(atk_kind, atk_mask);
    if (atk_kind == Base) pwr = (o.age >= 3 ? 28 : (o.age == 2 ? 20 : 0));
    if (pwr <= 0) return 0;
    int dmg = counterDamage(atk_kind, target.kind, pwr);
    bool src_high = o.tiles[atk_pos] == '^' || is_fort_bldg(atk_kind);
    bool dst_high = o.tiles[target.pos] == '^';
    if (src_high && !dst_high) dmg = dmg * 5 / 4;
    if (is_ranged_normal(atk_kind)) {
        if (o.tiles[target.pos] == 'T' && is_bio(target.kind)) dmg = dmg * 4 / 5;
        if (target.kind == Shield) dmg = dmg / 2;
    }
    int wadj = std::min<int>(2, int(enemy_wall_adj[target.pos]));
    if (wadj > 0) dmg = dmg * (100 - 12 * wadj) / 100;
    return std::max(1, dmg);
}

inline int estimate_damage_bldg(int atk_kind, int atk_mask) {
    if (is_fort_bldg(atk_kind) || atk_kind == Medic) return 0;
    if (atk_kind == Sapper) return veteranStat(Sapper, 54, atk_mask);
    if (atk_kind == Ballista) {
        int d = veteranStat(Ballista, 84, atk_mask);
        if (atk_mask & (1 << Powder)) d = d * 6 / 5;
        return d;
    }
    if (atk_kind == Trebuchet) {
        int d = 210;
        if (atk_mask & (1 << Powder)) d = d * 6 / 5;
        return d;
    }
    int pwr = combatPower(atk_kind, atk_mask);
    if (atk_kind == Archer || atk_kind == Rider) return std::max(1, pwr / 2);
    if (atk_kind == Gunner) return std::max(1, pwr * 3 / 4);
    return pwr;
}

inline double unit_power_val(int k, int mask) {
    switch (k) {
        case Spear: return (mask & (1 << Veterans)) ? 1.4 : 1.1;
        case Shield: return (mask & (1 << Veterans)) ? 1.6 : 1.3;
        case Archer: return (mask & (1 << Veterans)) ? 1.7 : 1.35;
        case Scout: return 0.45;
        case Medic: return 1.8;
        case Sapper: return 1.4;
        case Knight: return (mask & (1 << Veterans)) ? 5.0 : 4.0;
        case Ballista: return (mask & (1 << Veterans)) ? 4.4 : 3.5;
        case Rider: return (mask & (1 << Veterans)) ? 3.3 : 2.6;
        case Gunner: return 4.8;
        case Trebuchet: return 5.8;
        default: return 1.0;
    }
}

inline double unit_threat_weight(int k) {
    switch (k) {
        case Trebuchet: return 3.3;
        case Ballista: return 2.8;
        case Medic: return 2.7;
        case Gunner: return 2.6;
        case Knight: return 2.0;
        case Rider: return 1.75;
        case Archer: return 1.55;
        case Sapper: return 1.6;
        case Spear: return 1.25;
        case Shield: return 1.0;
        case Scout: return 0.85;
        default: return 1.0;
    }
}

inline double bldg_priority_weight(int k) {
    switch (k) {
        case Base: return 2.8;
        case Cannon: return 2.6;
        case Castle: return 2.5;
        case Tower: return 2.3;
        case Academy: return 1.9;
        case Collector: return 1.8;
        case Barracks: return 1.6;
        case Workshop: return 1.4;
        case Beacon: return 1.1;
        case Wall: return 0.6;
        default: return 1.0;
    }
}

struct PendingBuild {
    int order_idx;
    int kind;
    int pos;
    int ore;
};

struct BotState {
    bool initialized = false;
    int me = 0;
    int num_teams = 2;
    int my_base = -1;
    bool is_ffa = false;
    bool started_age2 = false;
    std::array<uint8_t, MAP_N> land_r0{};
    std::array<uint8_t, MAP_N> land_r1{};
    std::array<uint8_t, MAP_N> site_blk_r0{};
    std::array<uint8_t, MAP_N> site_blk_r1{};
    std::array<int, MAP_N> bad_build_until{};
    std::array<int, MAP_N> bad_ore_until{};
    std::vector<PendingBuild> last_turn_builds;
    std::unordered_map<int, Building> mem_enemy_bldg;
    std::unordered_map<int, int> bldg_last_seen_round;
    std::array<int, 8> enemy_base_hp_mem{};
    std::array<int, 8> enemy_age_est{};
    std::array<double, 21> enemy_comp_ema{};
    std::array<int, 8> team_aggro{};
    bool push_committed = false;

    void init(const Obs& o) {
        initialized = true;
        me = o.me;
        num_teams = int(o.bases.size());
        is_ffa = (num_teams > 2);
        my_base = o.bases[me];
        started_age2 = (o.age >= 2);
        bad_build_until.fill(-1);
        bad_ore_until.fill(-1);
        last_turn_builds.clear();
        enemy_base_hp_mem.fill(o.age >= 2 ? 2400 : 1800);
        enemy_age_est.fill(o.age);
        enemy_comp_ema.fill(0.0);
        team_aggro.fill(0);

        auto land = [&](int p) { return o.tiles[p] == '.' || o.tiles[p] == '^'; };
        for (int p = 0; p < MAP_N; ++p) {
            land_r0[p] = land(p) ? 1 : 0;
            bool ok1 = land(p) && neighbors(p).size() == 6;
            if (ok1) {
                for (int nb : neighbors(p)) {
                    if (!land(nb)) { ok1 = false; break; }
                }
            }
            land_r1[p] = ok1 ? 1 : 0;
            bool sb0 = false, sb1 = false;
            for (const auto& s : o.sites) {
                int d = distance(p, s.pos);
                if (s.second >= 0) d = std::min(d, distance(p, s.second));
                if (d <= 1) sb0 = true;
                if (d <= 2) sb1 = true;
            }
            site_blk_r0[p] = sb0 ? 1 : 0;
            site_blk_r1[p] = sb1 ? 1 : 0;
        }
    }

    void process_last_issues(const Obs& o) {
        if (last_turn_builds.empty() || o.issues.empty()) {
            last_turn_builds.clear();
            return;
        }
        for (const auto& iss : o.issues) {
            if (iss.reason == Problem::BadSite || iss.reason == Problem::Conflict ||
                iss.reason == Problem::DuplicateBuild) {
                for (const auto& pb : last_turn_builds) {
                    if (pb.order_idx == iss.index) {
                        if (valid(pb.pos)) {
                            bad_build_until[pb.pos] = o.round + 55;
                            for (int nb : neighbors(pb.pos)) {
                                bad_build_until[nb] = std::max(bad_build_until[nb], o.round + 35);
                                for (int nb2 : neighbors(nb)) {
                                    bad_build_until[nb2] = std::max(bad_build_until[nb2], o.round + 20);
                                }
                            }
                        }
                        if (pb.kind == Collector && valid(pb.ore)) {
                            bad_ore_until[pb.ore] = o.round + 55;
                        }
                    }
                }
            }
        }
        last_turn_builds.clear();
    }
};

static BotState G;
static std::array<int, MAP_N * 4> g_bfs_q;
static std::array<std::vector<int>, 4> g_dial_buckets;

inline void mark_disk_u8(std::array<uint8_t, MAP_N>& grid, int center, int rad) {
    if (!valid(center) || rad < 0) return;
    if (rad == 0) { grid[center] = 1; return; }
    if (rad == 1) {
        grid[center] = 1;
        for (int nb : neighbors(center)) grid[nb] = 1;
        return;
    }
    int cx = px(center), cy = py(center);
    int x0 = std::max(0, cx - rad - 2), x1 = std::min(MAP_W - 1, cx + rad + 2);
    int y0 = std::max(0, cy - rad), y1 = std::min(MAP_H - 1, cy + rad);
    for (int y = y0; y <= y1; ++y) {
        int row = y * MAP_W;
        for (int x = x0; x <= x1; ++x) {
            int p = row + x;
            if (distance(center, p) <= rad) grid[p] = 1;
        }
    }
}

inline void add_radial_danger(const Obs& o, std::array<int, MAP_N>& grid, int center,
                              int rng, int dps, bool check_los, bool elevated,
                              const std::array<uint8_t, MAP_N>* walk_filter = nullptr) {
    if (!valid(center) || rng <= 0) return;
    if (rng == 1) {
        for (int nb : neighbors(center)) grid[nb] += dps;
        return;
    }
    int cx = px(center), cy = py(center);
    int x0 = std::max(0, cx - rng - 2), x1 = std::min(MAP_W - 1, cx + rng + 2);
    int y0 = std::max(0, cy - rng), y1 = std::min(MAP_H - 1, cy + rng);
    for (int y = y0; y <= y1; ++y) {
        int row = y * MAP_W;
        for (int x = x0; x <= x1; ++x) {
            int p = row + x;
            if (walk_filter && !(*walk_filter)[p]) continue;
            int d = distance(center, p);
            if (d == 0 || d > rng) continue;
            if (check_los && d > 1 && !has_direct_los(o, center, p, elevated)) continue;
            grid[p] += dps;
        }
    }
}

struct WorldView {
    std::array<uint8_t, MAP_N> vis{};
    std::array<uint8_t, MAP_N> walkable{};
    std::array<uint8_t, MAP_N> own_wall{};
    std::array<uint8_t, MAP_N> enemy_wall_adj{};
    std::array<uint8_t, MAP_N> ext_r0{};
    std::array<uint8_t, MAP_N> ext_r1{};
    std::array<uint8_t, MAP_N> blk_r0{};
    std::array<uint8_t, MAP_N> blk_r1{};
    std::array<uint8_t, MAP_N> ore_taken{};
    std::array<uint8_t, MAP_N> ore_valid{};
    std::array<int, MAP_N> unit_at{};
    std::array<int, MAP_N> team_at{};
    std::array<int, MAP_N> enemy_u_idx_at{};
    std::array<int, MAP_N> enemy_b_idx_at{};
    std::array<int, MAP_N> fort_danger{};
    std::array<int, MAP_N> enemy_dps_at{};
    std::array<uint8_t, MAP_N> adj_enemy_unit{};
    std::vector<const Unit*> my_units;
    std::vector<const Unit*> enemy_units;
    std::vector<const Building*> my_bldgs;
    std::vector<const Building*> enemy_bldgs;
    std::array<int, 21> my_unit_cnt{};
    std::array<int, 21> my_bldg_cnt{};
    std::array<int, 21> my_bldg_done{};
    std::array<int, 21> enemy_unit_cnt{};
    int my_base_hp = 1800;
    int active_collectors = 0;
    int alive_enemies = 0;
    int primary_enemy_team = -1;
    int primary_enemy_base = -1;
    bool home_under_attack = false;
    bool home_emergency = false;
    bool home_real_threat = false;
    bool base_direct_danger = false;
    int home_threat_pos = -1;
    double home_threat_pwr = 0.0;
    double home_def_pwr = 0.0;
    double my_total_pwr = 0.0;
    double visible_enemy_pwr = 0.0;
    int my_shrines = 0;
    int max_enemy_shrines = 0;
    int shrine_leader_team = -1;
    int rally_pos = -1;
    int defend_hold_pos = -1;

    void reset() {
        my_units.clear();
        enemy_units.clear();
        my_bldgs.clear();
        enemy_bldgs.clear();
        my_unit_cnt.fill(0);
        my_bldg_cnt.fill(0);
        my_bldg_done.fill(0);
        enemy_unit_cnt.fill(0);
        my_base_hp = 1800;
        active_collectors = 0;
        alive_enemies = 0;
        primary_enemy_team = -1;
        primary_enemy_base = -1;
        home_under_attack = false;
        home_emergency = false;
        home_real_threat = false;
        base_direct_danger = false;
        home_threat_pos = -1;
        home_threat_pwr = 0.0;
        home_def_pwr = 0.0;
        my_total_pwr = 0.0;
        visible_enemy_pwr = 0.0;
        my_shrines = 0;
        max_enemy_shrines = 0;
        shrine_leader_team = -1;
        rally_pos = -1;
        defend_hold_pos = -1;
    }
};

static WorldView g_world;

inline void mark_disk_pair_u8(std::array<uint8_t, MAP_N>& g0, int r0,
                              std::array<uint8_t, MAP_N>& g1, int r1, int center) {
    int rmax = std::max(r0, r1);
    if (!valid(center) || rmax < 0) return;
    int cx = px(center), cy = py(center);
    int x0 = std::max(0, cx - rmax - 2), x1 = std::min(MAP_W - 1, cx + rmax + 2);
    int y0 = std::max(0, cy - rmax), y1 = std::min(MAP_H - 1, cy + rmax);
    for (int y = y0; y <= y1; ++y) {
        int row = y * MAP_W;
        for (int x = x0; x <= x1; ++x) {
            int p = row + x;
            int d = distance(center, p);
            if (d <= r0) g0[p] = 1;
            if (d <= r1) g1[p] = 1;
        }
    }
}

inline void run_bfs(const std::array<uint8_t, MAP_N>& walk, const std::vector<int>& sources,
                    std::array<int, MAP_N>& dist) {
    dist.fill(INF_D);
    int head = 0, tail = 0;
    auto push_q = [&](int p, int d) {
        if (dist[p] > d && tail < int(g_bfs_q.size())) {
            dist[p] = d;
            g_bfs_q[tail++] = p;
        }
    };
    // Seed strictly in increasing distance order (0 -> 1 -> 2 -> 3) so BFS never re-expands!
    std::vector<int> unwalk;
    for (int s : sources) {
        if (!valid(s)) continue;
        if (walk[s]) push_q(s, 0);
        else unwalk.push_back(s);
    }
    std::vector<int> need2;
    for (int s : unwalk) {
        bool seeded = false;
        for (int nb : neighbors(s)) {
            if (walk[nb]) { seeded = true; push_q(nb, 1); }
        }
        if (!seeded) need2.push_back(s);
    }
    std::vector<int> need3;
    for (int s : need2) {
        bool seeded = false;
        for (int nb : neighbors(s)) {
            for (int nb2 : neighbors(nb)) {
                if (walk[nb2]) { seeded = true; push_q(nb2, 2); }
            }
        }
        if (!seeded) need3.push_back(s);
    }
    for (int s : need3) {
        for (int nb : neighbors(s)) {
            for (int nb2 : neighbors(nb)) {
                for (int nb3 : neighbors(nb2)) {
                    if (walk[nb3]) push_q(nb3, 3);
                }
            }
        }
    }
    while (head < tail) {
        int cur = g_bfs_q[head++];
        int nd = dist[cur] + 1;
        for (int nb : neighbors(cur)) {
            if (walk[nb] && dist[nb] > nd && tail < int(g_bfs_q.size())) {
                dist[nb] = nd;
                g_bfs_q[tail++] = nb;
            }
        }
    }
}

// Fast Dial's 4-bucket weighted BFS (weights 1..3) to route smoothly around swamps & stationary jams!
// Properly seeds ring-1, ring-2 (for radius-1 buildings like Base/Castle!), and ring-3 fallback.
inline void run_weighted_bfs(const Obs& o, const std::array<uint8_t, MAP_N>& walk,
                             const std::array<uint8_t, MAP_N>& congestion,
                             const std::vector<int>& sources, std::array<int, MAP_N>& dist) {
    dist.fill(INF_D);
    for (auto& b : g_dial_buckets) b.clear();
    int remaining = 0;
    auto push_seed = [&](int p, int d) {
        if (dist[p] > d) {
            dist[p] = d;
            g_dial_buckets[d & 3].push_back(p);
            remaining++;
        }
    };
    for (int s : sources) {
        if (!valid(s)) continue;
        if (walk[s]) {
            push_seed(s, 0);
        } else {
            bool seeded = false;
            for (int nb : neighbors(s)) {
                if (walk[nb]) {
                    seeded = true;
                    push_seed(nb, 1);
                }
            }
            if (!seeded) {
                for (int nb : neighbors(s)) {
                    for (int nb2 : neighbors(nb)) {
                        if (walk[nb2]) {
                            seeded = true;
                            push_seed(nb2, 2);
                        }
                    }
                }
            }
            if (!seeded) {
                for (int nb : neighbors(s)) {
                    for (int nb2 : neighbors(nb)) {
                        for (int nb3 : neighbors(nb2)) {
                            if (walk[nb3]) push_seed(nb3, 3);
                        }
                    }
                }
            }
        }
    }
    int cur_d = 0;
    while (remaining > 0) {
        auto& bkt = g_dial_buckets[cur_d & 3];
        if (bkt.empty()) {
            cur_d++;
            continue;
        }
        int cur = bkt.back();
        bkt.pop_back();
        remaining--;
        if (dist[cur] != cur_d) continue;
        for (int nb : neighbors(cur)) {
            if (!walk[nb]) continue;
            int w = 1;
            if (o.tiles[nb] == '~') w += 1;
            if (congestion[nb]) w += 1;
            int nd = cur_d + w;
            if (nd < dist[nb]) {
                dist[nb] = nd;
                g_dial_buckets[nd & 3].push_back(nb);
                remaining++;
            }
        }
    }
}

inline bool can_build_fast(const Obs& o, const WorldView& w, int k, int p, int ore,
                           int budget_money, bool ignore_money = false) {
    if (k <= Base || !o.unlocked(k) || !valid(p)) return false;
    if (!ignore_money && budget_money < prices[k]) return false;
    if (G.bad_build_until[p] >= o.round) return false;
    const int r = radius(k);
    if (r == 0) {
        if (!G.land_r0[p] || G.site_blk_r0[p] || !w.ext_r0[p] || w.blk_r0[p]) return false;
    } else {
        if (!G.land_r1[p] || G.site_blk_r1[p] || !w.ext_r1[p] || w.blk_r1[p]) return false;
    }
    if (k == Collector) {
        if (!valid(ore) || distance(p, ore) != 1) return false;
        if (!w.ore_valid[ore] || w.ore_taken[ore] || G.bad_ore_until[ore] >= o.round) return false;
    } else if (ore != -1) {
        return false;
    }
    return true;
}

inline int find_build_spot(const Obs& o, const WorldView& w, int k, int anchor,
                           int min_dist, int max_dist, int prefer_near, int avoid_near,
                           int budget_money, bool prefer_highland = false,
                           bool avoid_fort_danger = true, bool ignore_money = false) {
    int ax = px(anchor), ay = py(anchor);
    int x0 = std::max(0, ax - max_dist - 2), x1 = std::min(MAP_W - 1, ax + max_dist + 2);
    int y0 = std::max(0, ay - max_dist), y1 = std::min(MAP_H - 1, ay + max_dist);
    int best_p = -1;
    double best_score = -1e18;
    for (int y = y0; y <= y1; ++y) {
        int row = y * MAP_W;
        for (int x = x0; x <= x1; ++x) {
            int p = row + x;
            int da = distance(p, anchor);
            if (da < min_dist || da > max_dist) continue;
            if (avoid_fort_danger && w.fort_danger[p] > 0) continue;
            if (!can_build_fast(o, w, k, p, -1, budget_money, ignore_money)) continue;
            double sc = -da * 2.0;
            if (prefer_near >= 0) sc -= distance(p, prefer_near) * 1.4;
            if (avoid_near >= 0) sc += std::min(distance(p, avoid_near), 30) * 1.1;
            if (prefer_highland && o.tiles[p] == '^') sc += 22.0;
            if (sc > best_score) {
                best_score = sc;
                best_p = p;
            }
        }
    }
    return best_p;
}

inline void build_world_view(const Obs& o, WorldView& w) {
    w.reset();
    w.vis.fill(0);
    for (int p : o.visible) {
        if (valid(p)) w.vis[p] = 1;
    }
    w.own_wall.fill(0);
    w.enemy_wall_adj.fill(0);
    w.ext_r0.fill(0);
    w.ext_r1.fill(0);
    w.blk_r0.fill(0);
    w.blk_r1.fill(0);
    w.ore_taken.fill(0);
    w.ore_valid.fill(0);
    w.unit_at.fill(-1);
    w.team_at.fill(-1);
    w.enemy_u_idx_at.fill(-1);
    w.enemy_b_idx_at.fill(-1);
    w.fort_danger.fill(0);
    w.enemy_dps_at.fill(0);
    w.adj_enemy_unit.fill(0);

    for (const auto& m : o.ores) {
        if (valid(m.pos) && m.left != 0 && m.owner < 0) w.ore_valid[m.pos] = 1;
    }

    for (auto it = G.mem_enemy_bldg.begin(); it != G.mem_enemy_bldg.end(); ) {
        int p = it->second.pos;
        if (valid(p) && w.vis[p]) {
            it = G.mem_enemy_bldg.erase(it);
        } else if (o.round - G.bldg_last_seen_round[it->first] > 180) {
            it = G.mem_enemy_bldg.erase(it);
        } else {
            ++it;
        }
    }

    std::vector<int> vis_eb_ids;
    vis_eb_ids.reserve(o.buildings.size());

    for (const auto& b : o.buildings) {
        int rb = radius(b.kind);
        if (valid(b.ore)) w.ore_taken[b.ore] = 1;
        // Mark overlap/clearance blocks in a single pass
        mark_disk_pair_u8(w.blk_r0, rb == 0 ? 0 : 2, w.blk_r1, rb == 0 ? 2 : 3, b.pos);

        if (b.team == o.me) {
            w.my_bldgs.push_back(&b);
            w.my_bldg_cnt[b.kind]++;
            if (b.left == 0) {
                w.my_bldg_done[b.kind]++;
                if (extends(b.kind)) {
                    mark_disk_pair_u8(w.ext_r0, 5 + rb, w.ext_r1, 6 + rb, b.pos);
                }
            }
            if (b.kind == Base) w.my_base_hp = b.hp;
            if (b.kind == Wall && b.left == 0 && valid(b.pos)) w.own_wall[b.pos] = 1;
            if (b.kind == Collector && b.left == 0) {
                for (const auto& m : o.ores) {
                    if (m.pos == b.ore && m.left != 0) {
                        w.active_collectors++;
                        break;
                    }
                }
            }
        } else {
            int eidx = int(w.enemy_bldgs.size());
            w.enemy_bldgs.push_back(&b);
            vis_eb_ids.push_back(b.id);
            if (valid(b.pos)) {
                w.enemy_b_idx_at[b.pos] = eidx;
                if (rb) {
                    for (int nb : neighbors(b.pos)) w.enemy_b_idx_at[nb] = eidx;
                }
            }
            int excl = (b.kind == Wall ? 3 : 9);
            mark_disk_pair_u8(w.blk_r0, rb + excl, w.blk_r1, 1 + rb + excl, b.pos);

            G.mem_enemy_bldg[b.id] = b;
            G.bldg_last_seen_round[b.id] = o.round;
            if (b.team >= 0 && b.team < 8) {
                if (b.kind == Base) {
                    G.enemy_base_hp_mem[b.team] = b.hp;
                    if (b.hp > 2400) G.enemy_age_est[b.team] = std::max(G.enemy_age_est[b.team], 3);
                    else if (b.hp > 1800) G.enemy_age_est[b.team] = std::max(G.enemy_age_est[b.team], 2);
                }
                if (b.kind == Castle || b.kind == Wall) G.enemy_age_est[b.team] = std::max(G.enemy_age_est[b.team], 2);
                if (b.kind == Academy || b.kind == Cannon) G.enemy_age_est[b.team] = std::max(G.enemy_age_est[b.team], 3);
            }
            if (b.kind == Wall && b.left == 0 && valid(b.pos)) {
                for (int nb : neighbors(b.pos)) {
                    if (w.enemy_wall_adj[nb] < 2) w.enemy_wall_adj[nb]++;
                }
            }
        }
    }

    // Mark ONLY unseen remembered enemy buildings & alive enemy bases in build exclusion masks
    for (const auto& kv : G.mem_enemy_bldg) {
        if (std::find(vis_eb_ids.begin(), vis_eb_ids.end(), kv.first) != vis_eb_ids.end()) continue;
        const Building& b = kv.second;
        int rb = radius(b.kind);
        int excl = (b.kind == Wall ? 3 : 9);
        mark_disk_pair_u8(w.blk_r0, rb + excl, w.blk_r1, 1 + rb + excl, b.pos);
    }
    for (size_t t = 0; t < o.bases.size() && t < o.alive.size(); ++t) {
        if (int(t) != o.me && o.alive[t]) {
            mark_disk_pair_u8(w.blk_r0, 10, w.blk_r1, 11, o.bases[t]);
        }
    }

    // Properly normalized EMA of visible enemy unit counts (steady-state = 1.0 * count!)
    for (int k = 0; k <= Trebuchet; ++k) G.enemy_comp_ema[k] *= 0.94;
    for (int t = 0; t < 8; ++t) G.team_aggro[t] = std::max(0, G.team_aggro[t] - 1);

    for (const auto& u : o.units) {
        if (valid(u.pos)) {
            w.unit_at[u.pos] = u.id;
            w.team_at[u.pos] = u.team;
            w.blk_r0[u.pos] = 1;
            mark_disk_u8(w.blk_r1, u.pos, 1);
        }
        if (u.team == o.me) {
            w.my_units.push_back(&u);
            w.my_unit_cnt[u.kind]++;
            w.my_total_pwr += unit_power_val(u.kind, o.mask);
            if (distance(u.pos, G.my_base) <= 16) {
                w.home_def_pwr += unit_power_val(u.kind, o.mask);
            }
        } else {
            int eidx = int(w.enemy_units.size());
            w.enemy_units.push_back(&u);
            if (valid(u.pos)) w.enemy_u_idx_at[u.pos] = eidx;
            w.enemy_unit_cnt[u.kind]++;
            w.visible_enemy_pwr += unit_power_val(u.kind, 0);
            G.enemy_comp_ema[u.kind] += 0.06;
            if (u.team >= 0 && u.team < 8) {
                if (u.kind >= Knight && u.kind <= Rider) G.enemy_age_est[u.team] = std::max(G.enemy_age_est[u.team], 2);
                if (u.kind >= Gunner) G.enemy_age_est[u.team] = std::max(G.enemy_age_est[u.team], 3);
            }
            for (int nb : neighbors(u.pos)) w.adj_enemy_unit[nb] = 1;
            int ur = ranges[u.kind] + (u.kind == Knight || u.kind == Rider ? 1 : 0);
            if (ur > 0) {
                int udps = std::max(6, attackPower[u.kind] / (u.kind == Gunner || u.kind == Trebuchet ? 2 : 1));
                add_radial_danger(o, w.enemy_dps_at, u.pos, std::min(ur, 6), udps, false, false);
            }
        }
    }

    for (int p = 0; p < MAP_N; ++p) w.walkable[p] = walkableTerrain(o.tiles[p]) ? 1 : 0;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (o.alive[i] && valid(o.bases[i])) {
            w.walkable[o.bases[i]] = 0;
            for (int nb : neighbors(o.bases[i])) w.walkable[nb] = 0;
        }
    }
    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.kind == Wall && b.left == 0) continue;
        if (valid(b.pos)) {
            w.walkable[b.pos] = 0;
            if (radius(b.kind)) {
                for (int nb : neighbors(b.pos)) w.walkable[nb] = 0;
            }
        }
    }
    for (const auto& kv : G.mem_enemy_bldg) {
        const Building& b = kv.second;
        if (valid(b.pos)) {
            w.walkable[b.pos] = 0;
            if (radius(b.kind)) {
                for (int nb : neighbors(b.pos)) w.walkable[nb] = 0;
            }
        }
    }

    auto mark_fort = [&](int pos, int kind, int team, int left) {
        if (left > 0) return;
        int eage = (team >= 0 && team < 8) ? G.enemy_age_est[team] : 1;
        int rng = 0, dps = 0;
        if (kind == Castle) { rng = (eage >= 3 ? 6 : 5); dps = 56; }
        else if (kind == Tower) { rng = (eage >= 3 ? 6 : 5); dps = 20; }
        else if (kind == Cannon) { rng = 7; dps = 37; }
        else if (kind == Base && eage >= 2) { rng = 5; dps = (eage >= 3 ? 28 : 20); }
        if (rng > 0) add_radial_danger(o, w.fort_danger, pos, rng, dps, false, true, &w.walkable);
    };
    for (const Building* eb : w.enemy_bldgs) mark_fort(eb->pos, eb->kind, eb->team, eb->left);
    for (const auto& kv : G.mem_enemy_bldg) {
        const Building& b = kv.second;
        if (std::find(vis_eb_ids.begin(), vis_eb_ids.end(), b.id) == vis_eb_ids.end()) {
            mark_fort(b.pos, b.kind, b.team, b.left);
        }
    }
    for (size_t t = 0; t < o.bases.size() && t < o.alive.size(); ++t) {
        if (int(t) != o.me && o.alive[t] && (G.enemy_age_est[t] >= 2 || o.round >= 100)) {
            bool already = false;
            for (const Building* eb : w.enemy_bldgs) {
                if (eb->kind == Base && eb->team == int(t)) { already = true; break; }
            }
            if (!already) mark_fort(o.bases[t], Base, int(t), 0);
        }
    }

    std::array<int, 8> team_shrines{};
    for (const auto& s : o.sites) {
        if (s.owner >= 0 && s.owner < 8) team_shrines[s.owner]++;
    }
    w.my_shrines = (o.me >= 0 && o.me < 8) ? team_shrines[o.me] : 0;
    w.max_enemy_shrines = 0;
    w.shrine_leader_team = -1;
    w.alive_enemies = 0;
    for (size_t t = 0; t < o.alive.size() && t < 8; ++t) {
        if (int(t) != o.me && o.alive[t]) {
            w.alive_enemies++;
            if (team_shrines[t] > w.max_enemy_shrines) {
                w.max_enemy_shrines = team_shrines[t];
                w.shrine_leader_team = int(t);
            }
        }
    }

    int best_threat_d = 999;
    for (const Unit* eu : w.enemy_units) {
        int d = distance(eu->pos, G.my_base);
        if (d <= 15) {
            w.home_under_attack = true;
            w.home_threat_pwr += unit_power_val(eu->kind, 0);
            if (d <= 6 || (eu->kind == Ballista && d <= 8) || (eu->kind == Trebuchet && d <= 11)) {
                w.base_direct_danger = true;
            }
            if (eu->team >= 0 && eu->team < 8) G.team_aggro[eu->team] = std::min(100, G.team_aggro[eu->team] + 6);
            if (d < best_threat_d) {
                best_threat_d = d;
                w.home_threat_pos = eu->pos;
            }
        }
    }
    if (!w.home_under_attack) {
        for (const Unit* eu : w.enemy_units) {
            for (const Building* mb : w.my_bldgs) {
                int d = distance(eu->pos, mb->pos);
                if (d <= 6 && distance(mb->pos, G.my_base) <= 20) {
                    w.home_under_attack = true;
                    w.home_threat_pwr += unit_power_val(eu->kind, 0);
                    if (w.home_threat_pos < 0 || d < best_threat_d) {
                        best_threat_d = d;
                        w.home_threat_pos = eu->pos;
                    }
                    break;
                }
            }
        }
    }
    double home_fort_pwr = (o.age >= 2 ? 3.5 : 0.0) + w.my_bldg_done[Tower] * 2.5 +
                           w.my_bldg_done[Castle] * 7.5 + w.my_bldg_done[Cannon] * 5.0;
    w.home_emergency = w.home_under_attack && (w.home_threat_pwr > (w.home_def_pwr + home_fort_pwr) * 0.70);
    w.home_real_threat = w.home_emergency || w.base_direct_danger ||
                         (w.home_under_attack && w.home_threat_pwr >= 6.0 &&
                          w.home_threat_pwr > (w.home_def_pwr + home_fort_pwr) * 0.50);

    int best_t = -1;
    double best_score = 1e18;
    for (size_t t = 0; t < o.bases.size() && t < o.alive.size(); ++t) {
        if (int(t) == o.me || !o.alive[t]) continue;
        double sc = distance(G.my_base, o.bases[t]) * 1.0;
        if (G.is_ffa) {
            if (o.round >= 440 && team_shrines[t] >= 2) sc -= 18.0;
            if (G.enemy_base_hp_mem[t] < 1400) sc -= 14.0;
            if (G.team_aggro[t] > 20) sc -= 8.0;
        }
        if (sc < best_score) {
            best_score = sc;
            best_t = int(t);
        }
    }
    w.primary_enemy_team = best_t;
    w.primary_enemy_base = (best_t >= 0) ? o.bases[best_t] : -1;

    // Rally point: stage near closest safe shrine (in early FFA keep rally safer until army >= 8!)
    int rally_anchor = -1;
    int best_sd = 999;
    int max_rally_shrine_d = (G.is_ffa && w.alive_enemies >= 2 && int(w.my_units.size()) < 9) ? 16 : 26;
    for (const auto& s : o.sites) {
        int ds = distance(G.my_base, s.pos);
        if (s.second >= 0) ds = std::min(ds, distance(G.my_base, s.second));
        int eff_d = ds + (s.owner == o.me ? 7 : 0);
        if (ds <= max_rally_shrine_d && eff_d < best_sd) {
            best_sd = eff_d;
            rally_anchor = (s.second >= 0 && distance(G.my_base, s.second) < distance(G.my_base, s.pos)) ? s.second : s.pos;
        }
    }
    int best_r = G.my_base;
    double best_rs = -1e18;
    if (rally_anchor >= 0 && !w.home_under_attack) {
        int ax = px(rally_anchor), ay = py(rally_anchor);
        int rx0 = std::max(0, ax - 5), rx1 = std::min(MAP_W - 1, ax + 5);
        int ry0 = std::max(0, ay - 5), ry1 = std::min(MAP_H - 1, ay + 5);
        for (int y = ry0; y <= ry1; ++y) {
            int row = y * MAP_W;
            for (int x = rx0; x <= rx1; ++x) {
                int p = row + x;
                if (!w.walkable[p] || w.fort_danger[p] > 0) continue;
                int da = distance(p, rally_anchor);
                if (da > 4) continue;
                double rs = -da * 2.5 - distance(p, G.my_base) * 0.3;
                if (o.tiles[p] == '^') rs += 5.0;
                if (rs > best_rs) { best_rs = rs; best_r = p; }
            }
        }
    }
    if (best_rs < -1e17) {
        int goal_dir = w.primary_enemy_base >= 0 ? w.primary_enemy_base : G.my_base;
        int bx = px(G.my_base), by = py(G.my_base);
        int rx0 = std::max(0, bx - 15), rx1 = std::min(MAP_W - 1, bx + 15);
        int ry0 = std::max(0, by - 14), ry1 = std::min(MAP_H - 1, by + 14);
        for (int y = ry0; y <= ry1; ++y) {
            int row = y * MAP_W;
            for (int x = rx0; x <= rx1; ++x) {
                int p = row + x;
                if (!w.walkable[p] || w.fort_danger[p] > 0) continue;
                int dh = distance(p, G.my_base);
                if (dh < 5 || dh > 13) continue;
                double rs = -distance(p, goal_dir) * 1.5 - std::abs(dh - 8) * 0.8;
                if (o.tiles[p] == '^') rs += 4.0;
                if (rs > best_rs) { best_rs = rs; best_r = p; }
            }
        }
    }
    w.rally_pos = best_r;

    // Defensive hold anchor: near our Castle/Base when regrouping against superior local enemy
    int def_anchor = G.my_base;
    for (const Building* b : w.my_bldgs) {
        if (b->kind == Castle && b->left == 0) { def_anchor = b->pos; break; }
    }
    w.defend_hold_pos = def_anchor;
}

inline void run_macro(const Obs& o, WorldView& w, Commands& c,
                      int& budget_money, int& budget_pop) {
    auto can_order = [&](int need = 1) { return int(c.orders.size()) + need <= 512; };
    auto do_build = [&](int kind, int pos, int ore = -1) -> bool {
        if (!can_order(1)) return false;
        if (!can_build_fast(o, w, kind, pos, ore, budget_money)) return false;
        int idx = int(c.orders.size());
        c.build(kind, pos, ore);
        G.last_turn_builds.push_back({idx, kind, pos, ore});
        budget_money -= prices[kind];
        int rk = radius(kind);
        mark_disk_u8(w.blk_r0, pos, rk == 0 ? 0 : 2);
        mark_disk_u8(w.blk_r1, pos, rk == 0 ? 2 : 3);
        if (valid(ore)) w.ore_taken[ore] = 1;
        if (valid(pos)) {
            w.walkable[pos] = 0;
            if (rk) {
                for (int nb : neighbors(pos)) w.walkable[nb] = 0;
            }
        }
        w.my_bldg_cnt[kind]++;
        return true;
    };

    int total_units = int(w.my_units.size());
    int my_combat = total_units - w.my_unit_cnt[Scout] - w.my_unit_cnt[Medic];

    int min_army_floor = 0;
    if (o.age == 1) min_army_floor = std::min(10, 3 + o.round / 9);
    else if (o.age == 2) min_army_floor = G.is_ffa ? 17 : 14;
    else min_army_floor = G.is_ffa ? 22 : 18;

    bool army_healthy = (total_units >= min_army_floor) && !w.home_real_threat;
    bool producers_ready = (w.my_bldg_done[Barracks] + w.my_bldg_done[Castle] > 0);

    // Helper: pick next unresearched tech (skipping currently-researching tech if asked)
    auto pick_next_tech = [&](int skip_tech) -> int {
        std::array<int, 3> order = {Powder, Veterans, Mining};
        if (w.active_collectors >= 6 && o.round < 520 && !w.home_real_threat && w.visible_enemy_pwr < 28.0) {
            order = {Mining, Powder, Veterans};
        }
        for (int t : order) {
            if (t == skip_tech) continue;
            if (!(o.mask & (1 << t))) return t;
        }
        return -1;
    };

    int nt = pick_next_tech(o.research);

    // 1. Trigger Age Upgrades & Research immediately if affordable
    bool want_age2 = (o.age == 1 && o.upgrade == 0 && !w.home_emergency && !w.base_direct_danger &&
                      w.my_bldg_cnt[Barracks] >= 1 &&
                      ((w.my_bldg_cnt[Collector] >= 4 && total_units >= 6 && !w.home_real_threat) ||
                       (o.round >= 48 && total_units >= 6 && !w.home_real_threat) ||
                       (o.round >= 72 && total_units >= 8)));
    bool want_age3 = (o.age == 2 && o.upgrade == 0 && w.my_bldg_done[Castle] >= 1 &&
                      !w.home_emergency && !w.base_direct_danger &&
                      ((my_combat >= (G.is_ffa ? 16 : 13) && !w.home_real_threat) ||
                       (o.round >= 150 && my_combat >= 10 && !w.home_real_threat) ||
                       (o.round >= 190 && total_units >= 12) ||
                       (G.started_age2 && o.round >= 65 && my_combat >= 13 && !w.home_real_threat)));

    if (want_age2 && budget_money >= 280 && can_order(1)) {
        c.upgrade();
        budget_money -= 280;
        want_age2 = false;
    } else if (want_age3 && budget_money >= 520 && can_order(1)) {
        c.upgrade();
        budget_money -= 520;
        want_age3 = false;
    }

    if (o.age >= 3 && o.research < 0 && nt >= 0 && w.my_bldg_done[Academy] >= 1 &&
        o.can_research(nt) && budget_money >= tech_price(nt) && can_order(1)) {
        c.research(nt);
        budget_money -= tech_price(nt);
        nt = pick_next_tech(nt);
    }

    // 2. Scan candidate ores (O(num_ores * 6) — super fast!)
    struct OreCand {
        int ore_pos;
        int best_nb;
        int bridge_target;
        int min_ext_gap;
        bool rich;
        int d_home;
        double score;
    };
    std::vector<OreCand> buildable_ores;
    std::vector<OreCand> bridge_ores;

    for (const auto& m : o.ores) {
        if (!valid(m.pos) || m.left == 0 || m.owner >= 0) continue;
        if (w.ore_taken[m.pos] || G.bad_ore_until[m.pos] >= o.round) continue;

        int dh = distance(m.pos, G.my_base);
        int de = 999;
        for (size_t t = 0; t < o.bases.size() && t < o.alive.size(); ++t) {
            if (int(t) != o.me && o.alive[t]) {
                de = std::min(de, distance(m.pos, o.bases[t]));
            }
        }
        if (dh > de + 4 && o.round < 190) continue;
        if (dh > de + 12 && o.round < 340 && w.active_collectors >= 6) continue;

        bool enemy_near = false;
        for (const Unit* eu : w.enemy_units) {
            if (distance(eu->pos, m.pos) <= 6) { enemy_near = true; break; }
        }
        if (enemy_near) continue;

        int best_nb = -1;
        double best_nbs = -1e18;
        int bridge_nb = -1;
        int best_gap = 999;

        for (int nb : neighbors(m.pos)) {
            if (w.fort_danger[nb] > 0 || G.bad_build_until[nb] >= o.round) continue;
            if (can_build_fast(o, w, Collector, nb, m.pos, budget_money, true)) {
                double ns = -distance(nb, G.my_base) * 0.4;
                if (w.primary_enemy_base >= 0) ns += distance(nb, w.primary_enemy_base) * 0.5;
                if (ns > best_nbs) { best_nbs = ns; best_nb = nb; }
            } else if (G.land_r0[nb] && !G.site_blk_r0[nb] && !w.blk_r0[nb] && !w.ext_r0[nb]) {
                int mg = 999;
                for (const Building* b : w.my_bldgs) {
                    if (extends(b->kind)) {
                        mg = std::min(mg, distance(nb, b->pos) - radius(b->kind));
                    }
                }
                if (mg < best_gap) {
                    best_gap = mg;
                    bridge_nb = nb;
                }
            }
        }

        bool rich = (o.tiles[m.pos] == '*');
        double sc = (rich ? 22.0 : 0.0) - dh * 1.45 + std::min(de, 32) * 0.45;
        int max_bridge_dh = (o.round >= 240 || w.active_collectors < 6) ? 42 : 30;
        if (best_nb >= 0) {
            buildable_ores.push_back({m.pos, best_nb, -1, 0, rich, dh, sc});
        } else if (bridge_nb >= 0 && best_gap > 5 && best_gap <= 24 && dh <= max_bridge_dh) {
            bridge_ores.push_back({m.pos, -1, bridge_nb, best_gap, rich, dh, sc - best_gap * 1.2});
        }
    }
    auto cmp_ore = [](const OreCand& a, const OreCand& b) { return a.score > b.score; };
    std::sort(buildable_ores.begin(), buildable_ores.end(), cmp_ore);
    std::sort(bridge_ores.begin(), bridge_ores.end(), cmp_ore);

    // 3. Determine Top-Priority Macro Savings Goal (NEVER starve army below floor!)
    int save_reserve = 0;
    int ws_pos = -1;
    int academy_left = 999;
    for (const Building* b : w.my_bldgs) {
        if (b->kind == Workshop) ws_pos = b->pos;
        if (b->kind == Academy) academy_left = std::min(academy_left, b->left);
    }

    int max_cap = max_cap_for_age(o.age);
    int bldg_pop_in_prog = (w.my_bldg_cnt[Barracks] - w.my_bldg_done[Barracks]) * 10 +
                           (w.my_bldg_cnt[Castle] - w.my_bldg_done[Castle]) * 15;
    bool need_pop_cap = (o.cap + bldg_pop_in_prog < max_cap) && (o.pop + 6 >= o.cap + bldg_pop_in_prog);
    int prefer_front = (w.primary_enemy_base >= 0) ? w.primary_enemy_base : G.my_base;

    // Dynamic exact pre-save turn calculation (hits Castle/Academy/Techs on TURN 0 -> academy_idle = 0!)
    int est_inc = std::max(10, o.income);
    auto turns_to_save = [&](int cost) -> int {
        int deficit = std::max(0, cost - o.money);
        return (deficit + est_inc - 1) / est_inc + 2;
    };

    // Track whether the active save goal should strictly pause lower-priority training
    bool strict_save = false;
    if (!w.home_emergency) {
        // A: First Barracks (Turn 1!)
        if (w.my_bldg_cnt[Barracks] == 0 && w.my_bldg_cnt[Castle] == 0) {
            save_reserve = prices[Barracks];
            strict_save = true;
        }
        // B: Early initial collectors (or Turn-1 bridging Beacon!) BEFORE first barracks even finishes!
        else if (!producers_ready && !buildable_ores.empty()) {
            save_reserve = prices[Collector];
            strict_save = true;
        }
        else if (!producers_ready && buildable_ores.empty() && !bridge_ores.empty() &&
                 bridge_ores[0].d_home <= 18 && (w.my_bldg_cnt[Beacon] - w.my_bldg_done[Beacon]) == 0) {
            save_reserve = prices[Beacon];
            strict_save = true;
        }
        // C: Proactive Pop Cap (always reserve so we never hit pop_full!)
        else if (need_pop_cap) {
            bool want_c = (o.age >= 2 && w.my_bldg_cnt[Castle] < 3 && o.income >= 24 && army_healthy);
            int k_pop = want_c ? Castle : Barracks;
            if (find_build_spot(o, w, k_pop, G.my_base, 4, 34, prefer_front, -1, budget_money, false, true, true) >= 0) {
                save_reserve = prices[k_pop];
                strict_save = true;
            }
        }
        // D: Academy right upon Age 3 (dynamic pre-save before Age 3 upgrade completes!)
        else if ((o.age >= 3 && w.my_bldg_cnt[Academy] == 0 && total_units >= 8) ||
                 (o.age == 2 && o.upgrade > 0 && o.upgrade <= std::min(16, turns_to_save(prices[Academy])) && total_units >= 8)) {
            if (o.age < 3 || find_build_spot(o, w, Academy, G.my_base, 4, 24, G.my_base, prefer_front, budget_money, false, true, true) >= 0) {
                save_reserve = prices[Academy];
                strict_save = true;
            }
        }
        // E: Zero-idle Research (dynamic pre-save before Academy/current research finishes!)
        else if (o.age >= 3 && nt >= 0 && !(w.home_emergency && w.base_direct_danger) &&
                 ((o.research < 0 && academy_left <= std::min(18, turns_to_save(tech_price(nt)))) ||
                  (o.research >= 0 && o.left <= std::min(18, turns_to_save(tech_price(nt))))) &&
                 total_units >= 8) {
            save_reserve = tech_price(nt);
            strict_save = true;
        }
        // F: First Castle upon Age 2 (dynamic pre-save before Age 2 upgrade completes!)
        else if ((o.age >= 2 && w.my_bldg_cnt[Castle] == 0 && total_units >= 7) ||
                 (o.age == 1 && o.upgrade > 0 && o.upgrade <= std::min(18, turns_to_save(prices[Castle])) && total_units >= 7)) {
            if (o.age < 2 || find_build_spot(o, w, Castle, G.my_base, 4, 24, prefer_front, -1, budget_money, true, true, true) >= 0) {
                save_reserve = prices[Castle];
                strict_save = true;
            }
        }
        // G: Early fast Collectors (first 4 total, then prioritize Age 2 before Collector 5+!)
        else if (!buildable_ores.empty() && !w.home_real_threat &&
                 (w.my_bldg_cnt[Collector] < 4 ||
                  (!want_age2 && (w.active_collectors < 5 || army_healthy || (buildable_ores[0].rich && total_units >= 5))))) {
            save_reserve = prices[Collector];
            strict_save = (total_units >= 4);
        }
        // G2: Early Bridging Beacon when nearby ores need a bridge (fixes highland/wetlands/gold_rush!)
        else if (!bridge_ores.empty() && buildable_ores.empty() && w.my_bldg_cnt[Collector] < 4 &&
                 !w.home_real_threat && (w.my_bldg_cnt[Beacon] - w.my_bldg_done[Beacon]) == 0 &&
                 w.my_bldg_cnt[Beacon] < 14 && (total_units >= 3 || bridge_ores[0].d_home <= 16)) {
            save_reserve = prices[Beacon];
            strict_save = true;
        }
        // H: Age 2 Upgrade (hits Age 2 ~R85-R98 with healthy army!)
        else if (want_age2 && total_units >= 6) {
            save_reserve = 280;
            strict_save = true;
        }
        // I: Age 3 Upgrade (don't fall behind in Age 3 past R190 if we have >= 12 units & Castle!)
        else if (want_age3 && (army_healthy || (o.round >= 190 && total_units >= 12))) {
            save_reserve = 520;
            strict_save = true;
        }
        // J: Workshop (huge production multiplier!)
        else if (w.my_bldg_cnt[Workshop] == 0 && army_healthy &&
                 (w.my_bldg_cnt[Collector] >= 4 || o.age >= 2)) {
            if (find_build_spot(o, w, Workshop, G.my_base, 4, 18, G.my_base, -1, budget_money, false, true, true) >= 0) {
                save_reserve = prices[Workshop];
                strict_save = true;
            }
        }
        // K: Bridging Beacon toward unreached ores when army is healthy
        else if (!bridge_ores.empty() && army_healthy &&
                 (w.my_bldg_cnt[Beacon] - w.my_bldg_done[Beacon]) == 0 &&
                 w.my_bldg_cnt[Beacon] < 14 && (w.active_collectors < 10 || bridge_ores[0].rich)) {
            save_reserve = prices[Beacon];
            strict_save = true;
        }
    }

    // 4. Execute Buildings
    // 4a. First Barracks
    if (w.my_bldg_cnt[Barracks] == 0 && w.my_bldg_cnt[Castle] == 0 && budget_money >= prices[Barracks]) {
        int spot = find_build_spot(o, w, Barracks, G.my_base, 4, 10, prefer_front, -1, budget_money, false);
        if (spot < 0) spot = find_build_spot(o, w, Barracks, G.my_base, 4, 24, prefer_front, -1, budget_money, false);
        if (spot >= 0) do_build(Barracks, spot);
    }

    // 4b. Academy in Age 3 (safely behind Base!)
    if (o.age >= 3 && w.my_bldg_cnt[Academy] == 0 && budget_money >= prices[Academy] &&
        (budget_money - prices[Academy] >= save_reserve || save_reserve == prices[Academy])) {
        int spot = find_build_spot(o, w, Academy, G.my_base, 4, 12, G.my_base, prefer_front, budget_money, false);
        if (spot < 0) spot = find_build_spot(o, w, Academy, G.my_base, 4, 26, G.my_base, prefer_front, budget_money, false);
        if (spot >= 0 && do_build(Academy, spot) && save_reserve == prices[Academy]) save_reserve = 0;
    }

    // 4c. Castles (1 asap in Age 2, 2nd when rich/pop needed, 3rd in Age 3 rich!)
    int target_castles = 0;
    if (o.age >= 2) {
        target_castles = 1;
        if (o.age >= 3 || o.income >= 28 || (need_pop_cap && o.income >= 24)) target_castles = 2;
        if (o.age >= 3 && (o.income >= 36 || need_pop_cap)) target_castles = 3;
    }
    if (o.age >= 2 && w.my_bldg_cnt[Castle] < target_castles && budget_money >= prices[Castle]) {
        bool first_c = (w.my_bldg_cnt[Castle] == 0);
        if (first_c || save_reserve == prices[Castle] || budget_money - prices[Castle] >= save_reserve) {
            int spot = -1;
            if (ws_pos >= 0) {
                spot = find_build_spot(o, w, Castle, ws_pos, 4, 5, prefer_front, -1, budget_money, true);
            }
            if (spot < 0) {
                spot = find_build_spot(o, w, Castle, G.my_base, 4, 13, prefer_front, -1, budget_money, true);
            }
            if (spot < 0) {
                spot = find_build_spot(o, w, Castle, G.my_base, 4, 34, prefer_front, -1, budget_money, true);
            }
            if (spot >= 0 && do_build(Castle, spot) && save_reserve == prices[Castle]) save_reserve = 0;
        }
    }

    // 4d. Collectors
    int col_built = 0;
    for (const auto& oc : buildable_ores) {
        if (col_built >= 3 || budget_money < prices[Collector]) break;
        bool can_spend_col = (save_reserve == prices[Collector]) ||
                             (!producers_ready) ||
                             (budget_money - prices[Collector] >= save_reserve);
        if (!can_spend_col) break;
        if (w.home_emergency && w.my_bldg_cnt[Collector] >= 3) break;
        if (do_build(Collector, oc.best_nb, oc.ore_pos)) {
            col_built++;
            if (save_reserve == prices[Collector]) save_reserve = 0;
        }
    }

    // 4e. Bridging Beacon toward unreached ores
    int beacons_in_prog = w.my_bldg_cnt[Beacon] - w.my_bldg_done[Beacon];
    if (!bridge_ores.empty() && beacons_in_prog == 0 && w.my_bldg_cnt[Beacon] < 14 &&
        !w.home_real_threat && budget_money >= prices[Beacon] &&
        (save_reserve == prices[Beacon] || budget_money - prices[Beacon] >= save_reserve)) {
        const OreCand& target_oc = bridge_ores[0];
        int best_bp = -1;
        int best_bd = target_oc.min_ext_gap;
        double best_tie = -1e18;
        int tx = px(target_oc.bridge_target), ty = py(target_oc.bridge_target);
        int x0 = std::max(0, tx - 20), x1 = std::min(MAP_W - 1, tx + 20);
        int y0 = std::max(0, ty - 20), y1 = std::min(MAP_H - 1, ty + 20);
        for (int y = y0; y <= y1; ++y) {
            int row = y * MAP_W;
            for (int x = x0; x <= x1; ++x) {
                int p = row + x;
                if (w.fort_danger[p] > 0) continue;
                int d_nb = distance(p, target_oc.bridge_target);
                if (d_nb >= best_bd) continue;
                if (!can_build_fast(o, w, Beacon, p, -1, budget_money)) continue;
                double tie = (o.tiles[p] == '^' ? 3.0 : 0.0) - distance(p, G.my_base) * 0.1;
                if (d_nb < best_bd || (d_nb == best_bd && tie > best_tie)) {
                    best_bd = d_nb;
                    best_tie = tie;
                    best_bp = p;
                }
            }
        }
        if (best_bp >= 0 && do_build(Beacon, best_bp) && save_reserve == prices[Beacon]) save_reserve = 0;
    }

    // 4f. Workshop near Barracks/Castle
    if (w.my_bldg_cnt[Workshop] == 0 && (w.my_bldg_cnt[Barracks] >= 1 || w.my_bldg_cnt[Castle] >= 1) &&
        (w.my_bldg_cnt[Collector] >= 4 || o.age >= 2) && !w.home_real_threat &&
        budget_money >= prices[Workshop] &&
        (save_reserve == prices[Workshop] || budget_money - prices[Workshop] >= save_reserve)) {
        int anchor = G.my_base;
        for (const Building* b : w.my_bldgs) {
            if (b->kind == Castle) { anchor = b->pos; break; }
            if (b->kind == Barracks) anchor = b->pos;
        }
        int spot = find_build_spot(o, w, Workshop, anchor, 4, 5, G.my_base, prefer_front, budget_money, false);
        if (spot < 0) spot = find_build_spot(o, w, Workshop, G.my_base, 4, 14, anchor, -1, budget_money, false);
        if (spot >= 0 && do_build(Workshop, spot)) {
            ws_pos = spot;
            if (save_reserve == prices[Workshop]) save_reserve = 0;
        }
    }

    // 4g. Barracks for pop cap or early Age 1 production (wide search fallback up to dist 34!)
    int target_barracks = (o.age == 1 && (o.income >= 10 || o.money >= 130) &&
                           (w.my_bldg_cnt[Collector] >= 2 || o.round >= 25)) ? 2 : 1;
    if (need_pop_cap && !(o.age >= 2 && w.my_bldg_cnt[Castle] < 3 && o.income >= 24 && army_healthy)) {
        target_barracks = std::max(target_barracks, w.my_bldg_cnt[Barracks] + 1);
    }
    if (w.my_bldg_cnt[Barracks] < target_barracks && budget_money >= prices[Barracks] &&
        (need_pop_cap || budget_money - prices[Barracks] >= save_reserve)) {
        int spot = -1;
        if (ws_pos >= 0) {
            spot = find_build_spot(o, w, Barracks, ws_pos, 4, 5, prefer_front, -1, budget_money, false);
        }
        if (spot < 0) spot = find_build_spot(o, w, Barracks, G.my_base, 4, 14, prefer_front, -1, budget_money, false);
        if (spot < 0) spot = find_build_spot(o, w, Barracks, G.my_base, 4, 34, prefer_front, -1, budget_money, false);
        if (spot >= 0 && do_build(Barracks, spot) && save_reserve == prices[Barracks]) save_reserve = 0;
    }

    // 4h. Defensive Towers & Cannons (highland priority!)
    int target_towers = (G.is_ffa ? 2 : 1) + (w.home_emergency ? 1 : 0);
    if (w.my_bldg_cnt[Tower] < target_towers && producers_ready && total_units >= 4 &&
        (w.home_emergency || (o.round >= 45 && w.my_bldg_cnt[Collector] >= 4 && army_healthy)) &&
        budget_money >= prices[Tower] &&
        (w.home_emergency || budget_money - prices[Tower] >= save_reserve)) {
        int pref = (w.home_threat_pos >= 0) ? w.home_threat_pos : prefer_front;
        int spot = find_build_spot(o, w, Tower, G.my_base, 3, 9, pref, -1, budget_money, true);
        if (spot >= 0) do_build(Tower, spot);
    }
    int target_cannons = G.is_ffa ? 3 : 2;
    if (o.unlocked(Cannon) && w.my_bldg_cnt[Cannon] < target_cannons &&
        budget_money >= prices[Cannon] &&
        (w.home_emergency || budget_money - prices[Cannon] >= save_reserve)) {
        int pref = (w.home_threat_pos >= 0) ? w.home_threat_pos : prefer_front;
        int spot = find_build_spot(o, w, Cannon, G.my_base, 4, 12, pref, -1, budget_money, true);
        if (spot >= 0) do_build(Cannon, spot);
    }

    // 4i. Forward vision/build expansion & late-game surplus Castles/Cannons!
    if (o.age >= 2 && budget_money >= 340 && save_reserve == 0 && !w.home_real_threat &&
        w.my_bldg_cnt[Castle] >= 1 && beacons_in_prog == 0 && w.my_bldg_cnt[Beacon] < 14) {
        int target_fwd = w.rally_pos >= 0 ? w.rally_pos : prefer_front;
        int spot = find_build_spot(o, w, Beacon, target_fwd, 2, 16, target_fwd, -1, budget_money, true);
        if (spot >= 0) {
            bool far_from_own_beacon = true;
            for (const Building* b : w.my_bldgs) {
                if (b->kind == Beacon && distance(b->pos, spot) <= 7) { far_from_own_beacon = false; break; }
            }
            if (far_from_own_beacon) do_build(Beacon, spot);
        }
    }
    if (o.age >= 3 && budget_money >= 520 && save_reserve == 0 && !w.home_real_threat) {
        if (w.my_bldg_cnt[Castle] < 5 && budget_money >= prices[Castle]) {
            int spot = find_build_spot(o, w, Castle, G.my_base, 8, 36, prefer_front, -1, budget_money, true);
            if (spot >= 0) do_build(Castle, spot);
        }
        if (o.unlocked(Cannon) && w.my_bldg_cnt[Cannon] < 6 && budget_money >= prices[Cannon]) {
            int spot = find_build_spot(o, w, Cannon, G.my_base, 8, 36, prefer_front, -1, budget_money, true);
            if (spot >= 0) do_build(Cannon, spot);
        }
    }

    // 5. Smart Counter-Aware Unit Production
    std::vector<const Building*> producers;
    for (const Building* b : w.my_bldgs) {
        if (b->left == 0 && (b->kind == Castle || b->kind == Barracks) && b->queue < 5) {
            producers.push_back(b);
        }
    }
    std::sort(producers.begin(), producers.end(), [&](const Building* a, const Building* b) {
        if ((a->kind == Castle) != (b->kind == Castle)) return a->kind == Castle;
        bool aws = (ws_pos >= 0 && distance(a->pos, ws_pos) <= 5);
        bool bws = (ws_pos >= 0 && distance(b->pos, ws_pos) <= 5);
        if (aws != bws) return aws;
        return a->queue < b->queue;
    });

    std::array<int, 21> eff_cnt = w.my_unit_cnt;
    for (const Building* b : w.my_bldgs) {
        if (b->training >= 0 && b->training < 21) eff_cnt[b->training]++;
    }

    auto eff_e = [&](int k) -> double {
        return std::max(double(w.enemy_unit_cnt[k]), G.enemy_comp_ema[k]);
    };
    double e_kn = eff_e(Knight);
    double e_cav = e_kn + eff_e(Rider);
    double e_rng = eff_e(Archer) + eff_e(Rider);
    double e_gun = eff_e(Gunner);
    double e_spr = eff_e(Spear);
    double e_siege = eff_e(Ballista) + eff_e(Trebuchet);
    bool enemy_has_forts = (!w.enemy_bldgs.empty() || !G.mem_enemy_bldg.empty() || o.round >= 110);

    auto choose_unit = [&]() -> int {
        int total_u = 0;
        for (int k = Spear; k <= Trebuchet; ++k) total_u += eff_cnt[k];

        // Early Scout 1 (or replacement if lost early and < 2 shrines!)
        if (eff_cnt[Scout] == 0 && o.round < 260 && (total_u < 20 || w.my_shrines < 2) && !w.home_emergency) return Scout;

        int bio_cnt = eff_cnt[Spear] + eff_cnt[Shield] + eff_cnt[Archer] + eff_cnt[Knight] + eff_cnt[Rider] + eff_cnt[Gunner];
        int want_med = std::min(8, bio_cnt / 6);
        if (bio_cnt >= 5 && eff_cnt[Medic] < want_med) return Medic;

        // Hard-counter enemy Knight floods, while NOT feeding Spears into massive Archer walls!
        int want_anti_kn_spears = 0;
        if (e_kn >= 2.0) {
            if (e_rng >= 4.0) {
                want_anti_kn_spears = std::min(total_u / 3, int(std::ceil(e_kn * 1.3)) + 1);
            } else {
                want_anti_kn_spears = std::min(int(total_u * 0.50) + 2, int(std::ceil(e_kn * 2.0)) + 2);
            }
        } else if (e_cav >= 2.0 && e_rng < 4.5) {
            want_anti_kn_spears = std::min(total_u / 4 + 1, int(std::ceil(e_cav * 1.2)) + 1);
        }
        if (e_gun >= 3.0) want_anti_kn_spears = std::min(want_anti_kn_spears, total_u / 5);

        // Shields soak massive Archer damage (halves normal ranged dmg!) unless enemy has Gunners
        int want_anti_rng_shields = (e_rng >= 3.0 && e_gun < 1.5)
            ? std::min({10, total_u / 3 + 1, int(std::ceil(e_rng * 0.7)) + 2})
            : 0;

        if (o.age >= 3) {
            int want_treb = std::min(6, std::max(2, total_u / 10));
            if (enemy_has_forts && total_u >= 11 && !w.home_emergency &&
                eff_cnt[Trebuchet] < want_treb && budget_pop + 2 <= o.cap) {
                return Trebuchet;
            }
            if (want_anti_rng_shields > 0 && eff_cnt[Shield] < want_anti_rng_shields) return Shield;
            if (want_anti_kn_spears > 0 && eff_cnt[Spear] < want_anti_kn_spears) return Spear;
            if (o.unlocked(Gunner)) {
                int want_kn = std::max(5, int(total_u * 0.34) + int(e_gun * 1.3) + int(e_siege * 1.5));
                if (eff_cnt[Knight] < want_kn) return Knight;
                if (eff_cnt[Gunner] < int(total_u * 0.46) + 2) return Gunner;
                if (eff_cnt[Rider] < total_u / 6) return Rider;
                return Knight;
            }
            // Ballistas shred clustered Archers/Spears even in home defense before Powder finishes!
            if (eff_cnt[Ballista] < 3 && total_u >= 10) return Ballista;
            if (eff_cnt[Knight] <= eff_cnt[Rider] + 2 + int(e_siege)) return Knight;
            return Rider;
        }

        if (o.age == 2) {
            bool heavy_foot_siege = (e_rng + e_spr >= 6.0);
            int want_bal = (enemy_has_forts || heavy_foot_siege) ? std::min(4, std::max(1, total_u / 7)) : 0;
            if (total_u >= 8 && eff_cnt[Ballista] < want_bal) return Ballista;
            if (want_anti_rng_shields > 0 && eff_cnt[Shield] < want_anti_rng_shields) return Shield;
            if (want_anti_kn_spears > 0 && eff_cnt[Spear] < want_anti_kn_spears) return Spear;
            if (e_spr >= 3.0 && eff_cnt[Rider] < eff_cnt[Knight] + 2) return Rider;
            if (eff_cnt[Knight] * 10 <= total_u * 4 + 10 + int(e_siege * 10)) return Knight;
            return Rider;
        }

        // Age 1: Counter-aware Shield + Spear + Archer
        if (want_anti_rng_shields > 0 && eff_cnt[Shield] < want_anti_rng_shields) return Shield;
        if (want_anti_kn_spears > 0 && eff_cnt[Spear] < want_anti_kn_spears) return Spear;
        if (eff_cnt[Shield] * 3 < total_u + 1) return Shield;
        if (eff_cnt[Archer] * 3 < total_u + 1) return Archer;
        if (total_u >= 11 && eff_cnt[Sapper] < 2 && !w.home_emergency) return Sapper;
        return Spear;
    };

    for (const Building* b : producers) {
        if (!can_order(1)) break;
        int max_q = (b->kind == Castle ? 2 : (budget_money >= 150 && save_reserve == 0 ? 2 : 1));
        if (budget_money > 400) max_q = 3;
        if (b->queue >= max_q) continue;

        int kind = choose_unit();
        if (!o.unlocked(kind)) kind = Spear;
        int w_pop = weight(kind);
        if (budget_pop + w_pop > o.cap) {
            if (w_pop == 2 && budget_pop + 1 <= o.cap) {
                kind = o.unlocked(Gunner) ? Gunner : (o.age >= 2 ? Knight : Spear);
                w_pop = 1;
            } else {
                continue;
            }
        }
        bool allow_spend = w.home_emergency || w.home_real_threat ||
                           (!strict_save && total_units < min_army_floor);
        if (!allow_spend && save_reserve > 0 && budget_money - prices[kind] < save_reserve) {
            continue;
        }
        if (budget_money >= prices[kind]) {
            c.train(b->id, kind);
            budget_money -= prices[kind];
            budget_pop += w_pop;
            eff_cnt[kind]++;
            total_units++;
        }
    }
}

inline void run_tactics(const Obs& o, const WorldView& w, Commands& c) {
    auto can_order = [&](int need = 1) { return int(c.orders.size()) + need <= 512; };

    const int num_my = int(w.my_units.size());
    const int num_eu = int(w.enemy_units.size());
    const int num_eb = int(w.enemy_bldgs.size());

    std::vector<int> rem_u_hp(num_eu);
    for (int i = 0; i < num_eu; ++i) rem_u_hp[i] = w.enemy_units[i]->hp;

    std::vector<int> rem_b_hp(num_eb);
    for (int i = 0; i < num_eb; ++i) rem_b_hp[i] = w.enemy_bldgs[i]->hp;

    auto apply_splash = [&](int atk_kind, int center_pos) {
        int sp = 0;
        if (atk_kind == Ballista) sp = veteranStat(Ballista, 11, o.mask);
        else if (atk_kind == Trebuchet) sp = 24;
        else if (atk_kind == Cannon) sp = 16;
        if (sp <= 0 || !valid(center_pos)) return;
        for (int nb : neighbors(center_pos)) {
            int eui = w.enemy_u_idx_at[nb];
            if (eui >= 0 && rem_u_hp[eui] > 0) rem_u_hp[eui] -= sp;
            if (atk_kind == Trebuchet) {
                int ebi = w.enemy_b_idx_at[nb];
                if (ebi >= 0 && rem_b_hp[ebi] > 0 && w.enemy_bldgs[ebi]->kind == Wall) {
                    rem_b_hp[ebi] -= 65;
                }
            }
        }
    };

    // 1. Building Focus-Fire Targeting (Castles, Towers, Cannons, Age 2/3 Base)
    for (const Building* b : w.my_bldgs) {
        if (!can_order(1)) break;
        if (b->left > 0 || b->ready > 0) continue;
        if (!is_fort_bldg(b->kind)) continue;
        int rng = effective_range(b->kind, o.mask, o.age);
        if (rng <= 0) continue;
        int best_idx = -1;
        double best_sc = -1e18;
        int best_dmg = 0;
        for (int i = 0; i < num_eu; ++i) {
            int rhp = rem_u_hp[i];
            if (rhp <= 0) continue;
            const Unit* eu = w.enemy_units[i];
            int d = distance(b->pos, eu->pos);
            if (d > rng) continue;
            int dmg = estimate_damage_unit(o, b->kind, b->pos, o.mask, *eu, w.enemy_wall_adj);
            double tw_main = unit_threat_weight(eu->kind);
            if (eu->kind == Sapper && distance(eu->pos, b->pos) <= 4) tw_main += 1.0;
            double sc = dmg * tw_main * 2.2;
            if (dmg >= rhp) sc += 170.0 * tw_main;
            else sc += (1.0 - double(rhp) / std::max(1, health[eu->kind])) * 45.0;
            if (b->kind == Cannon) {
                for (int nb : neighbors(eu->pos)) {
                    int eui = w.enemy_u_idx_at[nb];
                    if (eui >= 0 && rem_u_hp[eui] > 0) {
                        double tw = unit_threat_weight(w.enemy_units[eui]->kind);
                        sc += 16.0 * tw * 1.8 + (rem_u_hp[eui] <= 16 ? 120.0 * tw : 0.0);
                    }
                }
            }
            if (sc <= best_sc) continue;
            if (!has_direct_los(o, b->pos, eu->pos, true)) continue;
            best_sc = sc;
            best_idx = i;
            best_dmg = dmg;
        }
        if (best_idx >= 0) {
            c.attack(b->id, w.enemy_units[best_idx]->id);
            rem_u_hp[best_idx] -= best_dmg;
            if (b->kind == Cannon) apply_splash(Cannon, w.enemy_units[best_idx]->pos);
        }
    }

    // Fast O(6) melee target picker (for Knights, Spears, Shields, Sappers, Scouts)
    auto pick_target_melee = [&](const Unit& u, int from_pos, bool& is_unit_target, int& out_idx, int& out_dmg) -> int {
        int best_id = -1;
        double best_sc = -1e18;
        is_unit_target = true;
        out_idx = -1;
        out_dmg = 0;
        for (int nb : neighbors(from_pos)) {
            int eui = w.enemy_u_idx_at[nb];
            if (eui >= 0 && rem_u_hp[eui] > 0) {
                const Unit* eu = w.enemy_units[eui];
                int rhp = rem_u_hp[eui];
                int dmg = estimate_damage_unit(o, u.kind, from_pos, o.mask, *eu, w.enemy_wall_adj);
                double sc = dmg * unit_threat_weight(eu->kind) * 2.5;
                if (dmg >= rhp) sc += 220.0 * unit_threat_weight(eu->kind);
                else sc += (1.0 - double(rhp) / std::max(1, health[eu->kind])) * 55.0;
                if (u.kind == Knight && eu->kind == Spear) sc *= 0.55;
                if (sc > best_sc) {
                    best_sc = sc;
                    best_id = eu->id;
                    is_unit_target = true;
                    out_idx = eui;
                    out_dmg = dmg;
                }
            }
            int ebi = w.enemy_b_idx_at[nb];
            if (ebi >= 0 && rem_b_hp[ebi] > 0) {
                const Building* eb = w.enemy_bldgs[ebi];
                int rhp = rem_b_hp[ebi];
                int dmg = estimate_damage_bldg(u.kind, o.mask);
                if (dmg > 0) {
                    double sc = dmg * bldg_priority_weight(eb->kind) * 0.85;
                    if (u.kind == Sapper) sc *= 2.5;
                    if (dmg >= rhp) sc += 160.0 * bldg_priority_weight(eb->kind);
                    if (sc > best_sc) {
                        best_sc = sc;
                        best_id = eb->id;
                        is_unit_target = false;
                        out_idx = ebi;
                        out_dmg = dmg;
                    }
                }
            }
        }
        return best_id;
    };

    // Ranged / Siege target picker
    auto pick_target = [&](const Unit& u, int from_pos, bool& is_unit_target, int& out_idx, int& out_dmg) -> int {
        int rng = effective_range(u.kind, o.mask, o.age);
        if (rng <= 0) return -1;
        if (rng == 1) return pick_target_melee(u, from_pos, is_unit_target, out_idx, out_dmg);
        int min_r = effective_min_range(u.kind);
        bool dir_fire = is_direct_fire(u.kind);
        int best_id = -1;
        double best_sc = -1e18;
        is_unit_target = true;
        out_idx = -1;
        out_dmg = 0;

        for (int i = 0; i < num_eu; ++i) {
            int rhp = rem_u_hp[i];
            if (rhp <= 0) continue;
            const Unit* eu = w.enemy_units[i];
            int d = distance(from_pos, eu->pos);
            if (d < min_r || d > rng) continue;
            int dmg = estimate_damage_unit(o, u.kind, from_pos, o.mask, *eu, w.enemy_wall_adj);
            double sc = dmg * unit_threat_weight(eu->kind) * 2.5;
            if (dmg >= rhp) sc += 220.0 * unit_threat_weight(eu->kind);
            else sc += (1.0 - double(rhp) / std::max(1, health[eu->kind])) * 55.0;
            if (u.kind == Ballista || u.kind == Trebuchet) {
                int sp = (u.kind == Trebuchet ? 24 : veteranStat(Ballista, 11, o.mask));
                for (int nb : neighbors(eu->pos)) {
                    int eui = w.enemy_u_idx_at[nb];
                    if (eui >= 0 && rem_u_hp[eui] > 0) {
                        double tw = unit_threat_weight(w.enemy_units[eui]->kind);
                        sc += sp * tw * 2.0 + (rem_u_hp[eui] <= sp ? 140.0 * tw : 0.0);
                    }
                }
            }
            if (sc <= best_sc) continue;
            if (dir_fire && d > 1 && !has_direct_los(o, from_pos, eu->pos, false)) continue;
            best_sc = sc;
            best_id = eu->id;
            is_unit_target = true;
            out_idx = i;
            out_dmg = dmg;
        }

        for (int i = 0; i < num_eb; ++i) {
            int rhp = rem_b_hp[i];
            if (rhp <= 0) continue;
            const Building* eb = w.enemy_bldgs[i];
            int d = bldg_edge_dist(from_pos, *eb);
            int d_center = distance(from_pos, eb->pos);
            if (u.kind == Trebuchet) {
                if (d_center < 4 + radius(eb->kind) || d > rng) continue;
            } else {
                if (d < min_r || d > rng) continue;
            }
            int dmg = estimate_damage_bldg(u.kind, o.mask);
            if (dmg <= 0) continue;
            double sc = dmg * bldg_priority_weight(eb->kind) * 0.85;
            if (u.kind == Trebuchet || u.kind == Ballista) {
                sc *= 2.4;
                if (eb->kind == Castle || eb->kind == Cannon || eb->kind == Tower || eb->kind == Base) {
                    sc *= 1.35;
                }
                if (u.kind == Trebuchet) {
                    for (int nb : neighbors(eb->pos)) {
                        int ebi = w.enemy_b_idx_at[nb];
                        if (ebi >= 0 && ebi != i && rem_b_hp[ebi] > 0 && w.enemy_bldgs[ebi]->kind == Wall) {
                            sc += 55.0;
                        }
                    }
                }
            }
            if (dmg >= rhp) sc += 160.0 * bldg_priority_weight(eb->kind);
            if (sc <= best_sc) continue;
            if (dir_fire && d > 1 && !has_direct_los(o, from_pos, eb->pos, false)) continue;
            best_sc = sc;
            best_id = eb->id;
            is_unit_target = false;
            out_idx = i;
            out_dmg = dmg;
        }
        return best_id;
    };

    // Global posture with hysteresis
    int my_combat = num_my - w.my_unit_cnt[Scout] - w.my_unit_cnt[Medic];
    bool shrine_crisis = (o.round >= 420 && w.max_enemy_shrines >= w.my_shrines && w.my_shrines < 2) ||
                         (o.round >= 520 && w.max_enemy_shrines > w.my_shrines);
    if (w.home_emergency) {
        G.push_committed = false;
    } else if (!G.is_ffa) {
        if (!G.push_committed) {
            if (w.my_total_pwr >= 24.0 || (o.age >= 2 && my_combat >= 11) ||
                (o.round >= 110 && my_combat >= 12) || (G.started_age2 && my_combat >= 10)) {
                G.push_committed = true;
            }
        } else {
            if (w.my_total_pwr < 10.0 && my_combat < 5) G.push_committed = false;
        }
    } else {
        if (!G.push_committed) {
            if (w.my_total_pwr >= 44.0 || (o.age >= 3 && my_combat >= 18) ||
                (w.alive_enemies == 1 && my_combat >= 10) || (o.round >= 300 && my_combat >= 18)) {
                G.push_committed = true;
            }
        } else {
            if (w.my_total_pwr < 20.0 && my_combat < 10 && w.alive_enemies >= 2) G.push_committed = false;
        }
    }
    bool ready_to_push = G.push_committed && !w.home_emergency;

    int siege_cnt = w.my_unit_cnt[Ballista] + w.my_unit_cnt[Trebuchet];
    bool enemy_base_low = (w.primary_enemy_team >= 0 && G.enemy_base_hp_mem[w.primary_enemy_team] < 1000);
    // Check if an active enemy Castle/Cannon is visible OR remembered AND our siege is approaching to snipe it!
    bool active_enemy_castle = false;
    bool siege_near_castle = false;
    auto check_enemy_fort = [&](const Building& eb) {
        if (eb.left == 0 && (eb.kind == Castle || eb.kind == Cannon) && eb.hp > 260) {
            active_enemy_castle = true;
            if (!siege_near_castle && siege_cnt > 0) {
                for (const Unit* u : w.my_units) {
                    if (is_machine(u->kind) && distance(u->pos, eb.pos) <= 15) {
                        siege_near_castle = true;
                        break;
                    }
                }
            }
        }
    };
    for (const Building* eb : w.enemy_bldgs) check_enemy_fort(*eb);
    for (const auto& kv : G.mem_enemy_bldg) check_enemy_fort(kv.second);
    bool endgame_protect = (o.round >= 920 && w.my_shrines >= w.max_enemy_shrines &&
                            w.my_base_hp >= 2800 && !enemy_base_low);
    bool dive_forts = !endgame_protect && (enemy_base_low ||
                      (!siege_near_castle && (w.my_total_pwr >= 52.0 || my_combat >= 24 ||
                                              (siege_cnt == 0 && w.my_total_pwr >= 28.0))) ||
                      (!active_enemy_castle && w.my_total_pwr >= 32.0));

    // Regroup under home forts instead of suiciding 1v20 into Archer+Spear sieges!
    // Wait until we actually outnumber the local siege OR enemy enters direct base danger!
    bool home_regroup = w.home_under_attack && !w.base_direct_danger &&
                        (w.home_def_pwr < w.home_threat_pwr * 1.12) && (my_combat < 22);

    // Two-substep reservation arrays
    std::array<int, MAP_N> step1_occ;
    std::array<int, MAP_N> step2_occ;
    step1_occ.fill(-1);
    step2_occ.fill(-1);
    std::array<uint8_t, MAP_N> moving_out{};
    std::array<uint8_t, MAP_N> stay_congestion{};
    std::vector<uint8_t> decided(num_my, 0);

    auto reserve_stay = [&](int uidx) {
        const Unit* u = w.my_units[uidx];
        step1_occ[u->pos] = u->id;
        step2_occ[u->pos] = u->id;
        stay_congestion[u->pos] = 1;
        decided[uidx] = 1;
    };

    // Phase 1: Stationary Combat / Healing / Siege Setup
    // Sort firing priority: Splash/Heavy hitters first (Trebuchet -> Ballista -> Gunner -> Knight)
    // so light fast units cleanly finish low-HP survivors with ZERO wasted overkill!
    auto phase1_prio = [](int k) -> int {
        switch (k) {
            case Medic: return 0;
            case Trebuchet: return 1;
            case Ballista: return 2;
            case Gunner: return 3;
            case Knight: return 4;
            case Rider: return 5;
            case Archer: return 6;
            case Spear: return 7;
            case Shield: return 8;
            case Sapper: return 9;
            default: return 10;
        }
    };
    std::vector<int> p1_order(num_my);
    for (int i = 0; i < num_my; ++i) p1_order[i] = i;
    std::sort(p1_order.begin(), p1_order.end(), [&](int a, int b) {
        return phase1_prio(w.my_units[a]->kind) < phase1_prio(w.my_units[b]->kind);
    });

    for (int i : p1_order) {
        const Unit* u = w.my_units[i];
        if (u->kind == Medic) {
            bool danger_melee = (u->hp <= 30 && w.adj_enemy_unit[u->pos]);
            if (!danger_melee) {
                bool need_heal = false;
                for (int j = 0; j < num_my; ++j) {
                    if (j == i) continue;
                    const Unit* ally = w.my_units[j];
                    if (!is_bio(ally->kind)) continue;
                    if (distance(u->pos, ally->pos) <= 2 && ally->hp < max_hp_unit(ally->kind, o.mask)) {
                        need_heal = true;
                        break;
                    }
                }
                if (need_heal) reserve_stay(i);
            }
            continue;
        }

        if (u->kind == Ballista || u->kind == Trebuchet) {
            int req_stat = (u->kind == Trebuchet ? 2 : 1);
            bool is_u = true;
            int tidx = -1, dmg = 0;
            int tid = pick_target(*u, u->pos, is_u, tidx, dmg);
            bool in_danger_not_ready = (w.adj_enemy_unit[u->pos] && u->stationary < req_stat);
            if (w.fort_danger[u->pos] > 0 && u->stationary == 0) tid = -1;
            if (tid >= 0 && !in_danger_not_ready) {
                if (u->stationary >= req_stat && u->ready == 0 && can_order(1)) {
                    c.attack(u->id, tid);
                    if (is_u) {
                        rem_u_hp[tidx] -= dmg;
                        apply_splash(u->kind, w.enemy_units[tidx]->pos);
                    } else {
                        rem_b_hp[tidx] -= dmg;
                        apply_splash(u->kind, w.enemy_bldgs[tidx]->pos);
                    }
                }
                reserve_stay(i);
            }
            continue;
        }

        if (u->kind == Rider) {
            bool close_melee = false;
            for (const Unit* eu : w.enemy_units) {
                if (is_melee_unit(eu->kind) && distance(u->pos, eu->pos) <= 2) {
                    close_melee = true;
                    break;
                }
            }
            bool bad_tile = (w.fort_danger[u->pos] > 0 && !dive_forts);
            if (!close_melee && !bad_tile && u->ready == 0) {
                bool is_u = true;
                int tidx = -1, dmg = 0;
                int tid = pick_target(*u, u->pos, is_u, tidx, dmg);
                if (tid >= 0) {
                    if (can_order(1)) {
                        c.attack(u->id, tid);
                        if (is_u) rem_u_hp[tidx] -= dmg;
                        else rem_b_hp[tidx] -= dmg;
                    }
                    reserve_stay(i);
                }
            }
            continue;
        }

        if (u->kind == Knight) {
            bool is_u = true;
            int tidx = -1, dmg = 0;
            int tid = pick_target_melee(*u, u->pos, is_u, tidx, dmg);
            if (tid >= 0) {
                // Don't get locked fighting a healthy Spear if a high-value backline unit is within charge range!
                bool skip_for_backline = false;
                if (is_u && w.enemy_units[tidx]->kind == Spear && dmg < rem_u_hp[tidx] && u->hp >= 120) {
                    for (const Unit* eu : w.enemy_units) {
                        if (eu->kind == Trebuchet || eu->kind == Ballista || eu->kind == Medic ||
                            eu->kind == Gunner || eu->kind == Archer || eu->kind == Rider) {
                            if (distance(u->pos, eu->pos) <= 3) {
                                skip_for_backline = true;
                                break;
                            }
                        }
                    }
                }
                if (!skip_for_backline) {
                    if (can_order(1)) {
                        c.attack(u->id, tid);
                        if (is_u) rem_u_hp[tidx] -= dmg;
                        else rem_b_hp[tidx] -= dmg;
                    }
                    reserve_stay(i);
                }
            }
            continue;
        }

        if (u->ready == 0) {
            bool is_u = true;
            int tidx = -1, dmg = 0;
            int tid = pick_target(*u, u->pos, is_u, tidx, dmg);
            if (tid >= 0) {
                if (u->kind == Scout && !w.home_under_attack && (!is_u || rem_u_hp[tidx] > dmg)) {
                    continue;
                }
                if (can_order(1)) {
                    c.attack(u->id, tid);
                    if (is_u) rem_u_hp[tidx] -= dmg;
                    else rem_b_hp[tidx] -= dmg;
                }
                reserve_stay(i);
            }
        }
    }

    // 2. Strategic BFS distance fields (congestion-aware using Phase 1 stationary units!)
    static std::array<int, MAP_N> dist_enemy_base;
    static std::array<int, MAP_N> dist_enemy_army;
    static std::array<int, MAP_N> dist_enemy_melee;
    static std::array<int, MAP_N> dist_home_threat;
    static std::array<int, MAP_N> dist_rally;
    static std::array<int, MAP_N> dist_def_hold;
    static std::array<int, MAP_N> dist_medic;
    static std::array<std::array<int, MAP_N>, 3> dist_shrine;

    std::vector<int> attack_srcs;
    if (w.primary_enemy_base >= 0) attack_srcs.push_back(w.primary_enemy_base);
    for (const Building* eb : w.enemy_bldgs) {
        if (eb->team == w.primary_enemy_team || w.primary_enemy_team < 0) attack_srcs.push_back(eb->pos);
    }
    if (attack_srcs.empty()) {
        for (const auto& kv : G.mem_enemy_bldg) attack_srcs.push_back(kv.second.pos);
    }
    run_weighted_bfs(o, w.walkable, stay_congestion, attack_srcs, dist_enemy_base);

    // Breach fallback: if enemy completely walled off the path, route right up to their blocking buildings/walls!
    if (w.rally_pos >= 0 && dist_enemy_base[w.rally_pos] >= INF_D && !attack_srcs.empty()) {
        std::array<uint8_t, MAP_N> breach_walk = w.walkable;
        for (const Building* eb : w.enemy_bldgs) {
            if (valid(eb->pos) && walkableTerrain(o.tiles[eb->pos])) {
                breach_walk[eb->pos] = 1;
                if (radius(eb->kind)) {
                    for (int nb : neighbors(eb->pos)) {
                        if (walkableTerrain(o.tiles[nb])) breach_walk[nb] = 1;
                    }
                }
            }
        }
        for (const auto& kv : G.mem_enemy_bldg) {
            const Building& eb = kv.second;
            if (valid(eb.pos) && walkableTerrain(o.tiles[eb.pos])) {
                breach_walk[eb.pos] = 1;
                if (radius(eb.kind)) {
                    for (int nb : neighbors(eb.pos)) {
                        if (walkableTerrain(o.tiles[nb])) breach_walk[nb] = 1;
                    }
                }
            }
        }
        run_weighted_bfs(o, breach_walk, stay_congestion, attack_srcs, dist_enemy_base);
    }

    std::vector<int> army_srcs;
    std::vector<int> melee_srcs;
    army_srcs.reserve(num_eu);
    melee_srcs.reserve(num_eu);
    for (const Unit* eu : w.enemy_units) {
        army_srcs.push_back(eu->pos);
        if (is_melee_unit(eu->kind)) melee_srcs.push_back(eu->pos);
    }
    if (!army_srcs.empty()) run_weighted_bfs(o, w.walkable, stay_congestion, army_srcs, dist_enemy_army);
    else dist_enemy_army.fill(INF_D);
    if (w.my_unit_cnt[Rider] > 0 && !melee_srcs.empty()) run_bfs(w.walkable, melee_srcs, dist_enemy_melee);
    else dist_enemy_melee.fill(INF_D);

    if (w.home_under_attack && w.home_threat_pos >= 0) {
        std::vector<int> tsrcs;
        for (const Unit* eu : w.enemy_units) {
            if (distance(eu->pos, G.my_base) <= 18) tsrcs.push_back(eu->pos);
        }
        if (tsrcs.empty()) tsrcs.push_back(w.home_threat_pos);
        run_weighted_bfs(o, w.walkable, stay_congestion, tsrcs, dist_home_threat);
    }

    run_bfs(w.walkable, {w.rally_pos >= 0 ? w.rally_pos : G.my_base}, dist_rally);
    if (home_regroup) {
        run_bfs(w.walkable, {w.defend_hold_pos >= 0 ? w.defend_hold_pos : G.my_base}, dist_def_hold);
    }

    // O(1) Medic BFS toward wounded bio allies (fallback to frontline bio allies!)
    if (w.my_unit_cnt[Medic] > 0) {
        std::vector<int> msrcs;
        for (const Unit* ally : w.my_units) {
            if (ally->kind == Medic || ally->kind == Scout || is_machine(ally->kind)) continue;
            if (ally->hp < max_hp_unit(ally->kind, o.mask)) msrcs.push_back(ally->pos);
        }
        if (msrcs.empty()) {
            for (const Unit* ally : w.my_units) {
                if (ally->kind == Medic || ally->kind == Scout || is_machine(ally->kind)) continue;
                msrcs.push_back(ally->pos);
            }
        }
        if (!msrcs.empty()) run_bfs(w.walkable, msrcs, dist_medic);
        else dist_medic = dist_rally;
    }

    int num_shrines = std::min<int>(3, int(o.sites.size()));
    static int shrine_bfs_init_round = -1;
    bool refresh_all_shrines = (o.round <= 2 || shrine_bfs_init_round > o.round || shrine_bfs_init_round < 0);
    if (refresh_all_shrines) shrine_bfs_init_round = o.round;
    for (int i = 0; i < num_shrines; ++i) {
        if (!refresh_all_shrines && (o.round % std::max(1, num_shrines)) != i) continue;
        std::vector<int> ssrcs = {o.sites[i].pos};
        if (o.sites[i].second >= 0) ssrcs.push_back(o.sites[i].second);
        run_bfs(w.walkable, ssrcs, dist_shrine[i]);
    }

    std::vector<int> shrine_order;
    for (int i = 0; i < num_shrines; ++i) shrine_order.push_back(i);
    std::sort(shrine_order.begin(), shrine_order.end(), [&](int a, int b) {
        auto sc = [&](int idx) {
            const Site& s = o.sites[idx];
            int dh = distance(G.my_base, s.pos);
            if (s.second >= 0) dh = std::min(dh, distance(G.my_base, s.second));
            double v = -dh * 1.0;
            if (s.owner != o.me) v += 24.0;
            if (s.owner >= 0 && s.owner != o.me && o.round >= 440) v += 36.0;
            if (s.owner == w.shrine_leader_team && o.round >= 480) v += 20.0;
            return v;
        };
        return sc(a) > sc(b);
    });

    int siege_anchor = -1;
    int best_sd_to_enemy = INF_D;
    for (const Unit* u : w.my_units) {
        if (is_machine(u->kind) && dist_enemy_base[u->pos] < best_sd_to_enemy) {
            best_sd_to_enemy = dist_enemy_base[u->pos];
            siege_anchor = u->pos;
        }
    }

    // Assign Shrine Squads (indexed by my_units index — zero hash maps!)
    std::vector<int> unit_shrine_goal(num_my, -1);
    for (int idx : shrine_order) {
        const Site& s = o.sites[idx];
        int need = 0;
        if (s.owner != o.me) {
            if (shrine_crisis) need = 6;
            else if (idx == shrine_order[0]) need = (num_my >= 6 ? 2 : 1);
            else need = (num_my >= 12 ? 2 : 1);
        } else if (o.round >= 440) {
            need = 2;
        } else if (o.round >= 250 && idx == shrine_order[0]) {
            need = 1;
        }
        if (need <= 0) continue;

        int already = 0;
        for (int i = 0; i < num_my; ++i) {
            const Unit* u = w.my_units[i];
            if (u->kind == Medic || is_machine(u->kind) || unit_shrine_goal[i] >= 0) continue;
            int ds = distance(u->pos, s.pos);
            if (s.second >= 0) ds = std::min(ds, distance(u->pos, s.second));
            if (ds <= 2) {
                unit_shrine_goal[i] = idx;
                already++;
                if (already >= need) break;
            }
        }
        if (already >= need) continue;

        std::vector<std::pair<int, int>> cands;
        for (int i = 0; i < num_my; ++i) {
            const Unit* u = w.my_units[i];
            if (u->kind == Medic || is_machine(u->kind) || unit_shrine_goal[i] >= 0) continue;
            int d = dist_shrine[idx][u->pos];
            if (d >= INF_D) continue;
            if (u->kind == Scout) d -= 16;
            else if (u->kind == Rider) d -= 4;
            cands.push_back({d, i});
        }
        std::sort(cands.begin(), cands.end());
        for (const auto& pr : cands) {
            if (already >= need) break;
            unit_shrine_goal[pr.second] = idx;
            already++;
        }
    }

    // FFA home guard detachment
    std::vector<uint8_t> home_guard(num_my, 0);
    if (G.is_ffa && w.alive_enemies >= 2 && ready_to_push && my_combat >= 14) {
        int want_guard = std::min(5, my_combat / 5);
        std::vector<std::pair<int, int>> gcands;
        for (int i = 0; i < num_my; ++i) {
            const Unit* u = w.my_units[i];
            if (u->kind == Scout || is_machine(u->kind) || unit_shrine_goal[i] >= 0) continue;
            gcands.push_back({distance(u->pos, G.my_base), i});
        }
        std::sort(gcands.begin(), gcands.end());
        for (int k = 0; k < want_guard && k < int(gcands.size()); ++k) {
            home_guard[gcands[k].second] = 1;
        }
    }

    // Fast O(N) sector-grid local force ratio (eliminates O(N^2) loop!)
    std::array<double, 100> sec_ally{};
    std::array<double, 100> sec_enemy{};
    for (int i = 0; i < num_my; ++i) {
        int p = w.my_units[i]->pos;
        sec_ally[(py(p) / 5) * 10 + (px(p) / 5)] += unit_power_val(w.my_units[i]->kind, o.mask);
    }
    for (int i = 0; i < num_eu; ++i) {
        int p = w.enemy_units[i]->pos;
        sec_enemy[(py(p) / 5) * 10 + (px(p) / 5)] += unit_power_val(w.enemy_units[i]->kind, 0);
    }
    std::vector<uint8_t> can_engage_local(num_my, 0);
    for (int i = 0; i < num_my; ++i) {
        const Unit* u = w.my_units[i];
        if (decided[i] || u->kind == Medic || u->kind == Scout || is_machine(u->kind)) continue;
        if (dist_enemy_army[u->pos] > 11) continue;
        int sx = px(u->pos) / 5, sy = py(u->pos) / 5;
        double a_pwr = 0.0, e_pwr = 0.0;
        for (int dy = -1; dy <= 1; ++dy) {
            int ny = sy + dy;
            if (ny < 0 || ny >= 10) continue;
            for (int dx = -1; dx <= 1; ++dx) {
                int nx = sx + dx;
                if (nx < 0 || nx >= 10) continue;
                a_pwr += sec_ally[ny * 10 + nx];
                e_pwr += sec_enemy[ny * 10 + nx];
            }
        }
        // Only add own fort support if we're actually inside our own fort firing umbrella (dist <= 6)!
        if (distance(u->pos, w.defend_hold_pos) <= 5 || distance(u->pos, G.my_base) <= 5) {
            a_pwr += (o.age >= 2 ? 3.5 : 0.0) + w.my_bldg_done[Castle] * 7.0 + w.my_bldg_done[Tower] * 2.5;
        }
        if (home_regroup && distance(u->pos, w.defend_hold_pos) > 5 && distance(u->pos, G.my_base) > 6) {
            can_engage_local[i] = 0;
        } else if (a_pwr >= e_pwr * 0.78 || w.base_direct_danger || (ready_to_push && !home_regroup)) {
            can_engage_local[i] = 1;
        }
    }

    auto get_goal_dist = [&](int uidx, int tile) -> int {
        const Unit& u = *w.my_units[uidx];
        if (u.kind == Medic) return dist_medic[tile] <= 1 ? 0 : dist_medic[tile];

        if (u.kind != Scout && w.home_under_attack && (distance(u.pos, G.my_base) <= 24 || w.home_emergency || my_combat <= 14)) {
            if (home_regroup) {
                int dh = dist_def_hold[tile];
                return (dh <= 3) ? 0 : dh;
            }
            if (dist_home_threat[tile] < INF_D) return dist_home_threat[tile];
        }
        if (home_guard[uidx]) {
            return dist_rally[tile] <= 2 ? 0 : dist_rally[tile];
        }
        int sidx = unit_shrine_goal[uidx];
        if (sidx >= 0) {
            int d = dist_shrine[sidx][tile];
            return (d <= 2) ? 0 : d;
        }
        if (shrine_crisis) {
            for (int idx : shrine_order) {
                if (o.sites[idx].owner != o.me && dist_shrine[idx][tile] < INF_D) {
                    int d = dist_shrine[idx][tile];
                    return (d <= 2) ? 0 : d;
                }
            }
        }
        if (u.kind != Sapper && can_engage_local[uidx] && dist_enemy_army[tile] < INF_D) {
            return dist_enemy_army[tile];
        }
        if (ready_to_push) {
            if (!is_machine(u.kind) && siege_anchor >= 0 && !dive_forts && w.fort_danger[tile] > 0) {
                int ds = distance(tile, siege_anchor);
                if (ds > 4) return ds + 20;
            }
            if (dist_enemy_base[tile] < INF_D) return dist_enemy_base[tile];
        }
        int dr = dist_rally[tile];
        return (dr <= 3) ? 0 : dr;
    };

    // Phase 2: Sort movers front-to-back toward their goal
    std::vector<int> movers;
    movers.reserve(num_my);
    std::vector<int> init_goal_d(num_my, INF_D);
    for (int i = 0; i < num_my; ++i) {
        if (!decided[i]) {
            init_goal_d[i] = get_goal_dist(i, w.my_units[i]->pos);
            movers.push_back(i);
        }
    }
    std::sort(movers.begin(), movers.end(), [&](int a, int b) {
        if (init_goal_d[a] != init_goal_d[b]) return init_goal_d[a] < init_goal_d[b];
        return fast(w.my_units[a]->kind) > fast(w.my_units[b]->kind);
    });

    auto can_step1 = [&](int p1) -> bool {
        if (!valid(p1) || !w.walkable[p1]) return false;
        if (step1_occ[p1] != -1) return false;
        if (w.team_at[p1] >= 0 && w.team_at[p1] != o.me) return false;
        if (w.team_at[p1] == o.me && !moving_out[p1]) return false;
        return true;
    };
    auto can_end_1 = [&](int p1) -> bool {
        return can_step1(p1) && step2_occ[p1] == -1;
    };
    auto can_end_2 = [&](int p1, int p2) -> bool {
        if (!can_step1(p1)) return false;
        if (stops_on_entry(o, p1, w.own_wall)) return false;
        if (!valid(p2) || !w.walkable[p2]) return false;
        if (step1_occ[p2] != -1 || step2_occ[p2] != -1) return false;
        if (w.team_at[p2] >= 0 && w.team_at[p2] != o.me) return false;
        if (w.team_at[p2] == o.me && !moving_out[p2]) return false;
        return true;
    };

    for (int uidx : movers) {
        const Unit* u = w.my_units[uidx];
        if (!can_order(1)) {
            reserve_stay(uidx);
            continue;
        }

        // Special A: Rider 1-step kite / step-in + mobile shot! (O(1) melee dist + time guard!)
        if (u->kind == Rider && u->ready == 0 && (dist_enemy_army[u->pos] <= 7 || num_eb > 0) &&
            o.remaining_us() > 3500) {
            int best_p1 = -1, best_tid = -1, best_tidx = -1, best_dmg = 0;
            bool best_is_u = true;
            double best_sc = -1e18;
            for (int nb : neighbors(u->pos)) {
                if (!can_end_1(nb)) continue;
                bool is_u = true;
                int tidx = -1, dmg = 0;
                int tid = pick_target(*u, nb, is_u, tidx, dmg);
                if (tid < 0) continue;
                int min_melee = std::min(dist_enemy_melee[nb], 5);
                double sc = dmg * 2.2 + std::min(min_melee, 4) * 20.0;
                if (o.tiles[nb] == '^') sc += 16.0;
                if (o.tiles[nb] == 'T') sc += 6.0;
                if (!dive_forts) sc -= w.fort_danger[nb] * 2.5;
                if (is_u && dmg >= rem_u_hp[tidx]) sc += 180.0;
                if (sc > best_sc) {
                    best_sc = sc;
                    best_p1 = nb; best_tid = tid; best_tidx = tidx; best_is_u = is_u; best_dmg = dmg;
                }
            }
            if (best_p1 >= 0 && best_tid >= 0 && can_order(2)) {
                c.step_attack(u->id, best_p1, best_tid, -1);
                if (best_is_u) rem_u_hp[best_tidx] -= best_dmg;
                else rem_b_hp[best_tidx] -= best_dmg;
                moving_out[u->pos] = 1;
                step1_occ[best_p1] = u->id;
                step2_occ[best_p1] = u->id;
                continue;
            }
            // Fallback: if unable to kite-and-shoot, still shoot from current tile rather than wasting DPS!
            {
                bool is_u0 = true;
                int tidx0 = -1, dmg0 = 0;
                int tid0 = pick_target(*u, u->pos, is_u0, tidx0, dmg0);
                if (tid0 >= 0 && can_order(1)) {
                    c.attack(u->id, tid0);
                    if (is_u0) rem_u_hp[tidx0] -= dmg0;
                    else rem_b_hp[tidx0] -= dmg0;
                    reserve_stay(uidx);
                    continue;
                }
            }
        }

        // Special B0: Critically wounded Knight retreats toward nearby Medic to heal back to 360-450 HP!
        if (u->kind == Knight && u->hp < 90 && w.my_unit_cnt[Medic] > 0 && !w.base_direct_danger) {
            int nearest_med = -1;
            int best_md = 8;
            for (const Unit* ally : w.my_units) {
                if (ally->kind == Medic) {
                    int md = distance(u->pos, ally->pos);
                    if (md > 2 && md < best_md) { best_md = md; nearest_med = ally->pos; }
                }
            }
            if (nearest_med >= 0 && dist_enemy_army[u->pos] <= 3) {
                int best_p1 = -1, best_p2 = -1;
                double best_sc = -1e18;
                for (int nb1 : neighbors(u->pos)) {
                    if (can_end_1(nb1)) {
                        double sc = (best_md - distance(nb1, nearest_med)) * 12.0 +
                                    (dist_enemy_army[nb1] - dist_enemy_army[u->pos]) * 6.0 - w.fort_danger[nb1] * 2.0;
                        if (sc > best_sc) { best_sc = sc; best_p1 = nb1; best_p2 = -1; }
                    }
                    if (can_step1(nb1) && !stops_on_entry(o, nb1, w.own_wall)) {
                        for (int nb2 : neighbors(nb1)) {
                            if (nb2 == u->pos || !can_end_2(nb1, nb2)) continue;
                            double sc = (best_md - distance(nb2, nearest_med)) * 12.0 +
                                        (dist_enemy_army[nb2] - dist_enemy_army[u->pos]) * 6.0 - w.fort_danger[nb2] * 2.0;
                            if (sc > best_sc) { best_sc = sc; best_p1 = nb1; best_p2 = nb2; }
                        }
                    }
                }
                if (best_p1 >= 0 && best_sc > 4.0) {
                    c.step(u->id, best_p1, best_p2);
                    moving_out[u->pos] = 1;
                    step1_occ[best_p1] = u->id;
                    step2_occ[best_p2 >= 0 ? best_p2 : best_p1] = u->id;
                    continue;
                }
            }
        }

        // Special B: Knight O(6) 1-step or 2-step charge + mobile attack!
        if (u->kind == Knight && (dist_enemy_army[u->pos] <= 5 || dist_enemy_base[u->pos] <= 5)) {
            int best_p1 = -1, best_p2 = -1, best_tid = -1, best_tidx = -1, best_dmg = 0;
            bool best_is_u = true;
            double best_sc = -1e18;

            for (int nb1 : neighbors(u->pos)) {
                if (can_end_1(nb1) && !stops_on_entry(o, nb1, w.own_wall)) {
                    bool is_u = true;
                    int tidx = -1, dmg = 0;
                    int tid = pick_target_melee(*u, nb1, is_u, tidx, dmg);
                    if (tid >= 0) {
                        double sc = dmg * 2.5 + (is_u ? 65.0 : 0.0);
                        if (is_u && dmg >= rem_u_hp[tidx]) sc += 200.0;
                        if (o.tiles[nb1] == '^') sc += 10.0;
                        if (!dive_forts) sc -= w.fort_danger[nb1] * 1.6;
                        if (sc > best_sc) {
                            best_sc = sc;
                            best_p1 = nb1; best_p2 = -1; best_tid = tid; best_tidx = tidx; best_is_u = is_u; best_dmg = dmg;
                        }
                    }
                }
                if (can_step1(nb1) && !stops_on_entry(o, nb1, w.own_wall) && o.remaining_us() > 3000) {
                    for (int nb2 : neighbors(nb1)) {
                        if (nb2 == u->pos || !can_end_2(nb1, nb2)) continue;
                        if (stops_on_entry(o, nb2, w.own_wall)) continue;
                        bool is_u2 = true;
                        int tidx2 = -1, dmg2 = 0;
                        int tid2 = pick_target_melee(*u, nb2, is_u2, tidx2, dmg2);
                        if (tid2 >= 0) {
                            double sc = dmg2 * 2.5 + (is_u2 ? 65.0 : 0.0) - 2.0;
                            if (is_u2 && dmg2 >= rem_u_hp[tidx2]) sc += 200.0;
                            if (o.tiles[nb2] == '^') sc += 10.0;
                            if (!dive_forts) sc -= w.fort_danger[nb2] * 1.6;
                            if (sc > best_sc) {
                                best_sc = sc;
                                best_p1 = nb1; best_p2 = nb2; best_tid = tid2; best_tidx = tidx2; best_is_u = is_u2; best_dmg = dmg2;
                            }
                        }
                    }
                }
            }
            int land_p = (best_p2 >= 0 ? best_p2 : best_p1);
            bool safe_home_charge = !home_regroup ||
                                    (land_p >= 0 && (distance(land_p, w.defend_hold_pos) <= 6 || distance(land_p, G.my_base) <= 7));
            if (best_p1 >= 0 && best_tid >= 0 && can_order(2) && safe_home_charge &&
                (can_engage_local[uidx] || !best_is_u || (best_is_u && best_dmg >= rem_u_hp[best_tidx]))) {
                c.step_attack(u->id, best_p1, best_tid, best_p2);
                if (best_is_u) rem_u_hp[best_tidx] -= best_dmg;
                else rem_b_hp[best_tidx] -= best_dmg;
                moving_out[u->pos] = 1;
                step1_occ[best_p1] = u->id;
                step2_occ[best_p2 >= 0 ? best_p2 : best_p1] = u->id;
                continue;
            }
            // Fallback: if deferred from Phase 1 for a backline dive that wasn't open, hit adjacent enemy!
            {
                bool is_u0 = true;
                int tidx0 = -1, dmg0 = 0;
                int tid0 = pick_target_melee(*u, u->pos, is_u0, tidx0, dmg0);
                if (tid0 >= 0 && can_order(1)) {
                    c.attack(u->id, tid0);
                    if (is_u0) rem_u_hp[tidx0] -= dmg0;
                    else rem_b_hp[tidx0] -= dmg0;
                    reserve_stay(uidx);
                    continue;
                }
            }
        }

        // Special C: Gunner reload micro (kite melee / take highland!)
        if (u->kind == Gunner && u->ready > 0) {
            int best_p1 = -1;
            double best_sc = -1e18;
            bool threat_close = (dist_enemy_army[u->pos] <= 3);
            if (threat_close || o.tiles[u->pos] != '^' || (w.fort_danger[u->pos] > 0 && !dive_forts)) {
                for (int nb : neighbors(u->pos)) {
                    if (!can_end_1(nb)) continue;
                    double sc = 0.0;
                    if (threat_close) sc += (dist_enemy_army[nb] - dist_enemy_army[u->pos]) * 25.0;
                    if (o.tiles[nb] == '^') sc += 16.0;
                    if (!dive_forts) sc -= w.fort_danger[nb] * 2.0;
                    sc -= w.enemy_dps_at[nb] * 0.4;
                    if (sc > best_sc && sc > 4.0) {
                        best_sc = sc;
                        best_p1 = nb;
                    }
                }
            }
            if (best_p1 >= 0) {
                c.step(u->id, best_p1);
                moving_out[u->pos] = 1;
                step1_occ[best_p1] = u->id;
                step2_occ[best_p1] = u->id;
                continue;
            }
        }

        // Special D: Medic survival retreat
        if (u->kind == Medic && u->hp <= 30 && w.adj_enemy_unit[u->pos]) {
            int best_ret = -1;
            int best_ed = -1;
            for (int nb : neighbors(u->pos)) {
                if (!can_end_1(nb)) continue;
                int ed = dist_enemy_army[nb];
                if (ed > best_ed) { best_ed = ed; best_ret = nb; }
            }
            if (best_ret >= 0) {
                c.step(u->id, best_ret);
                moving_out[u->pos] = 1;
                step1_occ[best_ret] = u->id;
                step2_occ[best_ret] = u->id;
                continue;
            }
        }

        // Standard movement
        // Trebuchet safe siege positioning: if already at range 7..9 of enemy base (outside fort danger!)
        // and base is just in fog of war, hold to set up while frontline scouts it!
        if (u->kind == Trebuchet && ready_to_push && w.primary_enemy_base >= 0 &&
            w.fort_danger[u->pos] == 0 && !w.adj_enemy_unit[u->pos]) {
            int db = distance(u->pos, w.primary_enemy_base);
            if (db >= 7 && db <= 10) {
                reserve_stay(uidx);
                continue;
            }
        }

        int cur_d = init_goal_d[uidx];
        if (cur_d == 0 && (dive_forts || w.fort_danger[u->pos] == 0)) {
            reserve_stay(uidx);
            continue;
        }

        auto eval_dest = [&](int dest, int cur_dist) -> double {
            int nd = get_goal_dist(uidx, dest);
            if (nd >= INF_D) return -1e15;
            double sc = (cur_dist - nd) * 12.0;
            if (o.tiles[dest] == '^') sc += (is_ranged_normal(u->kind) || u->kind == Gunner || is_machine(u->kind) ? 3.5 : 1.5);
            if (o.tiles[dest] == 'T' && is_bio(u->kind) && u->kind != Knight && w.enemy_dps_at[dest] > 0) sc += 2.0;
            if (o.tiles[dest] == '~') sc -= 1.8;
            if (w.fort_danger[dest] > 0) {
                if (is_machine(u->kind) || u->kind == Medic || u->kind == Scout) sc -= w.fort_danger[dest] * 4.0;
                else if (!dive_forts) sc -= w.fort_danger[dest] * 1.8;
            }
            if (u->kind == Medic || is_machine(u->kind)) sc -= w.enemy_dps_at[dest] * 0.6;
            return sc;
        };

        int best_p1 = -1, best_p2 = -1;
        double best_sc = -1e18;
        bool is_fast = fast(u->kind);

        double stay_sc = -0.5;
        if (w.fort_danger[u->pos] > 0 && (!dive_forts || is_machine(u->kind) || u->kind == Medic || u->kind == Scout)) {
            stay_sc -= w.fort_danger[u->pos] * 2.5;
        }

        for (int nb1 : neighbors(u->pos)) {
            if (can_end_1(nb1)) {
                double sc = eval_dest(nb1, cur_d);
                if (sc > best_sc) { best_sc = sc; best_p1 = nb1; best_p2 = -1; }
            }
            if (is_fast && can_step1(nb1) && !stops_on_entry(o, nb1, w.own_wall)) {
                for (int nb2 : neighbors(nb1)) {
                    if (nb2 == u->pos || !can_end_2(nb1, nb2)) continue;
                    double sc = eval_dest(nb2, cur_d) + 0.6;
                    if (sc > best_sc) { best_sc = sc; best_p1 = nb1; best_p2 = nb2; }
                }
            }
        }

        if (best_p1 >= 0 && best_sc > stay_sc) {
            c.step(u->id, best_p1, best_p2);
            moving_out[u->pos] = 1;
            step1_occ[best_p1] = u->id;
            step2_occ[best_p2 >= 0 ? best_p2 : best_p1] = u->id;
        } else {
            reserve_stay(uidx);
        }
    }
}

} // namespace

void act(const arena::Obs& o, arena::Commands& c) {
    if (!G.initialized || o.round <= 1) {
        G = BotState{};
        G.init(o);
    } else {
        G.process_last_issues(o);
    }

    WorldView& w = g_world;
    build_world_view(o, w);

    int budget_money = o.money;
    int budget_pop = o.pop;

    run_macro(o, w, c, budget_money, budget_pop);
    run_tactics(o, w, c);

    c.think("r=" + std::to_string(o.round) + " a=" + std::to_string(o.age) +
            " m=" + std::to_string(o.money) + " inc=" + std::to_string(o.income) +
            " u=" + std::to_string(w.my_units.size()) + " sh=" + std::to_string(w.my_shrines) +
            "/" + std::to_string(w.max_enemy_shrines));
}
