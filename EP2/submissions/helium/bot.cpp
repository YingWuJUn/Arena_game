#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace arena;

namespace {

constexpr int MAP_N = 2500;
constexpr int INF = 1000000;
constexpr int MAX_ORDERS = 512;

inline bool is_bio(int k) {
    return k >= Spear && k <= Gunner && k != Ballista;
}
inline bool is_unit_kind(int k) { return k >= Spear && k <= Trebuchet; }
inline bool is_bld_kind(int k) { return k >= Base && k <= Cannon; }
inline bool is_siege_unit(int k) { return k == Ballista || k == Trebuchet; }
inline bool is_tall_bld(int k) {
    return k == Base || k == Tower || k == Castle || k == Cannon;
}
inline bool is_fort_bld(int k) {
    return k == Tower || k == Castle || k == Cannon || k == Base;
}

inline int unit_max_hp(int k, int mask) {
    if (k < 0 || k > Cannon) return 1;
    return veteranStat(k, health[k], mask);
}
inline int eff_range(int k, int mask) {
    if (k < 0 || k > Cannon) return 0;
    int r = ranges[k];
    if ((mask & (1 << Powder)) &&
        (k == Archer || k == Rider || k == Gunner || k == Tower || k == Castle)) {
        r += 1;
    }
    return r;
}
inline int bld_splash(int k) {
    if (k == Ballista) return 11;
    if (k == Trebuchet) return 24;
    if (k == Cannon) return 16;
    return 0;
}
inline int bld_damage(int atk_kind, int target_kind, int mask) {
    int p = combatPower(atk_kind, mask);
    if (atk_kind == Sapper) return veteranStat(Sapper, 54, mask);
    if (atk_kind == Ballista) {
        int d = veteranStat(Ballista, 84, mask);
        if (mask & (1 << Powder)) d = d * 6 / 5;
        return d;
    }
    if (atk_kind == Trebuchet) {
        int d = 210;
        if (mask & (1 << Powder)) d = d * 6 / 5;
        return d;
    }
    if (atk_kind == Archer || atk_kind == Rider) return p / 2;
    if (atk_kind == Gunner) return p * 3 / 4;
    (void)target_kind;
    return p;
}

inline bool check_los(int from, int to, const std::string& tiles,
                      bool from_tall = false, bool to_tall = false) {
    if (from == to) return true;
    int d = distance(from, to);
    if (d <= 1) return true;
    int r1 = from / 50, q1 = (from % 50) - (r1 / 2);
    int r2 = to / 50, q2 = (to % 50) - (r2 / 2);
    int ax = q1, az = r1, ay = -ax - az;
    int bx = q2, bz = r2, by = -bx - bz;
    bool from_hi = from_tall || tiles[from] == '^';
    bool to_hi = to_tall || tiles[to] == '^';
    // Fast integer fixed-point (scale 1024) cube rounding
    auto div_round = [](int num, int den) -> int {
        if (num >= 0) return (num + den / 2) / den;
        return -((-num + den / 2) / den);
    };
    auto cube_to_idx = [&](int sx, int sy, int sz) -> int {
        int rx = div_round(sx, d);
        int ry = div_round(sy, d);
        int rz = div_round(sz, d);
        int dx = std::abs(rx * d - sx);
        int dy = std::abs(ry * d - sy);
        int dz = std::abs(rz * d - sz);
        if (dx > dy && dx > dz) rx = -ry - rz;
        else if (dy > dz) ry = -rx - rz;
        else rz = -rx - ry;
        int col = rx + (rz / 2);
        if (rz < 0 || rz >= 50 || col < 0 || col >= 50) return -1;
        return rz * 50 + col;
    };
    auto blocked = [&](int p) -> bool {
        if (!valid(p)) return true;
        char ch = tiles[p];
        if (ch == '#') return true;
        if (ch == 'T' && !from_hi && !to_hi) return true;
        return false;
    };
    int dx_tot = bx - ax, dy_tot = by - ay, dz_tot = bz - az;
    for (int i = 1; i < d; ++i) {
        int sx = ax * d + dx_tot * i;
        int sy = ay * d + dy_tot * i;
        int sz = az * d + dz_tot * i;
        // Slight asymmetric epsilon via +/-1 on numerator? Check exact center first, then nudged tiebreak
        int m1 = cube_to_idx(sx, sy, sz);
        if (!blocked(m1)) continue;
        // Only check nudged tiebreak if on exact hex edge
        int m2 = cube_to_idx(sx - 0, sy + 1, sz - 1);
        if (blocked(m2)) return false;
    }
    return true;
}

inline int estimate_dmg(int atk_k, int atk_pos, int atk_mask,
                        int def_k, int def_pos,
                        const std::string& tiles, int wall_adj = 0) {
    if (is_bld_kind(def_k)) {
        if (atk_k == Tower || atk_k == Cannon) return 0;
        int d = bld_damage(atk_k, def_k, atk_mask);
        if (tiles[atk_pos] == '^' && tiles[def_pos] != '^') d = d * 5 / 4;
        return std::max(1, d);
    }
    int base = (atk_k == Base) ? 20 : combatPower(atk_k, atk_mask);
    int d = counterDamage(atk_k, def_k, base);
    if (tiles[atk_pos] == '^' && tiles[def_pos] != '^') d = d * 5 / 4;
    bool normal_ranged = (atk_k == Archer || atk_k == Rider || atk_k == Tower ||
                          atk_k == Castle || atk_k == Base);
    if (normal_ranged && tiles[def_pos] == 'T') d = d * 4 / 5;
    if (normal_ranged && def_k == Shield) d = d / 2;
    if (wall_adj > 0) {
        int pct = std::min(24, wall_adj * 12);
        d = d * (100 - pct) / 100;
    }
    return std::max(1, d);
}

inline bool is_stopper(const std::string& tiles, const std::array<bool, MAP_N>& fwall, int p) {
    char t = tiles[p];
    return t == '~' || t == 'T' || fwall[p];
}

inline int count_adj_walls(const std::array<bool, MAP_N>& walls, int p) {
    int cnt = 0;
    for (int n : neighbors(p)) {
        if (walls[n]) ++cnt;
    }
    return cnt;
}

void bfs_terrain(const std::string& tiles, const std::vector<int>& sources,
                 std::array<int, MAP_N>& out,
                 const std::array<bool, MAP_N>* extra_block = nullptr) {
    out.fill(INF);
    static std::array<int, MAP_N> q;
    int head = 0, tail = 0;
    for (int s : sources) {
        if (valid(s) && out[s] == INF) {
            out[s] = 0;
            q[tail++] = s;
        }
    }
    while (head < tail) {
        int u = q[head++];
        int nd = out[u] + 1;
        for (int v : neighbors(u)) {
            if (out[v] != INF) continue;
            if (!walkableTerrain(tiles[v])) continue;
            if (extra_block && (*extra_block)[v]) continue;
            out[v] = nd;
            q[tail++] = v;
        }
    }
}

struct EnemyBld {
    int id, team, pos, kind, hp, left, round_seen;
};
struct PendingBuild {
    int order_idx, kind, pos, ore;
};
struct OreMem {
    int pos = -1, left = -1, owner = -2, seen = -1;
};

struct State {
    int last_round = -1;
    int my_base = -1;
    int num_players = 2;
    std::array<bool, MAP_N> visited{};
    std::array<int, MAP_N> last_vis{};
    std::array<int, MAP_N> base_dist{};
    std::vector<std::array<int, MAP_N>> shrine_dist;
    std::vector<std::array<int, MAP_N>> ebase_dist;
    std::array<int, MAP_N> build_ban{};
    std::array<int, MAP_N> ore_ban{};
    std::array<OreMem, MAP_N> ore_mem;
    std::vector<EnemyBld> enemy_blds;
    std::vector<PendingBuild> prev_builds;
    std::array<int, 21> enemy_cnt_mem{};
    int enemy_mask_est = 0;
    std::array<int, 4> enemy_max_age{1, 1, 1, 1};
    int attack_timer = 0;
    int last_target_team = -1;
    int total_rej = 0;
    int total_stp = 0;
    int total_sup = 0;
    int last_move_goal = -1;
    std::array<int, MAP_N> cached_scout_bfs{};
    int cached_scout_goal = -1;
    int cached_scout_round = -100;
    std::array<int, MAP_N> cached_push_bfs{};
    int cached_push_goal = -1;
    int cached_push_round = -100;
    std::array<int, MAP_N> cached_rally_bfs{};
    int cached_rally_goal = -1;
    int cached_rally_round = -100;
    std::array<int, MAP_N> cached_siege_bfs{};
    int cached_siege_goal = -1;
    int cached_siege_round = -100;
    int last_my_bld_cnt = -1;

    void reset(const Obs& o) {
        last_round = -1;
        my_base = (o.me >= 0 && o.me < int(o.bases.size())) ? o.bases[o.me] : -1;
        num_players = int(o.bases.size());
        visited.fill(false);
        last_vis.fill(-1000);
        base_dist.fill(INF);
        shrine_dist.clear();
        ebase_dist.clear();
        build_ban.fill(0);
        ore_ban.fill(0);
        for (auto& m : ore_mem) m = OreMem{};
        enemy_blds.clear();
        prev_builds.clear();
        enemy_cnt_mem.fill(0);
        enemy_mask_est = 0;
        enemy_max_age = {1, 1, 1, 1};
        attack_timer = 0;
        last_target_team = -1;
        total_rej = total_stp = total_sup = 0;
        last_move_goal = -1;
        cached_scout_bfs.fill(INF);
        cached_scout_goal = -1;
        cached_scout_round = -100;
        cached_push_bfs.fill(INF); cached_push_goal = -1; cached_push_round = -100;
        cached_rally_bfs.fill(INF); cached_rally_goal = -1; cached_rally_round = -100;
        cached_siege_bfs.fill(INF); cached_siege_goal = -1; cached_siege_round = -100;
        last_my_bld_cnt = -1;
    }
};

State S;

void init_first_round(const Obs& o) {
    S.reset(o);
    for (const auto& s : o.sites) {
        std::array<int, MAP_N> d{};
        std::vector<int> src{s.pos};
        if (s.second >= 0) src.push_back(s.second);
        bfs_terrain(o.tiles, src, d);
        S.shrine_dist.push_back(d);
    }
    S.ebase_dist.assign(o.bases.size(), std::array<int, MAP_N>{});
    for (size_t i = 0; i < o.bases.size(); ++i) {
        std::vector<int> src;
        for (int n : neighbors(o.bases[i])) {
            if (walkableTerrain(o.tiles[n])) src.push_back(n);
        }
        src.push_back(o.bases[i]);
        bfs_terrain(o.tiles, src, S.ebase_dist[i]);
    }
    if (valid(S.my_base)) {
        std::vector<int> src;
        for (int n : neighbors(S.my_base)) {
            if (walkableTerrain(o.tiles[n])) src.push_back(n);
        }
        if (src.empty()) src.push_back(S.my_base);
        bfs_terrain(o.tiles, src, S.base_dist);
    }
}

void update_intel(const Obs& o) {
    for (const auto& iss : o.issues) {
        if (iss.reason == Problem::Superseded) { ++S.total_sup; continue; }
        if (iss.reason == Problem::Stopped) { ++S.total_stp; continue; }
        ++S.total_rej;
        for (const auto& pb : S.prev_builds) {
            if (pb.order_idx == iss.index) {
                if (iss.reason == Problem::Conflict) {
                    S.build_ban[pb.pos] = o.round + 4;
                } else if (iss.reason == Problem::BadSite ||
                           iss.reason == Problem::DuplicateBuild) {
                    if (pb.kind == Collector && valid(pb.ore)) {
                        S.build_ban[pb.pos] = o.round + 30;
                        S.ore_ban[pb.ore] = o.round + 40;
                    } else {
                        // Hidden enemy building likely blocks a margin around pb.pos!
                        int rad = (pb.kind == Beacon || pb.kind == Tower || pb.kind == Cannon) ? 3 : 2;
                        for (int y = std::max(0, pb.pos / 50 - rad); y <= std::min(49, pb.pos / 50 + rad); ++y) {
                            for (int x = std::max(0, pb.pos % 50 - rad - 2); x <= std::min(49, pb.pos % 50 + rad + 2); ++x) {
                                int q = y * 50 + x;
                                if (distance(pb.pos, q) <= rad) S.build_ban[q] = std::max(S.build_ban[q], o.round + 50);
                            }
                        }
                    }
                }
            }
        }
    }

    static std::array<bool, MAP_N> vis;
    vis.fill(false);
    for (int p : o.visible) {
        if (valid(p)) {
            vis[p] = true;
            S.visited[p] = true;
            S.last_vis[p] = o.round;
        }
    }
    for (const auto& m : o.ores) {
        if (!valid(m.pos)) continue;
        if (m.owner != -2 || m.left >= 0) {
            S.ore_mem[m.pos] = {m.pos, m.left, m.owner, o.round};
        }
    }
    for (int i = int(S.enemy_blds.size()) - 1; i >= 0; --i) {
        auto& eb = S.enemy_blds[i];
        if (eb.team >= 0 && eb.team < int(o.alive.size()) && !o.alive[eb.team]) {
            S.enemy_blds.erase(S.enemy_blds.begin() + i);
            continue;
        }
        if (valid(eb.pos) && vis[eb.pos]) {
            bool found = false;
            for (const auto& b : o.buildings) {
                if (b.id == eb.id && b.team != o.me) { found = true; break; }
            }
            if (!found) S.enemy_blds.erase(S.enemy_blds.begin() + i);
        }
    }
    for (const auto& b : o.buildings) {
        if (b.team == o.me) continue;
        bool updated = false;
        for (auto& eb : S.enemy_blds) {
            if (eb.id == b.id) {
                eb = {b.id, b.team, b.pos, b.kind, b.hp, b.left, o.round};
                updated = true;
                break;
            }
        }
        if (!updated) S.enemy_blds.push_back({b.id, b.team, b.pos, b.kind, b.hp, b.left, o.round});
        if (b.team >= 0 && b.team < 4 && tiers[b.kind] > S.enemy_max_age[b.team]) {
            S.enemy_max_age[b.team] = tiers[b.kind];
        }
        if (b.kind == Cannon) S.enemy_mask_est |= (1 << Powder);
    }

    if (o.round % 25 == 0) {
        for (int& c : S.enemy_cnt_mem) c /= 2;
    }
    std::array<int, 21> cur{};
    for (const auto& u : o.units) {
        if (u.team != o.me && is_unit_kind(u.kind)) {
            ++cur[u.kind];
            if (u.team >= 0 && u.team < 4 && tiers[u.kind] > S.enemy_max_age[u.team]) {
                S.enemy_max_age[u.team] = tiers[u.kind];
            }
            if (u.kind == Gunner) S.enemy_mask_est |= (1 << Powder);
        }
    }
    for (int k = 0; k < 21; ++k) {
        if (cur[k] > S.enemy_cnt_mem[k]) S.enemy_cnt_mem[k] = cur[k];
    }
}

bool can_place_build(const Obs& o, int kind, int p, int ore, int money_left,
                     const std::vector<PendingBuild>& pending,
                     const std::array<bool, MAP_N>& any_unit) {
    if (kind <= Base || !o.unlocked(kind) || !valid(p)) return false;
    if (money_left < prices[kind]) return false;
    if (S.build_ban[p] > o.round) return false;
    const int r = radius(kind);
    auto land = [&](int i) { return valid(i) && (o.tiles[i] == '.' || o.tiles[i] == '^'); };
    if (!land(p)) return false;
    if (r) {
        const auto& nb = neighbors(p);
        if (nb.size() != 6) return false;
        for (int n : nb) if (!land(n)) return false;
    }
    for (const auto& s : o.sites) {
        if (distance(p, s.pos) <= 1 + r) return false;
        if (s.second >= 0 && distance(p, s.second) <= 1 + r) return false;
    }
    if (kind == Collector) {
        if (!valid(ore) || distance(p, ore) != 1 || S.ore_ban[ore] > o.round) return false;
        bool ok_ore = false;
        for (const auto& m : o.ores) {
            if (m.pos == ore) { ok_ore = (m.left > 0 && m.owner == -1); break; }
        }
        if (!ok_ore) return false;
        for (const auto& pb : pending) {
            if (pb.kind == Collector && pb.ore == ore) return false;
        }
    } else if (ore != -1) {
        return false;
    }
    if (any_unit[p]) return false;
    if (r) for (int n : neighbors(p)) if (any_unit[n]) return false;

    bool in_range = false;
    for (const auto& b : o.buildings) {
        int br = radius(b.kind);
        int gap = distance(p, b.pos) - r - br;
        if (gap <= int(r || br)) return false;
        if (kind == Collector && ore == b.ore) return false;
        if (b.team != o.me) {
            if (gap <= (b.kind == Wall ? 3 : 9)) return false;
        } else if (b.left == 0 && extends(b.kind) && gap <= 5) {
            in_range = true;
        }
    }
    if (!in_range) return false;
    for (const auto& eb : S.enemy_blds) {
        int gap = distance(p, eb.pos) - r - radius(eb.kind);
        if (gap <= (eb.kind == Wall ? 3 : 9)) return false;
    }
    for (const auto& pb : pending) {
        int pr = radius(pb.kind);
        int gap = distance(p, pb.pos) - r - pr;
        if (gap <= int(r || pr)) return false;
    }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (int(i) == o.me || !o.alive[i]) continue;
        if (distance(p, o.bases[i]) - r - 1 <= 9) return false;
    }
    return true;
}

struct WorldCtx {
    std::vector<const Unit*> my_units;
    std::vector<const Unit*> enemy_units;
    std::vector<const Building*> my_blds;
    std::vector<const Building*> enemy_blds;
    std::array<bool, MAP_N> any_unit{};
    std::array<bool, MAP_N> enemy_unit_pos{};
    std::array<bool, MAP_N> friend_wall{};
    std::array<bool, MAP_N> enemy_wall{};
    std::array<bool, MAP_N> bld_block{};
    std::array<bool, MAP_N> bad_site_r0{};
    std::array<bool, MAP_N> bad_site_r1{};
    std::array<bool, MAP_N> ext_ok_r0{};
    std::array<bool, MAP_N> ext_ok_r1{};
    std::array<int, MAP_N> enemy_threat{};
    std::array<int, MAP_N> enemy_bld_threat{};
    std::array<bool, MAP_N> vis_now{};
    std::array<int, 21> my_cnt{};
    std::array<int, 21> my_bld_cnt{};
    std::array<int, 21> my_bld_done{};
    std::array<int, 21> enemy_vis_cnt{};
    int my_army_pow = 0;
    int my_t12_val = 0;
    int enemy_vis_pow = 0;
    int enemy_near_pow = 0;
    int enemy_near_cnt = 0;
    int enemy_base_pow = 0;
    int active_collectors = 0;
    int coll_building = 0;
    int target_team = -1;
    int target_base = -1;
    int my_shrines = 0;
    int max_enemy_shrines = 0;
    int my_base_hp = 1800;
    bool real_threat = false;
    bool base_threat = false;
    bool minor_threat = false;
    bool push_now = false;
    bool enemy_has_fort_near_goal = false;
    int orders_used = 0;
};

void build_spatial_build_grids(const Obs& o, WorldCtx& w) {
    w.bad_site_r0.fill(false);
    w.bad_site_r1.fill(false);
    w.ext_ok_r0.fill(false);
    w.ext_ok_r1.fill(false);

    auto mark_disc = [](std::array<bool, MAP_N>& arr, int c, int rad) {
        if (!valid(c)) return;
        int y0 = std::max(0, c / 50 - rad), y1 = std::min(49, c / 50 + rad);
        int x0 = std::max(0, c % 50 - rad - 2), x1 = std::min(49, c % 50 + rad + 2);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int q = y * 50 + x;
                if (distance(c, q) <= rad) arr[q] = true;
            }
        }
    };

    // Terrain constraints
    for (int p = 0; p < MAP_N; ++p) {
        char ch = o.tiles[p];
        if (ch != '.' && ch != '^') {
            w.bad_site_r0[p] = true;
            w.bad_site_r1[p] = true;
            for (int n : neighbors(p)) w.bad_site_r1[n] = true;
        }
        if (neighbors(p).size() != 6) w.bad_site_r1[p] = true;
        if (S.build_ban[p] > o.round) {
            w.bad_site_r0[p] = true;
            w.bad_site_r1[p] = true;
        }
    }
    // Shrines
    for (const auto& s : o.sites) {
        mark_disc(w.bad_site_r0, s.pos, 1);
        mark_disc(w.bad_site_r1, s.pos, 2);
        if (s.second >= 0) {
            mark_disc(w.bad_site_r0, s.second, 1);
            mark_disc(w.bad_site_r1, s.second, 2);
        }
    }
    // Visible units
    for (const auto& u : o.units) {
        if (valid(u.pos)) {
            w.bad_site_r0[u.pos] = true;
            w.bad_site_r1[u.pos] = true;
            for (int n : neighbors(u.pos)) w.bad_site_r1[n] = true;
        }
    }
    // Buildings (visible + remembered enemy + alive bases)
    auto apply_bld = [&](int team, int pos, int kind, int left) {
        int br = radius(kind);
        // gap <= int(r || br) -> distance <= r + br + int(r || br)
        mark_disc(w.bad_site_r0, pos, 0 + br + br);
        mark_disc(w.bad_site_r1, pos, 1 + br + 1);
        if (team != o.me) {
            int er = (kind == Wall ? 3 : 9);
            mark_disc(w.bad_site_r0, pos, br + er);
            mark_disc(w.bad_site_r1, pos, 1 + br + er);
        } else if (left == 0 && extends(kind)) {
            mark_disc(w.ext_ok_r0, pos, br + 5);
            mark_disc(w.ext_ok_r1, pos, 1 + br + 5);
        }
    };
    for (const auto& b : o.buildings) apply_bld(b.team, b.pos, b.kind, b.left);
    for (const auto& eb : S.enemy_blds) apply_bld(eb.team, eb.pos, eb.kind, eb.left);
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (int(i) == o.me || !o.alive[i]) continue;
        apply_bld(int(i), o.bases[i], Base, 0);
    }
}

bool can_place_build_fast(const Obs& o, const WorldCtx& w, int kind, int p, int ore,
                          int money_left, const std::vector<PendingBuild>& pending) {
    if (kind <= Base || !o.unlocked(kind) || !valid(p) || money_left < prices[kind]) return false;
    int r = radius(kind);
    if (r ? (w.bad_site_r1[p] || !w.ext_ok_r1[p]) : (w.bad_site_r0[p] || !w.ext_ok_r0[p])) return false;
    if (kind == Collector) {
        if (!valid(ore) || distance(p, ore) != 1 || S.ore_ban[ore] > o.round) return false;
        bool ok_ore = false;
        for (const auto& m : o.ores) {
            if (m.pos == ore) { ok_ore = (m.left > 0 && m.owner == -1); break; }
        }
        if (!ok_ore) return false;
        for (const auto& b : o.buildings) if (b.kind == Collector && b.ore == ore) return false;
        for (const auto& pb : pending) if (pb.kind == Collector && pb.ore == ore) return false;
    } else if (ore != -1) {
        return false;
    }
    for (const auto& pb : pending) {
        int pr = radius(pb.kind);
        int gap = distance(p, pb.pos) - r - pr;
        if (gap <= int(r || pr)) return false;
    }
    return true;
}

int choose_enemy_target(const Obs& o) {
    int best_t = -1;
    double best_sc = -1e18;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (int(i) == o.me || !o.alive[i]) continue;
        int d = valid(S.my_base) ? distance(S.my_base, o.bases[i]) : 25;
        int bhp = 2400;
        for (const auto& eb : S.enemy_blds) {
            if (eb.team == int(i) && eb.kind == Base) bhp = eb.hp;
        }
        int sh = 0;
        for (const auto& s : o.sites) if (s.owner == int(i)) ++sh;
        double sc = -d * 1.4 - bhp * 0.009 + sh * 14.0;
        if (S.num_players > 2) {
            if (bhp < 1300) sc += 30.0;
            if (int(i) == S.last_target_team) sc += 10.0;
        }
        if (sc > best_sc) { best_sc = sc; best_t = int(i); }
    }
    return best_t;
}

void build_world_ctx(const Obs& o, WorldCtx& w) {
    w.any_unit.fill(false);
    w.enemy_unit_pos.fill(false);
    w.friend_wall.fill(false);
    w.enemy_wall.fill(false);
    w.bld_block.fill(false);
    w.enemy_threat.fill(0);
    w.enemy_bld_threat.fill(0);
    w.vis_now.fill(false);
    w.my_cnt.fill(0);
    w.my_bld_cnt.fill(0);
    w.my_bld_done.fill(0);
    w.enemy_vis_cnt.fill(0);

    for (int p : o.visible) if (valid(p)) w.vis_now[p] = true;

    for (const auto& b : o.buildings) {
        if (b.team == o.me) {
            w.my_blds.push_back(&b);
            if (is_bld_kind(b.kind)) {
                ++w.my_bld_cnt[b.kind];
                if (b.left == 0) ++w.my_bld_done[b.kind];
                if (b.kind == Base) w.my_base_hp = b.hp;
                if (b.kind == Wall && b.left == 0 && valid(b.pos)) w.friend_wall[b.pos] = true;
                if (b.kind == Collector && b.left > 0) ++w.coll_building;
                if (b.kind == Collector && b.left == 0 && valid(b.ore)) {
                    for (const auto& m : o.ores) {
                        if (m.pos == b.ore && m.left != 0) { ++w.active_collectors; break; }
                    }
                }
            }
        } else {
            w.enemy_blds.push_back(&b);
            if (b.kind == Wall && valid(b.pos)) w.enemy_wall[b.pos] = true;
        }
        bool passable_fw = (b.team == o.me && b.kind == Wall && b.left == 0);
        if (!passable_fw && valid(b.pos)) {
            w.bld_block[b.pos] = true;
            if (radius(b.kind)) for (int n : neighbors(b.pos)) w.bld_block[n] = true;
        }
    }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (!o.alive[i]) continue;
        int bp = o.bases[i];
        if (valid(bp)) {
            w.bld_block[bp] = true;
            for (int n : neighbors(bp)) w.bld_block[n] = true;
        }
    }

    int near_my_pow = 0;
    for (const auto& u : o.units) {
        if (valid(u.pos)) w.any_unit[u.pos] = true;
        if (u.team == o.me) {
            w.my_units.push_back(&u);
            if (is_unit_kind(u.kind)) {
                ++w.my_cnt[u.kind];
                if (u.kind != Scout && u.kind != Medic) w.my_army_pow += prices[u.kind];
                if (u.kind >= Spear && u.kind <= Rider) w.my_t12_val += prices[u.kind];
                if (valid(S.my_base) && distance(u.pos, S.my_base) <= 13 && u.kind != Scout) {
                    near_my_pow += prices[u.kind];
                }
            }
        } else {
            w.enemy_units.push_back(&u);
            if (is_unit_kind(u.kind)) {
                ++w.enemy_vis_cnt[u.kind];
                w.enemy_vis_pow += prices[u.kind];
            }
            if (valid(u.pos)) w.enemy_unit_pos[u.pos] = true;
            bool near_mine = false;
            if (valid(S.my_base) && distance(u.pos, S.my_base) <= 12) near_mine = true;
            if (!near_mine) {
                for (const auto* mb : w.my_blds) {
                    if ((mb->kind == Collector || mb->kind == Castle || mb->kind == Academy) &&
                        distance(u.pos, mb->pos) <= 5) {
                        near_mine = true; break;
                    }
                }
            }
            if (near_mine) {
                int ep = (is_unit_kind(u.kind) ? prices[u.kind] : 30);
                if (u.kind == Sapper || u.kind == Ballista || u.kind == Trebuchet) ep += 60;
                w.enemy_near_pow += ep;
                if (valid(S.my_base) && distance(u.pos, S.my_base) <= 13) w.enemy_base_pow += ep;
                ++w.enemy_near_cnt;
            }
            int rng = eff_range(u.kind, S.enemy_mask_est);
            int tr = fast(u.kind) ? rng + 2 : rng + 1;
            int dmg = (u.kind == Medic) ? 0 : combatPower(u.kind, S.enemy_mask_est);
            if (u.kind == Gunner || u.kind == Trebuchet) dmg /= 2;
            if (dmg > 0 && valid(u.pos)) {
                int y0 = std::max(0, u.pos / 50 - tr), y1 = std::min(49, u.pos / 50 + tr);
                int x0 = std::max(0, u.pos % 50 - tr - 2), x1 = std::min(49, u.pos % 50 + tr + 2);
                for (int y = y0; y <= y1; ++y) {
                    for (int x = x0; x <= x1; ++x) {
                        int q = y * 50 + x;
                        int d = distance(u.pos, q);
                        if (d <= tr) w.enemy_threat[q] += (d <= rng ? dmg : dmg * 2 / 3);
                    }
                }
            }
        }
    }

    for (const auto& eb : S.enemy_blds) {
        if (eb.left > 0) continue;
        int rng = 0, dmg = 0;
        if (eb.kind == Tower) { rng = eff_range(Tower, S.enemy_mask_est); dmg = 20; }
        else if (eb.kind == Castle) { rng = eff_range(Castle, S.enemy_mask_est); dmg = 56; }
        else if (eb.kind == Cannon) { rng = eff_range(Cannon, S.enemy_mask_est); dmg = 37; }
        else if (eb.kind == Base && eb.team >= 0 && eb.team < 4 && S.enemy_max_age[eb.team] >= 2) {
            rng = 5; dmg = 20;
        }
        if (dmg > 0 && valid(eb.pos)) {
            int y0 = std::max(0, eb.pos / 50 - rng), y1 = std::min(49, eb.pos / 50 + rng);
            int x0 = std::max(0, eb.pos % 50 - rng - 2), x1 = std::min(49, eb.pos % 50 + rng + 2);
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    int q = y * 50 + x;
                    if (distance(eb.pos, q) <= rng) {
                        w.enemy_bld_threat[q] += dmg;
                        w.enemy_threat[q] += dmg;
                    }
                }
            }
        }
    }

    std::array<int, 4> sh_cnt{};
    for (const auto& s : o.sites) if (s.owner >= 0 && s.owner < 4) ++sh_cnt[s.owner];
    w.my_shrines = (o.me >= 0 && o.me < 4) ? sh_cnt[o.me] : 0;
    for (int i = 0; i < 4; ++i) {
        if (i != o.me && sh_cnt[i] > w.max_enemy_shrines) w.max_enemy_shrines = sh_cnt[i];
    }

    w.target_team = choose_enemy_target(o);
    S.last_target_team = w.target_team;
    if (w.target_team >= 0 && w.target_team < int(o.bases.size())) w.target_base = o.bases[w.target_team];

    int fort_def = w.my_bld_done[Castle] * 220 + w.my_bld_done[Tower] * 90 + w.my_bld_done[Cannon] * 140;
    w.minor_threat = (w.enemy_near_cnt >= 1 && w.enemy_near_pow >= 25);
    w.base_threat = (w.enemy_base_pow >= 120 && w.enemy_base_pow > (near_my_pow + fort_def) * 0.65) ||
                    (w.enemy_base_pow >= 280);
    w.real_threat = (w.enemy_near_pow >= 90 && w.enemy_near_pow > (near_my_pow + fort_def) * 0.55) ||
                    (w.enemy_near_pow >= 160) ||
                    (o.age == 1 && w.enemy_near_pow >= 60 && near_my_pow < w.enemy_near_pow);
    build_spatial_build_grids(o, w);

    // Push wave logic: fort-aware & siege-aware!
    int enemy_fort_cnt = 0;
    for (const auto& eb : S.enemy_blds) {
        if (eb.team == w.target_team && (eb.kind == Castle || eb.kind == Tower || eb.kind == Cannon)) {
            ++enemy_fort_cnt;
        }
    }
    w.enemy_has_fort_near_goal = (enemy_fort_cnt > 0);
    bool have_siege = (w.my_cnt[Trebuchet] >= 1 || w.my_cnt[Ballista] >= 1 || w.my_cnt[Sapper] >= 2);
    int base_thresh = (o.age == 1) ? 260 : (o.age == 2 ? 500 : 750);
    if (S.num_players > 2) base_thresh += 140;
    if (enemy_fort_cnt > 0 && !have_siege) base_thresh += 220;
    if (o.round >= 470 && w.my_shrines < w.max_enemy_shrines) base_thresh -= 220;
    if (o.round >= 560 && w.my_shrines <= w.max_enemy_shrines) base_thresh -= 150;

    bool strong_enough = (w.my_army_pow >= base_thresh &&
                          (w.my_army_pow >= w.enemy_vis_pow * 1.15 || have_siege || o.pop >= o.cap * 3 / 4));
    if (strong_enough) {
        S.attack_timer = 35;
    } else if (S.attack_timer > 0) {
        if (w.real_threat || (w.my_army_pow < w.enemy_vis_pow * 0.72 && !have_siege)) {
            S.attack_timer = 0;
        } else {
            --S.attack_timer;
        }
    }
    w.push_now = (S.attack_timer > 0 && !w.real_threat);
}

int find_best_site(const Obs& o, const WorldCtx& w, int kind, int money_left,
                   const std::vector<PendingBuild>& pending,
                   int prefer_pos, int avoid_threat_w = 2) {
    if (money_left < prices[kind] || !o.unlocked(kind)) return -1;
    int best_p = -1;
    double best_sc = -1e18;
    int r = radius(kind);
    for (int p = 0; p < MAP_N; ++p) {
        if (r ? (w.bad_site_r1[p] || !w.ext_ok_r1[p]) : (w.bad_site_r0[p] || !w.ext_ok_r0[p])) continue;
        if (!can_place_build_fast(o, w, kind, p, -1, money_left, pending)) continue;
        double sc = 0.0;
        if (valid(prefer_pos)) sc -= distance(p, prefer_pos) * 3.0;
        if (valid(S.my_base) && (kind == Barracks || kind == Academy)) {
            sc -= distance(p, S.my_base) * 0.7;
        }
        if (o.tiles[p] == '^' && (kind == Tower || kind == Castle || kind == Cannon || kind == Beacon)) {
            sc += 12.0;
        }
        if (kind == Workshop) {
            int prod = 0;
            for (const auto* mb : w.my_blds) {
                if (mb->kind == Castle || mb->kind == Barracks) {
                    int gap = distance(p, mb->pos) - radius(kind) - radius(mb->kind);
                    if (gap <= 3) prod += (mb->kind == Castle ? 5 : 2);
                }
            }
            if (prod == 0) sc -= 80.0;
            sc += prod * 20.0;
        }
        if (kind == Barracks && w.my_bld_cnt[Workshop] >= 1) {
            for (const auto* mb : w.my_blds) {
                if (mb->kind == Workshop) {
                    int gap = distance(p, mb->pos) - radius(kind) - radius(mb->kind);
                    if (gap <= 3) sc += 25.0;
                }
            }
        }
        if (kind == Castle && valid(w.target_base)) {
            sc -= distance(p, w.target_base) * 0.45;
        }
        sc -= w.enemy_threat[p] * 0.28 * avoid_threat_w;
        if (sc > best_sc) { best_sc = sc; best_p = p; }
    }
    return best_p;
}

bool find_best_collector_site(const Obs& o, const WorldCtx& w, int money_left,
                              const std::vector<PendingBuild>& pending,
                              int& out_pos, int& out_ore, bool& any_site_exists) {
    out_pos = -1; out_ore = -1; any_site_exists = false;
    double best_sc = -1e18;
    for (const auto& m : o.ores) {
        if (!valid(m.pos) || m.owner != -1 || m.left <= 0 || S.ore_ban[m.pos] > o.round) continue;
        bool already = false;
        for (const auto& b : o.buildings) if (b.kind == Collector && b.ore == m.pos) { already = true; break; }
        if (already) continue;
        for (const auto& pb : pending) if (pb.kind == Collector && pb.ore == m.pos) { already = true; break; }
        if (already) continue;
        bool rich = (o.tiles[m.pos] == '*');
        for (int n : neighbors(m.pos)) {
            if (!can_place_build_fast(o, w, Collector, n, m.pos, std::max(money_left, prices[Collector]), pending)) {
                continue;
            }
            any_site_exists = true;
            if (money_left < prices[Collector]) continue;
            double sc = (rich ? 120.0 : 40.0) + m.left * 0.02 - w.enemy_threat[n] * 1.1;
            if (valid(S.my_base)) sc -= distance(n, S.my_base) * 2.0;
            if (valid(w.target_base) && distance(n, w.target_base) < 12) sc -= 80.0;
            if (o.tiles[n] == '^') sc += 3.0;
            if (sc > best_sc) { best_sc = sc; out_pos = n; out_ore = m.pos; }
        }
    }
    return out_pos >= 0;
}

int find_expand_beacon_site(const Obs& o, const WorldCtx& w, int money_left,
                            const std::vector<PendingBuild>& pending) {
    for (const auto* b : w.my_blds) {
        if (b->left > 0 && b->kind == Beacon) return -1;
    }
    for (const auto& pb : pending) {
        if (pb.kind == Beacon) return -1;
    }
    int max_ext_d = (o.round >= 250) ? 24 : 18;
    int goal = -1;
    double best_g = -1e18;
    for (const auto& m : o.ores) {
        if (!valid(m.pos) || m.owner >= 0 || m.left == 0 || S.ore_ban[m.pos] > o.round) continue;
        if (S.ore_mem[m.pos].owner >= 0) continue;
        // Skip if this ore already has a buildable Collector site!
        bool has_coll = false;
        for (const auto& b : o.buildings) if (b.kind == Collector && b.ore == m.pos) { has_coll = true; break; }
        if (has_coll) continue;
        bool has_site = false;
        for (int n : neighbors(m.pos)) {
            if (can_place_build_fast(o, w, Collector, n, m.pos, std::max(money_left, prices[Collector]), pending)) {
                has_site = true; break;
            }
        }
        if (has_site) continue;
        int min_d = INF;
        for (const auto* b : w.my_blds) {
            if (extends(b->kind)) {
                int d = distance(m.pos, b->pos) - radius(b->kind);
                if (d < min_d) min_d = d;
            }
        }
        if (min_d <= 4 || min_d > max_ext_d) continue;
        if (valid(w.target_base) && distance(m.pos, w.target_base) < 14) continue;
        bool rich = (o.tiles[m.pos] == '*');
        double sc = (rich ? 75.0 : 25.0) - min_d * 2.5;
        if (m.owner == -1 && m.left > 0) sc += 35.0;
        if (valid(S.my_base)) sc -= distance(m.pos, S.my_base) * 0.6;
        if (sc > best_g) { best_g = sc; goal = m.pos; }
    }
    if (!valid(goal)) return -1;
    int old_min = INF;
    for (const auto* b : w.my_blds) {
        if (b->left == 0 && extends(b->kind)) {
            int d = distance(goal, b->pos) - radius(b->kind);
            if (d < old_min) old_min = d;
        }
    }
    // Avoid expanding Beacons straight into heavy enemy army threat
    int bp = find_best_site(o, w, Beacon, money_left, pending, goal, 4);
    if (!valid(bp) || distance(goal, bp) >= old_min || w.enemy_threat[bp] > 40) return -1;
    return bp;
}

int pick_train_unit(const Obs& o, const WorldCtx& w, int bld_kind, bool need_ore_scout) {
    bool is_castle = (bld_kind == Castle);
    bool have_pow = (o.mask & (1 << Powder)) != 0;
    bool have_vet = (o.mask & (1 << Veterans)) != 0;
    int e_cav = S.enemy_cnt_mem[Knight] + S.enemy_cnt_mem[Rider] + S.enemy_cnt_mem[Scout];
    int e_rng = S.enemy_cnt_mem[Archer] + S.enemy_cnt_mem[Rider];
    int e_gun = S.enemy_cnt_mem[Gunner];
    int e_inf = S.enemy_cnt_mem[Spear] + S.enemy_cnt_mem[Shield] + S.enemy_cnt_mem[Sapper];
    int e_fort = 0;
    for (const auto& eb : S.enemy_blds) {
        if (eb.kind == Castle || eb.kind == Tower || eb.kind == Cannon) ++e_fort;
    }

    int total_combat = 0;
    for (int k = Spear; k <= Trebuchet; ++k) {
        if (k != Scout && k != Medic) total_combat += w.my_cnt[k];
    }

    // Keep 1 scout alive early until home ores (dist<=13) & shrines are checked
    if (!is_castle && o.round < 180) {
        int want_sc = (o.round < 25 || (need_ore_scout && o.round < 80)) ? 1 : 0;
        if (w.my_cnt[Scout] < want_sc) return Scout;
    }

    if (o.age == 1) {
        if (total_combat == 0) return Spear;
        if (e_cav >= 2 && w.my_cnt[Spear] < e_cav + 1) return Spear;
        if (e_rng >= 2 && w.my_cnt[Shield] * 2 < e_rng + 2) return Shield;
        if (total_combat >= 6 && w.my_cnt[Medic] < 1 && !w.real_threat) return Medic;
        int wsp = 2 + std::max(0, e_cav);
        int wsh = 2 + std::max(0, e_rng + 1);
        int war = 2 + std::max(0, e_inf / 2);
        double rs = double(w.my_cnt[Spear]) / wsp;
        double rh = double(w.my_cnt[Shield]) / wsh;
        double ra = double(w.my_cnt[Archer]) / war;
        if (rh <= rs && rh <= ra) return Shield;
        if (rs <= ra) return Spear;
        return Archer;
    }

    // Age 3 with Powder
    if (o.age >= 3 && have_pow) {
        int want_treb = (e_fort >= 2 && total_combat >= 24) ? 6 : (e_fort >= 1 ? 3 : 2);
        if (total_combat >= 18 && want_treb < 4) want_treb = 4;
        if (is_castle && w.my_cnt[Trebuchet] < want_treb && total_combat >= 6 && o.pop + 2 <= o.cap) {
            return Trebuchet;
        }
        int tanks = w.my_cnt[Knight] + w.my_cnt[Shield] + w.my_cnt[Gunner] / 2;
        int want_med = std::min(6, std::max(1, tanks / 3));
        if (w.my_cnt[Medic] < want_med && total_combat >= 5) return Medic;

        // Avoid feeding Shields into enemy Gunners (100 dmg flat!)
        // Against mass Archers/Riders/Ballistas (without Gunners), Shields + Knights shred them!
        int e_siege = S.enemy_cnt_mem[Ballista] + S.enemy_cnt_mem[Trebuchet];
        int want_k = 8 + (have_vet ? 2 : 0) + e_gun + e_siege * 2 + (e_rng >= 5 ? 2 : 0);
        int want_g = 6 + S.enemy_cnt_mem[Shield] + S.enemy_cnt_mem[Spear] / 2;
        int want_sp = (e_cav <= 1) ? 2 : std::max(3, S.enemy_cnt_mem[Knight] + e_cav / 2 + 1);
        int want_sh = (e_gun >= 2 && e_gun * 3 >= e_rng) ? 0 : std::min(10, std::max(2, e_rng / 2 + 2));
        int want_b = (w.my_cnt[Trebuchet] < 2) ? 2 : 1;
        int want_r = (S.num_players > 2) ? 1 : 0;

        if (is_castle) {
            double rk = double(w.my_cnt[Knight]) / std::max(1, want_k);
            double rg = double(w.my_cnt[Gunner]) / std::max(1, want_g);
            double rb = double(w.my_cnt[Ballista]) / std::max(1, want_b);
            if (rk <= rg && rk <= rb) return Knight;
            if (rg <= rb) return Gunner;
            return Ballista;
        } else {
            double rg = double(w.my_cnt[Gunner]) / std::max(1, want_g);
            double rsp = double(w.my_cnt[Spear]) / std::max(1, want_sp);
            double rk = double(w.my_cnt[Knight]) / std::max(1, want_k);
            double rsh = (want_sh > 0) ? (double(w.my_cnt[Shield]) / want_sh) : 100.0;
            double rr = (want_r > 0) ? (double(w.my_cnt[Rider]) / want_r) : 100.0;
            if (rsp <= rg && rsp <= rk && rsp <= rsh && rsp <= rr) return Spear;
            if (rg <= rk && rg <= rsh && rg <= rr) return Gunner;
            if (rk <= rsh && rk <= rr) return Knight;
            if (rsh <= rr) return Shield;
            return Rider;
        }
    }

    // Age 2 (or Age 3 pre-Powder)
    int e_siege = S.enemy_cnt_mem[Ballista] + S.enemy_cnt_mem[Trebuchet];
    int tanks = w.my_cnt[Knight] + w.my_cnt[Shield];
    int want_med = std::min(5, std::max(1, tanks / 3));
    if (w.my_cnt[Medic] < want_med && total_combat >= 4) return Medic;
    int want_ball = (e_fort >= 1 ? 2 : 1);
    if (total_combat >= 12 && e_fort >= 1) want_ball = 3;
    if (is_castle && w.my_cnt[Ballista] < want_ball && total_combat >= 5) return Ballista;
    if (e_siege >= 2 && w.my_cnt[Knight] < e_siege + 1) return Knight;
    if (S.enemy_cnt_mem[Knight] >= 2 && w.my_cnt[Spear] < std::min(7, S.enemy_cnt_mem[Knight] + 2)) return Spear;
    if (e_cav >= 2 && w.my_cnt[Spear] < e_cav + 1 && e_siege == 0) return Spear;

    int want_k = 8 + (e_rng >= 4 ? 2 : 0) + e_siege * 2;
    int want_r = (S.num_players > 2) ? 1 : 0;
    int want_sp = (e_cav <= 1) ? 2 : std::max(2, e_cav + (e_siege >= 2 ? 0 : 1));
    int want_sh = (e_gun >= 2 && e_gun * 3 >= e_rng) ? 0
                : ((e_rng >= e_cav * 2 && e_rng >= 4) ? std::min(9, std::max(3, e_rng / 2 + 2))
                : ((e_cav >= 3 || e_siege >= 2) ? std::min(5, std::max(1, e_rng / 2))
                                                : std::min(7, std::max(2, e_rng / 2 + 2))));
    int want_ar = std::max(1, e_inf / 2);
    if (is_castle) {
        if (want_r == 0 || double(w.my_cnt[Knight]) / want_k <= double(w.my_cnt[Rider]) / want_r) return Knight;
        return Rider;
    } else {
        double rsp = double(w.my_cnt[Spear]) / want_sp;
        double rsh = double(w.my_cnt[Shield]) / want_sh;
        double rar = double(w.my_cnt[Archer]) / want_ar;
        double rk = double(w.my_cnt[Knight]) / want_k;
        if (rsp <= rk && rsp <= rsh && rsp <= rar) return Spear;
        if (rsh <= rk && rsh <= rar) return Shield;
        if (rk <= rar) return Knight;
        return Archer;
    }
}

void plan_economy(const Obs& o, WorldCtx& w, Commands& c,
                  std::vector<PendingBuild>& pending) {
    int money_left = o.money;
    int pop_left = o.cap - o.pop;
    auto push_build = [&](int kind, int pos, int ore = -1) -> bool {
        if (w.orders_used >= MAX_ORDERS || money_left < prices[kind]) return false;
        if (!o.can_build(kind, pos, ore)) return false;
        int idx = int(c.orders.size());
        c.build(kind, pos, ore);
        ++w.orders_used;
        pending.push_back({idx, kind, pos, ore});
        money_left -= prices[kind];
        return true;
    };

    // Check if unknown ores remain near base (keeps scout alive; cap dist to 13 so scout contests shrines fast!)
    bool need_ore_scout = false;
    for (const auto& m : o.ores) {
        if (m.owner == -2 && !S.visited[m.pos] && valid(S.my_base) &&
            distance(S.my_base, m.pos) <= 13) {
            need_ore_scout = true; break;
        }
    }

    // Helper: choose next tech
    auto pick_next_tech = [&]() -> int {
        bool need_m = !(o.mask & (1 << Mining));
        bool need_v = !(o.mask & (1 << Veterans));
        bool need_p = !(o.mask & (1 << Powder));
        int e_fort = 0;
        for (const auto& eb : S.enemy_blds) if (eb.kind == Castle || eb.kind == Cannon || eb.kind == Tower) ++e_fort;
        if (need_v && (w.my_t12_val >= 850 || (w.my_t12_val >= 650 && (w.real_threat || o.round >= 320)))) return Veterans;
        if (need_p && (e_fort >= 2 || o.round >= 260)) return Powder;
        if (need_m && w.active_collectors >= 6 && o.round < 440 && !w.base_threat) return Mining;
        if (need_p) return Powder;
        if (need_v) return Veterans;
        if (need_m) return Mining;
        return -1;
    };

    // 1. Immediate Academy Research
    if (o.age >= 3 && o.research < 0 && w.my_bld_done[Academy] >= 1 && w.orders_used < MAX_ORDERS) {
        int t = pick_next_tech();
        if (t >= 0 && o.can_research(t) && money_left >= tech_price(t)) {
            c.research(t);
            ++w.orders_used;
            money_left -= tech_price(t);
        }
    }

    // Check collector availability (count active + under-construction, ignore depleted!)
    int cur_coll = w.active_collectors + w.coll_building;
    int target_coll = (o.age == 1) ? 5 : (o.age == 2 ? 10 : 16);
    if (o.round > 780) target_coll = 0;
    int urgent_coll = (o.age == 1) ? 3 : (o.age == 2 ? 6 : 10);
    if (o.round > 780) urgent_coll = 0;

    int cp = -1, co = -1;
    bool coll_site_exists = false;
    find_best_collector_site(o, w, money_left, pending, cp, co, coll_site_exists);

    // 2. First Barracks ASAP
    if (w.my_bld_cnt[Barracks] == 0 && o.unlocked(Barracks) && money_left >= prices[Barracks]) {
        int pref = S.my_base;
        if (valid(w.target_base) && valid(S.my_base)) {
            for (int n : neighbors(S.my_base)) {
                if (distance(n, w.target_base) < distance(pref, w.target_base)) pref = n;
            }
        }
        int p = find_best_site(o, w, Barracks, money_left, pending, pref, 2);
        if (valid(p)) {
            push_build(Barracks, p);
            // Recompute collector site after Barracks is placed in pending!
            find_best_collector_site(o, w, money_left, pending, cp, co, coll_site_exists);
        }
    }

    // 3. Urgent Collectors (BEFORE training spends our bank below 70g!)
    if (cur_coll < urgent_coll && valid(cp) && money_left >= prices[Collector] &&
        can_place_build_fast(o, w, Collector, cp, co, money_left, pending)) {
        if (push_build(Collector, cp, co)) {
            ++cur_coll;
            find_best_collector_site(o, w, money_left, pending, cp, co, coll_site_exists);
        }
    }

    // 4. First Castle ASAP in Age 2! (Build defensively near Base when behind on shrines/under pressure!)
    if (o.age >= 2 && w.my_bld_cnt[Castle] == 0 && money_left >= prices[Castle]) {
        int pref = S.my_base;
        bool backfoot = (w.base_threat || (w.my_shrines == 0 && w.enemy_near_pow > 0));
        if (!backfoot && !o.sites.empty() && valid(S.my_base)) {
            int bd = INF;
            for (const auto& s : o.sites) {
                int d = distance(S.my_base, s.pos);
                if (d < bd) { bd = d; pref = s.pos; }
            }
        }
        int p = find_best_site(o, w, Castle, money_left, pending, pref, backfoot ? 5 : 3);
        if (valid(p)) {
            push_build(Castle, p);
            find_best_collector_site(o, w, money_left, pending, cp, co, coll_site_exists);
        }
    }

    // 4b. Never stay stuck on 1 single Barracks in Age 2/3! (Throughput matters even when pop < cap!)
    if (o.age >= 2 && w.my_bld_cnt[Barracks] < 2 && money_left >= prices[Barracks] &&
        !(w.my_bld_cnt[Castle] == 0 && money_left >= 195)) {
        int p = find_best_site(o, w, Barracks, money_left, pending, S.my_base, 2);
        if (valid(p)) {
            push_build(Barracks, p);
            find_best_collector_site(o, w, money_left, pending, cp, co, coll_site_exists);
        }
    }

    // 5. Academy ASAP in Age 3!
    if (o.age >= 3 && w.my_bld_cnt[Academy] == 0 && money_left >= prices[Academy]) {
        int p = find_best_site(o, w, Academy, money_left, pending, S.my_base, 3);
        if (valid(p)) {
            push_build(Academy, p);
            find_best_collector_site(o, w, money_left, pending, cp, co, coll_site_exists);
        }
    }

    // 6. Age Upgrades! (Fast Age 2 around R64! Never rush Age 3 while losing map control!)
    bool want_age2 = (o.age == 1 && o.upgrade == 0 && w.my_bld_cnt[Barracks] >= 1 &&
                      (cur_coll >= 3 || (!coll_site_exists && cur_coll >= 2) || o.round >= 45) &&
                      (!w.base_threat || w.my_army_pow >= 120));
    bool map_losing = (w.my_shrines == 0 && w.max_enemy_shrines >= 2 && w.my_army_pow < 550 && o.round < 260);
    bool want_age3 = (o.age == 2 && o.upgrade == 0 && w.my_bld_done[Castle] >= 1 &&
                      (cur_coll >= 5 || o.income >= 18 || o.round >= 140) &&
                      (w.my_army_pow >= 380 || (o.income >= 26 && w.my_army_pow >= 280 && o.round >= 110) || o.round >= 250) &&
                      !map_losing && !w.real_threat && !w.base_threat);
    if (want_age2 && money_left >= 280 && w.orders_used < MAX_ORDERS) {
        c.upgrade(); ++w.orders_used; money_left -= 280; want_age2 = false;
    } else if (want_age3 && money_left >= 520 && w.orders_used < MAX_ORDERS) {
        c.upgrade(); ++w.orders_used; money_left -= 520; want_age3 = false;
    }

    // 6b. Early Beacon chain during Age 1->2 upgrade (or early Age 2) so 2nd ore cluster comes online before R100!
    int beacon_cap = (o.round >= 300) ? 12 : 8;
    if (!w.base_threat && cur_coll < 6 && !coll_site_exists && w.my_bld_cnt[Beacon] < beacon_cap &&
        o.round < 740 && ((o.age == 1 && o.upgrade > 0) || o.age >= 2) && money_left >= prices[Beacon]) {
        int early_bp = find_expand_beacon_site(o, w, money_left, pending);
        if (valid(early_bp) && push_build(Beacon, early_bp)) {
            // Re-check won't change coll_site_exists immediately, Beacon extends after 10 turns
        }
    }

    // 7. Compute SMART Non-Starving Reserve! (Use base_threat, never starve army into pop 5!)
    int cached_bp = -1;
    bool hard_tech_reserve = false;
    bool eco_floor_reserve = false;
    bool tower_def_reserve = false;
    int reserve = 0;
    if (!w.base_threat && cur_coll < 4 && coll_site_exists && w.my_army_pow >= 100) {
        reserve = std::max(reserve, prices[Collector]);
        eco_floor_reserve = true;
    }
    if (w.real_threat && o.age >= 2 && w.my_bld_cnt[Castle] == 0 && w.my_bld_cnt[Tower] == 0 &&
        w.my_army_pow >= 110 && money_left >= 60) {
        reserve = std::max(reserve, prices[Tower]);
        tower_def_reserve = true;
    }
    if (o.age >= 2 && w.my_bld_cnt[Castle] == 0 && w.my_army_pow >= 180 && money_left >= 150 && w.my_base_hp >= 1600) {
        reserve = std::max(reserve, prices[Castle]);
    }
    if (!w.base_threat) {
        if (w.my_bld_cnt[Barracks] == 0) reserve = std::max(reserve, prices[Barracks]);
        if (cur_coll < urgent_coll && coll_site_exists) reserve = std::max(reserve, prices[Collector]);
        if (want_age2) reserve = std::max(reserve, 280);
        if (o.age == 1 && o.upgrade > 0 && o.upgrade <= 14 && !w.real_threat) {
            reserve = std::max(reserve, prices[Castle]);
        }
        if (o.age >= 2 && w.my_bld_cnt[Castle] == 0 && !w.real_threat && (w.my_army_pow >= 180 || o.round >= 75)) {
            reserve = std::max(reserve, prices[Castle]);
        }
        if (want_age3) reserve = std::max(reserve, 520);
        if (o.age == 2 && o.upgrade > 0 && o.upgrade <= 14) reserve = std::max(reserve, prices[Academy]);
        if (o.age >= 3 && w.my_bld_cnt[Academy] == 0) reserve = std::max(reserve, prices[Academy]);
        if (o.age >= 3 && o.mask != 7) {
            bool need_save_tech = false;
            int nt = -1;
            if (o.research < 0) {
                nt = pick_next_tech();
                if (w.my_bld_done[Academy] >= 1) { need_save_tech = true; hard_tech_reserve = true; }
                else {
                    for (const auto* b : w.my_blds) {
                        if (b->kind == Academy && b->left <= 16) need_save_tech = true;
                    }
                }
            } else if (o.left <= 10) {
                int next_mask = o.mask | (1 << o.research);
                if (next_mask != 7) {
                    if (!(next_mask & (1 << Veterans)) && w.my_t12_val >= 650) nt = Veterans;
                    else if (!(next_mask & (1 << Powder))) nt = Powder;
                    else if (!(next_mask & (1 << Veterans))) nt = Veterans;
                    else if (!(next_mask & (1 << Mining))) nt = Mining;
                    need_save_tech = (nt >= 0);
                }
            }
            if (need_save_tech && nt >= 0) reserve = std::max(reserve, tech_price(nt));
        }
        if (cur_coll < target_coll && coll_site_exists) {
            reserve = std::max(reserve, prices[Collector]);
        }
        if (cur_coll < urgent_coll && !coll_site_exists && w.my_bld_cnt[Beacon] < beacon_cap && o.round < 740) {
            cached_bp = find_expand_beacon_site(o, w, std::max(money_left, prices[Beacon]), pending);
            if (valid(cached_bp)) reserve = std::max(reserve, prices[Beacon]);
        }
    }

    // 8. Emergency Defensive Tower / Cannon
    if (w.real_threat && w.my_bld_cnt[Tower] + w.my_bld_cnt[Castle] + w.my_bld_cnt[Cannon] < 3) {
        int def_k = (o.unlocked(Cannon) && money_left >= prices[Cannon]) ? Cannon : Tower;
        if (o.unlocked(def_k) && money_left >= prices[def_k]) {
            int threat_p = S.my_base;
            int bd = INF;
            for (const auto* eu : w.enemy_units) {
                if (valid(S.my_base)) {
                    int d = distance(S.my_base, eu->pos);
                    if (d < bd) { bd = d; threat_p = eu->pos; }
                }
            }
            int p = find_best_site(o, w, def_k, money_left, pending, threat_p, 0);
            if (valid(p)) push_build(def_k, p);
        }
    }

    // 9. More Collectors & Beacon chaining!
    if (cur_coll < target_coll && money_left >= prices[Collector] &&
        (cur_coll < urgent_coll || money_left - reserve >= 0) && valid(cp) &&
        can_place_build_fast(o, w, Collector, cp, co, money_left, pending)) {
        if (push_build(Collector, cp, co)) {
            ++cur_coll;
        }
    } else if (cur_coll < target_coll && !coll_site_exists && w.my_bld_cnt[Beacon] < beacon_cap &&
               o.round < 740 && !w.base_threat && money_left >= prices[Beacon] &&
               (cur_coll < urgent_coll || money_left - reserve >= prices[Beacon])) {
        int bp = valid(cached_bp) ? cached_bp : find_expand_beacon_site(o, w, money_left, pending);
        if (valid(bp) && can_place_build_fast(o, w, Beacon, bp, -1, money_left, pending)) push_build(Beacon, bp);
    }

    // 10. Workshop synergy (-2 work on Castle/Barracks!)
    if (w.my_bld_cnt[Workshop] == 0 &&
        (w.my_bld_cnt[Castle] >= 1 || w.my_bld_cnt[Barracks] >= 2) &&
        money_left - reserve >= prices[Workshop]) {
        int pref = S.my_base;
        for (const auto* b : w.my_blds) if (b->kind == Castle) { pref = b->pos; break; }
        int p = find_best_site(o, w, Workshop, money_left, pending, pref, 2);
        if (valid(p)) push_build(Workshop, p);
    }

    // 11. Scaling Barracks, 2nd..5th Castle, Forward Cannon (push all the way to max pop cap 110!)
    int want_bar = (o.age == 1) ? 3 : (o.age == 2 ? 5 : 7);
    int want_bar_thru = (o.age == 1) ? 1 : (o.age == 2 ? 2 : 3);
    int max_cap = (o.age == 1) ? 45 : (o.age == 2 ? 75 : 110);
    bool spare_cap_panic = (w.base_threat && o.cap - o.pop > 18);
    if (!spare_cap_panic && w.my_bld_cnt[Barracks] < want_bar &&
        (w.my_bld_cnt[Barracks] < want_bar_thru || o.cap - o.pop <= 11 || o.income >= 28 || money_left - reserve >= prices[Barracks] + 120) &&
        (o.cap < max_cap || money_left > 900) &&
        money_left - reserve >= prices[Barracks]) {
        int p = find_best_site(o, w, Barracks, money_left, pending, S.my_base, 2);
        if (valid(p)) push_build(Barracks, p);
    }
    int want_castle = (o.age >= 3) ? (money_left > 1400 ? 6 : 5) : 3;
    bool need_cap_castle = (o.cap < max_cap && o.cap - o.pop <= 12);
    if (!spare_cap_panic && o.age >= 2 && w.my_bld_cnt[Castle] < want_castle &&
        money_left - reserve >= prices[Castle] + (need_cap_castle ? 0 : (w.my_bld_cnt[Castle] == 1 ? 40 : 200))) {
        int pref = valid(w.target_base) ? w.target_base : S.my_base;
        if (!o.sites.empty() && valid(S.my_base)) {
            int bd = INF;
            for (const auto& s : o.sites) {
                int d = distance(S.my_base, s.pos);
                if (d < bd) { bd = d; pref = s.pos; }
            }
        }
        int p = find_best_site(o, w, Castle, money_left, pending, pref, 2);
        if (valid(p)) push_build(Castle, p);
    }
    int want_cannon = (money_left > 1400) ? 5 : 3;
    if (o.age >= 3 && o.unlocked(Cannon) && w.my_bld_cnt[Cannon] < want_cannon &&
        money_left - reserve >= prices[Cannon] + (money_left > 1000 ? 0 : 120)) {
        int pref = S.my_base;
        if (!o.sites.empty() && valid(S.my_base)) {
            int bd = INF;
            for (const auto& s : o.sites) {
                int d = distance(S.my_base, s.pos);
                if (d < bd) { bd = d; pref = s.pos; }
            }
        }
        int p = find_best_site(o, w, Cannon, money_left, pending, pref, 1);
        if (valid(p)) push_build(Cannon, p);
    }

    // 12. Train units (Castles first for 2x speed!)
    std::vector<const Building*> trainers;
    for (const auto* b : w.my_blds) {
        if (b->left == 0 && (b->kind == Castle || b->kind == Barracks)) {
            trainers.push_back(b);
        }
    }
    std::sort(trainers.begin(), trainers.end(), [](const Building* a, const Building* b) {
        if (a->kind != b->kind) return a->kind == Castle;
        return a->queue < b->queue;
    });

    // If enemy has a fort and we have Castle done, allow reserving for 1 Ballista/Trebuchet!
    bool save_for_siege = false;
    int siege_cost = 0;
    if (!w.real_threat && w.my_bld_done[Castle] >= 1 && w.enemy_has_fort_near_goal) {
        if (o.age >= 3 && (o.mask & (1 << Powder)) && w.my_cnt[Trebuchet] < 2 && o.pop + 2 <= o.cap) {
            save_for_siege = true; siege_cost = prices[Trebuchet];
        } else if (o.age == 2 && w.my_cnt[Ballista] < 1 && w.my_army_pow >= 250) {
            save_for_siege = true; siege_cost = prices[Ballista];
        }
    }

    for (const Building* b : trainers) {
        if (w.orders_used >= MAX_ORDERS) break;
        int max_q = (money_left > 1400) ? 4 : (money_left > 900 ? 3 : (money_left > 500 ? 2 : 1));
        if (b->queue >= max_q) continue;
        int k = pick_train_unit(o, w, b->kind, need_ore_scout);
        if (!o.unlocked(k) || pop_left < weight(k)) continue;

        int eff_res = reserve;
        if (tower_def_reserve) eff_res = std::max(eff_res, prices[Tower]);
        else if (eco_floor_reserve && w.my_army_pow >= 100) eff_res = std::max(eff_res, prices[Collector]);
        else if (w.base_threat) eff_res = 0;
        else if (hard_tech_reserve && w.my_army_pow >= 280) eff_res = reserve; // never starve Veterans/Powder/Mining!
        else if (w.real_threat && !want_age2 && !want_age3) eff_res = 0;
        else if (b->queue == 0 && o.age == 1 && w.my_army_pow < 110 && (k == Spear || k == Shield || k == Archer)) eff_res = 0;
        else if (b->queue == 0 && o.age == 2 && w.my_army_pow < 260 && w.my_bld_cnt[Collector] >= 3 && !want_age3) eff_res = 0;
        else if (b->queue == 0 && w.enemy_near_pow > w.my_army_pow * 0.6) eff_res = 0;
        else if (w.my_army_pow < w.enemy_vis_pow && b->queue == 0 &&
                 !((want_age2 && money_left >= 150) || (want_age3 && money_left >= 270))) {
            eff_res = std::min(eff_res, reserve / 2);
        }

        if (save_for_siege && b->kind != Castle && !is_siege_unit(k)) {
            eff_res = std::max(eff_res, siege_cost);
        }
        // Do not let scouts or minor units bypass urgent reserve
        if (money_left - eff_res < prices[k]) {
            if (b->queue == 0 && w.my_cnt[Spear] < 2 && k == Spear && money_left >= prices[Spear]) {
                // Emergency anti-scout spears
            } else {
                continue;
            }
        }
        c.train(b->id, k);
        ++w.orders_used;
        money_left -= prices[k];
        pop_left -= weight(k);
        ++w.my_cnt[k];
        if (k == Trebuchet || k == Ballista) save_for_siege = false;
    }
}

struct TargetChoice {
    int id = -1, pos = -1, kind = -1, dmg = 0;
    double score = -1e18;
    bool is_unit = false;
    bool kills = false;
};

double target_priority(int kind, bool is_unit) {
    if (is_unit) {
        switch (kind) {
            case Trebuchet: return 270.0;
            case Ballista: return 200.0;
            case Gunner: return 185.0;
            case Medic: return 165.0;
            case Knight: return 150.0;
            case Sapper: return 145.0;
            case Rider: return 120.0;
            case Archer: return 110.0;
            case Spear: return 88.0;
            case Shield: return 78.0;
            case Scout: return 55.0;
            default: return 50.0;
        }
    } else {
        switch (kind) {
            case Cannon: return 200.0;
            case Castle: return 185.0;
            case Base: return 175.0;
            case Tower: return 145.0;
            case Academy: return 120.0;
            case Collector: return 105.0;
            case Barracks: return 100.0;
            case Workshop: return 75.0;
            case Beacon: return 55.0;
            case Wall: return 38.0;
            default: return 40.0;
        }
    }
}

bool can_hit_tile(const Obs& o, int atk_k, int atk_pos, int atk_ready,
                  int tgt_k, int tgt_pos, bool tgt_is_unit, int atk_stat) {
    if (atk_k == Medic || atk_ready > 0) return false;
    if (atk_k == Ballista && atk_stat < 1) return false;
    if (atk_k == Trebuchet && atk_stat < 2) return false;
    if (!tgt_is_unit && (atk_k == Tower || atk_k == Cannon)) return false;
    int d = distance(atk_pos, tgt_pos);
    int rng = eff_range(atk_k, o.mask);
    if (d > rng) return false;
    if (atk_k == Trebuchet && d < 4) return false;
    bool direct = (atk_k == Archer || atk_k == Rider || atk_k == Gunner ||
                   atk_k == Tower || atk_k == Castle || atk_k == Cannon || atk_k == Ballista);
    if (direct && !check_los(atk_pos, tgt_pos, o.tiles, is_tall_bld(atk_k), (!tgt_is_unit && is_tall_bld(tgt_k)))) {
        return false;
    }
    return true;
}

TargetChoice pick_best_target_list(const Obs& o, const WorldCtx& w,
                                   int atk_k, int atk_pos, int atk_ready, int atk_stat,
                                   const std::vector<int>& u_idxs,
                                   const std::vector<int>& b_idxs,
                                   const std::vector<int>& ehp_u,
                                   const std::vector<int>& ehp_b,
                                   bool units_only = false) {
    TargetChoice best;
    if (atk_k == Medic || atk_ready > 0) return best;
    if (atk_k == Ballista && atk_stat < 1) return best;
    if (atk_k == Trebuchet && atk_stat < 2) return best;
    int splash = bld_splash(atk_k);

    for (int i : u_idxs) {
        const Unit* eu = w.enemy_units[i];
        int ehp = ehp_u[i];
        if (ehp <= 0) continue;
        int d_hex = distance(atk_pos, eu->pos);
        int rng = eff_range(atk_k, o.mask);
        if (d_hex > rng || (atk_k == Trebuchet && d_hex < 4)) continue;
        int wa = count_adj_walls(w.enemy_wall, eu->pos);
        int d = estimate_dmg(atk_k, atk_pos, o.mask, eu->kind, eu->pos, o.tiles, wa);
        if (d <= 0) continue;
        double eff = double(std::min(d, ehp));
        double sc = target_priority(eu->kind, true) * 0.65 + eff * 2.1;
        if (d >= ehp) sc += 125.0 + target_priority(eu->kind, true) * 0.85;
        if (counterDamage(atk_k, eu->kind, 100) > 100) sc += 50.0;
        if ((atk_k == Cannon || atk_k == Trebuchet || atk_k == Gunner) && ehp < d / 3) sc -= 40.0;
        if (valid(S.my_base) && distance(eu->pos, S.my_base) <= 10) sc += 32.0;
        // Branch-and-bound prune BEFORE expensive splash & LoS checks!
        double max_sp = (splash > 0) ? (6.0 * splash * 1.9) : 0.0;
        if (sc + max_sp <= best.score) continue;
        if (splash > 0) {
            int adj = 0;
            for (int j : u_idxs) {
                if (j != i && ehp_u[j] > 0 && distance(eu->pos, w.enemy_units[j]->pos) == 1) ++adj;
            }
            sc += adj * splash * 1.9;
            if (sc <= best.score) continue;
        }
        bool direct = (atk_k == Archer || atk_k == Rider || atk_k == Gunner ||
                       atk_k == Tower || atk_k == Castle || atk_k == Cannon || atk_k == Ballista);
        if (direct && d_hex > 1 && !check_los(atk_pos, eu->pos, o.tiles, is_tall_bld(atk_k), false)) continue;
        best = {eu->id, eu->pos, eu->kind, d, sc, true, (d >= ehp)};
    }

    if (units_only || atk_k == Tower || atk_k == Cannon || atk_k == Castle || atk_k == Base) {
        return best;
    }

    for (int i : b_idxs) {
        const Building* eb = w.enemy_blds[i];
        int ehp = ehp_b[i];
        if (ehp <= 0) continue;
        int hit_p = eb->pos;
        if (radius(eb->kind)) {
            int md = distance(atk_pos, eb->pos);
            for (int n : neighbors(eb->pos)) {
                int nd = distance(atk_pos, n);
                if (nd < md) { md = nd; hit_p = n; }
            }
        }
        if (!can_hit_tile(o, atk_k, atk_pos, atk_ready, eb->kind, hit_p, false, atk_stat)) {
            if (!can_hit_tile(o, atk_k, atk_pos, atk_ready, eb->kind, eb->pos, false, atk_stat)) continue;
            hit_p = eb->pos;
        }
        int d = estimate_dmg(atk_k, atk_pos, o.mask, eb->kind, hit_p, o.tiles, 0);
        if (d <= 0) continue;
        double sc = target_priority(eb->kind, false) * 0.55 + double(std::min(d, ehp)) * 1.5;
        if (d >= ehp) sc += 160.0;
        if (atk_k == Sapper || atk_k == Trebuchet || atk_k == Ballista) sc += 170.0;
        if (atk_k == Trebuchet && eb->kind == Wall) sc -= 60.0;
        if (best.id >= 0 && best.is_unit && atk_k != Sapper && atk_k != Trebuchet && atk_k != Ballista) {
            sc -= 85.0;
        }
        if (sc > best.score) best = {eb->id, eb->pos, eb->kind, d, sc, false, (d >= ehp)};
    }
    return best;
}

void apply_dmg(const WorldCtx& w, const TargetChoice& t,
               std::vector<int>& ehp_u, std::vector<int>& ehp_b) {
    if (t.id < 0) return;
    if (t.is_unit) {
        for (size_t i = 0; i < w.enemy_units.size(); ++i) {
            if (w.enemy_units[i]->id == t.id) { ehp_u[i] -= t.dmg; break; }
        }
    } else {
        for (size_t i = 0; i < w.enemy_blds.size(); ++i) {
            if (w.enemy_blds[i]->id == t.id) { ehp_b[i] -= t.dmg; break; }
        }
    }
}

void plan_military(const Obs& o, WorldCtx& w, Commands& c) {
    std::vector<int> ehp_u(w.enemy_units.size()), ehp_b(w.enemy_blds.size());
    for (size_t i = 0; i < w.enemy_units.size(); ++i) ehp_u[i] = w.enemy_units[i]->hp;
    for (size_t i = 0; i < w.enemy_blds.size(); ++i) ehp_b[i] = w.enemy_blds[i]->hp;

    std::vector<int> all_u(w.enemy_units.size()), all_b(w.enemy_blds.size());
    for (size_t i = 0; i < all_u.size(); ++i) all_u[i] = int(i);
    for (size_t i = 0; i < all_b.size(); ++i) all_b[i] = int(i);

    // 1. Building target selection (Castle, Cannon, Tower, Base T2/T3)
    for (const Building* b : w.my_blds) {
        if (b->left > 0 || w.orders_used >= MAX_ORDERS) continue;
        bool can_fire = (b->kind == Tower || b->kind == Castle || b->kind == Cannon ||
                         (b->kind == Base && o.age >= 2));
        if (!can_fire || b->ready > 0) continue;
        int rng = eff_range(b->kind, o.mask);
        std::vector<int> near_u;
        for (size_t i = 0; i < w.enemy_units.size(); ++i) {
            if (ehp_u[i] > 0 && distance(b->pos, w.enemy_units[i]->pos) <= rng) near_u.push_back(int(i));
        }
        if (near_u.empty()) continue;
        TargetChoice t = pick_best_target_list(o, w, b->kind, b->pos, b->ready, 10, near_u, {}, ehp_u, ehp_b, true);
        if (t.id >= 0) {
            c.attack(b->id, t.id);
            ++w.orders_used;
            apply_dmg(w, t, ehp_u, ehp_b);
        }
    }

    // Substep collision tracking: step1_occ for substep 1, step2_occ for substep 2
    std::array<int, MAP_N> step1_occ, step2_occ, cur_my_id;
    step1_occ.fill(-1);
    step2_occ.fill(-1);
    cur_my_id.fill(-1);
    for (const Unit* u : w.my_units) {
        if (valid(u->pos)) cur_my_id[u->pos] = u->id;
    }

    auto tile_free_static = [&](int p) -> bool {
        if (!valid(p) || !walkableTerrain(o.tiles[p])) return false;
        if (w.bld_block[p] || w.enemy_unit_pos[p]) return false;
        return true;
    };

    // Determine if we have active forward siege ALREADY IN FIRING RANGE of a healthy fort!
    // Never freeze a huge army waiting for a Trebuchet stuck 12+ tiles away!
    int siege_anchor = -1;
    int siege_target_fort = -1;
    int siege_target_hp = 9999;
    bool siege_is_treb = false;
    bool big_swarm = (w.my_army_pow >= 1800 || o.pop >= 65 ||
                      (w.my_army_pow >= 1100 && w.my_army_pow >= w.enemy_vis_pow * 2.0));
    if (!big_swarm) {
        for (int pass = 0; pass < 2 && !valid(siege_anchor); ++pass) {
            int max_rng = (pass == 0 ? 9 : 6);
            for (const Unit* u : w.my_units) {
                if (pass == 0 && u->kind != Trebuchet) continue;
                if (pass == 1 && u->kind != Ballista) continue;
                for (const auto& eb : S.enemy_blds) {
                    if (is_fort_bld(eb.kind) && eb.hp > 350 &&
                        distance(u->pos, eb.pos) - radius(eb.kind) <= max_rng) {
                        siege_anchor = u->pos;
                        siege_target_fort = eb.pos;
                        siege_target_hp = eb.hp;
                        siege_is_treb = (pass == 0);
                        break;
                    }
                }
                if (valid(siege_anchor)) break;
            }
        }
    }

    // Compute rally point
    int rally = S.my_base;
    {
        int anchor = S.my_base;
        for (const Building* b : w.my_blds) {
            if (b->kind == Castle && b->left == 0) anchor = b->pos;
        }
        int best_sh = valid(w.target_base) ? w.target_base : S.my_base;
        if (!o.sites.empty() && valid(S.my_base)) {
            int bd = INF;
            for (const auto& s : o.sites) {
                int d = distance(S.my_base, s.pos);
                if (d < bd) { bd = d; best_sh = s.pos; }
            }
        }
        int best_sc = -INF;
        bool hold_home = (w.enemy_near_pow > 0 && w.my_army_pow < w.enemy_vis_pow * 1.15);
        int y0 = std::max(0, anchor / 50 - 6), y1 = std::min(49, anchor / 50 + 6);
        int x0 = std::max(0, anchor % 50 - 8), x1 = std::min(49, anchor % 50 + 8);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int p = y * 50 + x;
                if (!tile_free_static(p) || w.enemy_threat[p] > 0) continue;
                int sc = hold_home ? (-distance(p, anchor) * 4 + (o.tiles[p] == '^' ? 4 : 0))
                                   : (-std::abs(distance(p, anchor) - 3) * 3 - distance(p, best_sh) * 2 + (o.tiles[p] == '^' ? 4 : 0));
                if (sc > best_sc) { best_sc = sc; rally = p; }
            }
        }
    }

    // Push objective
    int push_goal = w.target_base;
    {
        int best_obj = -1;
        double best_sc = -1e18;
        bool have_siege = (w.my_cnt[Trebuchet] >= 1 || w.my_cnt[Ballista] >= 1 || w.my_cnt[Sapper] >= 2);
        for (const auto& eb : S.enemy_blds) {
            if (S.num_players > 2 && eb.team != w.target_team) continue;
            int d = valid(S.my_base) ? distance(S.my_base, eb.pos) : 15;
            double sc = -d * 2.0 + target_priority(eb.kind, false) * 0.4;
            if (eb.kind == Collector && !have_siege) sc += 45.0; // raid econ if no siege yet!
            if (have_siege && (eb.kind == Castle || eb.kind == Tower || eb.kind == Cannon)) sc += 30.0;
            if (sc > best_sc) { best_sc = sc; best_obj = eb.pos; }
        }
        if (valid(best_obj)) push_goal = best_obj;
    }

    int defend_goal = -1;
    if (w.real_threat && valid(S.my_base)) {
        int best_d_sc = INF;
        for (const Unit* eu : w.enemy_units) {
            int d = distance(S.my_base, eu->pos);
            int d_sc = d - (is_siege_unit(eu->kind) ? 8 : (eu->kind == Sapper ? 4 : 0));
            if (d_sc < best_d_sc) { best_d_sc = d_sc; defend_goal = eu->pos; }
        }
    }

    // Build friendly-building obstacle mask so armies route smoothly around our own structures in tight maps!
    static std::array<bool, MAP_N> my_bld_block;
    my_bld_block.fill(false);
    for (const Building* b : w.my_blds) {
        if (b->kind == Wall && b->left == 0) continue;
        if (valid(b->pos)) {
            my_bld_block[b->pos] = true;
            if (radius(b->kind)) for (int n : neighbors(b->pos)) my_bld_block[n] = true;
        }
    }
    bool bld_changed = (int(w.my_blds.size()) != S.last_my_bld_cnt);
    if (bld_changed) S.last_my_bld_cnt = int(w.my_blds.size());

    // Cached BFS fields (recompute when goal changes, building count changes, or every 15 turns!)
    if (valid(push_goal) && (bld_changed || push_goal != S.cached_push_goal || o.round - S.cached_push_round >= 15)) {
        std::vector<int> src{push_goal};
        for (int n : neighbors(push_goal)) if (walkableTerrain(o.tiles[n])) src.push_back(n);
        bfs_terrain(o.tiles, src, S.cached_push_bfs, &my_bld_block);
        if (valid(rally) && S.cached_push_bfs[rally] == INF) {
            bfs_terrain(o.tiles, src, S.cached_push_bfs); // fallback if walled off
        }
        S.cached_push_goal = push_goal;
        S.cached_push_round = o.round;
    }
    if (valid(rally) && (bld_changed || rally != S.cached_rally_goal || o.round - S.cached_rally_round >= 15)) {
        bfs_terrain(o.tiles, {rally}, S.cached_rally_bfs, &my_bld_block);
        S.cached_rally_goal = rally;
        S.cached_rally_round = o.round;
    }
    if (valid(siege_anchor) && (bld_changed || siege_anchor != S.cached_siege_goal || o.round - S.cached_siege_round >= 10)) {
        bfs_terrain(o.tiles, {siege_anchor}, S.cached_siege_bfs, &my_bld_block);
        S.cached_siege_goal = siege_anchor;
        S.cached_siege_round = o.round;
    }
    std::array<int, MAP_N> bfs_defend;
    bfs_defend.fill(INF);
    if (valid(defend_goal)) bfs_terrain(o.tiles, {defend_goal}, bfs_defend, &my_bld_block);

    const auto& bfs_push = S.cached_push_bfs;
    const auto& bfs_rally = S.cached_rally_bfs;
    const auto& bfs_siege = S.cached_siege_bfs;

    // O(1) enemy-adjacency bitmap for ultra-fast Knight step_attack pruning
    static std::array<bool, MAP_N> adj_enemy;
    adj_enemy.fill(false);
    for (const Unit* eu : w.enemy_units) {
        if (!valid(eu->pos)) continue;
        adj_enemy[eu->pos] = true;
        for (int n : neighbors(eu->pos)) adj_enemy[n] = true;
    }
    for (const Building* eb : w.enemy_blds) {
        if (!valid(eb->pos)) continue;
        for (int n : neighbors(eb->pos)) {
            adj_enemy[n] = true;
            if (radius(eb->kind)) for (int n2 : neighbors(n)) adj_enemy[n2] = true;
        }
    }

    // Check if an unvisited ore/shrine/enemy base needs a Scout BFS
    auto pick_scout_goal = [&]() -> int {
        int best_g = -1; double best_sc = -1e18;
        for (const auto& m : o.ores) {
            if (m.owner == -2 && !S.visited[m.pos] && valid(S.my_base)) {
                int bd = distance(S.my_base, m.pos);
                if (bd <= 13) {
                    double sc = 300.0 - bd * 5.0;
                    if (sc > best_sc) { best_sc = sc; best_g = m.pos; }
                }
            }
        }
        if (best_g >= 0) return best_g;
        // Prioritize claiming the closest unowned shrine with our Scout!
        for (const auto& s : o.sites) {
            if (s.owner != o.me) {
                int d = valid(S.my_base) ? distance(S.my_base, s.pos) : 10;
                double sc = 240.0 - d * 3.0;
                if (sc > best_sc) { best_sc = sc; best_g = s.pos; }
            }
        }
        if (best_g >= 0) return best_g;
        for (const auto& s : o.sites) {
            int age_v = o.round - S.last_vis[s.pos];
            if (!S.visited[s.pos] || age_v > 40) {
                double sc = 160.0 + age_v * 0.6 - (valid(S.my_base) ? distance(S.my_base, s.pos) : 0);
                if (sc > best_sc) { best_sc = sc; best_g = s.pos; }
            }
        }
        if (best_g >= 0) return best_g;
        for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
            if (int(i) == o.me || !o.alive[i]) continue;
            int age_v = o.round - S.last_vis[o.bases[i]];
            double sc = 80.0 + age_v * 0.8;
            if (sc > best_sc) { best_sc = sc; best_g = o.bases[i]; }
        }
        return best_g;
    };

    // Sort units front-to-back within role priority so traffic flows cleanly!
    const int ref_goal = w.real_threat && valid(defend_goal) ? defend_goal :
                         (w.push_now && valid(push_goal) ? push_goal : rally);
    std::vector<const Unit*> order = w.my_units;
    std::sort(order.begin(), order.end(), [&](const Unit* a, const Unit* b) {
        auto prio = [&](const Unit* u) -> int {
            if (u->kind == Medic) return 8;
            if (u->kind == Trebuchet && u->stationary >= 2 && valid(siege_target_fort) && distance(u->pos, siege_target_fort) <= 9) return 5;
            if (u->kind == Ballista && u->stationary >= 1 && valid(siege_target_fort) && distance(u->pos, siege_target_fort) <= 6) return 6;
            if (u->kind == Knight) return 15;
            if (u->kind == Rider) return 18;
            if (u->kind == Spear) return 22;
            if (u->kind == Shield) return 23;
            if (u->kind == Archer) return 25;
            if (u->kind == Gunner) return 26;
            if (u->kind == Sapper) return 28;
            if (u->kind == Trebuchet) return 32; // move after frontline vacates tiles!
            if (u->kind == Ballista) return 33;
            if (u->kind == Scout) return 40;
            return 35;
        };
        int pa = prio(a), pb = prio(b);
        if (pa != pb) return pa < pb;
        if (valid(ref_goal)) {
            int da = distance(a->pos, ref_goal), db = distance(b->pos, ref_goal);
            if (da != db) return da < db; // front units move FIRST!
        }
        return a->hp < b->hp;
    });

    // Assign Shrine squads (Wrath-aware scaling; focus 1 closest shrine when behind 0 vs 2+!)
    std::vector<int> shrine_assign(order.size(), -1);
    if (!w.real_threat && !(w.enemy_near_pow > 0 && w.my_army_pow < 180) && !o.sites.empty()) {
        std::vector<bool> used(order.size(), false);
        bool focus_one_shrine = (o.round >= 70 && o.round < 440 && w.my_shrines == 0 && w.max_enemy_shrines >= 2);
        std::vector<size_t> sh_order;
        for (size_t si = 0; si < o.sites.size(); ++si) sh_order.push_back(si);
        if (focus_one_shrine && valid(S.my_base)) {
            std::sort(sh_order.begin(), sh_order.end(), [&](size_t a, size_t b) {
                return distance(S.my_base, o.sites[a].pos) < distance(S.my_base, o.sites[b].pos);
            });
            sh_order.resize(1);
        }
        for (size_t si : sh_order) {
            const auto& s = o.sites[si];
            int enemy_on_sh = 0;
            for (const Unit* eu : w.enemy_units) {
                if (distance(eu->pos, s.pos) <= 5 || (s.second >= 0 && distance(eu->pos, s.second) <= 5)) {
                    enemy_on_sh += (is_unit_kind(eu->kind) ? prices[eu->kind] : 30);
                }
            }
            if (s.owner == o.me && enemy_on_sh == 0 && o.round < 440) continue;
            int need_cnt = 1;
            if (focus_one_shrine) need_cnt = std::max(2, std::min(5, int(order.size()) / 2));
            else if (o.round >= 750 && w.my_shrines < w.max_enemy_shrines) need_cnt = 5;
            else if (o.round >= 440 && w.my_shrines < w.max_enemy_shrines) need_cnt = 3;
            else if (o.round >= 440 && w.my_shrines == w.max_enemy_shrines) need_cnt = 2;
            if (enemy_on_sh >= 60) need_cnt = std::min(5, std::max(need_cnt, 1 + enemy_on_sh / 48));
            if (s.owner == o.me && enemy_on_sh == 0) need_cnt = 1;
            for (int k = 0; k < need_cnt; ++k) {
                int best_i = -1, best_d = INF;
                for (size_t ui = 0; ui < order.size(); ++ui) {
                    if (used[ui]) continue;
                    const Unit* u = order[ui];
                    if (u->kind == Medic || u->kind == Trebuchet || u->kind == Ballista || u->kind == Scout) continue;
                    int d = (si < S.shrine_dist.size()) ? S.shrine_dist[si][u->pos] : distance(u->pos, s.pos);
                    if (u->kind == Rider) d -= 3;
                    if (d < best_d) { best_d = d; best_i = int(ui); }
                }
                if (best_i >= 0) { used[best_i] = true; shrine_assign[best_i] = int(si); }
            }
        }
    }

    // FFA home guard: hold up to 5 closest units at rally while pushing so backstabs fail!
    std::vector<bool> home_guard(order.size(), false);
    if (S.num_players > 2 && w.push_now && !w.real_threat && valid(S.my_base)) {
        int alive_enemies = 0;
        for (size_t i = 0; i < o.alive.size(); ++i) if (int(i) != o.me && o.alive[i]) ++alive_enemies;
        if (alive_enemies >= 2) {
            int want_guard = std::min(5, int(w.my_units.size()) / 5);
            int assigned = 0;
            for (int pass = 0; pass < 2 && assigned < want_guard; ++pass) {
                for (size_t ui = 0; ui < order.size() && assigned < want_guard; ++ui) {
                    if (shrine_assign[ui] >= 0 || home_guard[ui]) continue;
                    const Unit* u = order[ui];
                    if (is_siege_unit(u->kind) || u->kind == Scout || u->kind == Medic) continue;
                    if (distance(u->pos, S.my_base) <= (pass == 0 ? 10 : 18)) {
                        home_guard[ui] = true; ++assigned;
                    }
                }
            }
        }
    }

    std::array<bool, MAP_N> left_tile{};
    left_tile.fill(false);
    auto commit_stay = [&](const Unit* u) {
        if (valid(u->pos)) { step1_occ[u->pos] = u->id; step2_occ[u->pos] = u->id; }
    };
    auto commit_move = [&](const Unit* u, int p1, int p2) {
        if (valid(u->pos)) left_tile[u->pos] = true;
        if (valid(p1)) step1_occ[p1] = u->id;
        int endp = valid(p2) ? p2 : p1;
        if (valid(endp)) step2_occ[endp] = u->id;
    };
    auto can_enter = [&](const Unit* u, int p1, int p2) -> bool {
        if (!tile_free_static(p1)) return false;
        if (step1_occ[p1] != -1) return false;
        // Allow stepping into a tile already vacated by a moving ally (follow-the-leader)!
        if (cur_my_id[p1] != -1 && cur_my_id[p1] != u->id && !left_tile[p1]) return false;
        if (!valid(p2)) {
            if (step2_occ[p1] != -1) return false;
            return true;
        }
        if (p2 == u->pos || is_stopper(o.tiles, w.friend_wall, p1)) return false;
        if (!tile_free_static(p2)) return false;
        if (step2_occ[p2] != -1) return false;
        if (cur_my_id[p2] != -1 && cur_my_id[p2] != u->id && !left_tile[p2]) return false;
        return true;
    };

    // Detect visible enemy splash units (Ballista/Trebuchet/Cannon) for anti-clump spreading!
    bool enemy_has_splash = (w.enemy_vis_cnt[Ballista] > 0 || w.enemy_vis_cnt[Trebuchet] > 0);
    if (!enemy_has_splash) {
        for (const Building* eb : w.enemy_blds) if (eb->kind == Cannon) { enemy_has_splash = true; break; }
    }
    auto count_adj_allies = [&](int p, int self_id) -> int {
        int cnt = 0;
        for (int n : neighbors(p)) {
            if (cur_my_id[n] != -1 && cur_my_id[n] != self_id) ++cnt;
        }
        return cnt;
    };

    auto pick_move = [&](const Unit* u, const std::array<int, MAP_N>& df,
                         bool flee, bool avoid_fort, int& bp1, int& bp2) -> bool {
        bp1 = -1; bp2 = -1;
        int cur = u->pos;
        bool is_fast = fast(u->kind);
        auto score_p = [&](int p) -> double {
            double sc = (df[p] < INF) ? (-df[p] * 12.0) : -5000.0;
            if (o.tiles[p] == '^') {
                sc += (u->kind == Archer || u->kind == Gunner || u->kind == Rider || u->kind == Ballista) ? 11.0 : 6.0;
            }
            if (o.tiles[p] == 'T' && (u->kind == Archer || u->kind == Gunner || u->kind == Rider)) sc += 3.5;
            if (flee) sc -= w.enemy_threat[p] * 1.6;
            else if (avoid_fort) sc -= w.enemy_bld_threat[p] * 2.2;
            else sc -= w.enemy_bld_threat[p] * 0.03;
            if (enemy_has_splash && w.enemy_threat[p] > 0) sc -= count_adj_allies(p, u->id) * 6.0;
            if (u->kind == Scout) sc -= w.enemy_threat[p] * 4.5;
            return sc;
        };
        double best_sc = score_p(cur) + 0.05;
        for (int n1 : neighbors(cur)) {
            if (can_enter(u, n1, -1)) {
                double s1 = score_p(n1);
                if (s1 > best_sc) { best_sc = s1; bp1 = n1; bp2 = -1; }
            }
            if (is_fast && tile_free_static(n1) && !is_stopper(o.tiles, w.friend_wall, n1) &&
                step1_occ[n1] == -1 && (cur_my_id[n1] == -1 || cur_my_id[n1] == u->id || left_tile[n1])) {
                for (int n2 : neighbors(n1)) {
                    if (can_enter(u, n1, n2)) {
                        double s2 = score_p(n2);
                        if (s2 > best_sc) { best_sc = s2; bp1 = n1; bp2 = n2; }
                    }
                }
            }
        }
        return valid(bp1);
    };

    // Reserve local target filters per unit quickly
    auto gather_near = [&](int pos, int max_r, std::vector<int>& nu, std::vector<int>& nb) {
        nu.clear(); nb.clear();
        for (size_t i = 0; i < w.enemy_units.size(); ++i) {
            if (ehp_u[i] > 0 && distance(pos, w.enemy_units[i]->pos) <= max_r) nu.push_back(int(i));
        }
        for (size_t i = 0; i < w.enemy_blds.size(); ++i) {
            if (ehp_b[i] > 0 && distance(pos, w.enemy_blds[i]->pos) - radius(w.enemy_blds[i]->kind) <= max_r) {
                nb.push_back(int(i));
            }
        }
    };

    std::vector<int> near_u, near_b;
    near_u.reserve(64); near_b.reserve(32);

    int scout_goal = pick_scout_goal();
    if (valid(scout_goal) && (scout_goal != S.cached_scout_goal || o.round - S.cached_scout_round > 25)) {
        std::vector<int> src{scout_goal};
        for (int n : neighbors(scout_goal)) if (walkableTerrain(o.tiles[n])) src.push_back(n);
        bfs_terrain(o.tiles, src, S.cached_scout_bfs);
        S.cached_scout_goal = scout_goal;
        S.cached_scout_round = o.round;
    }

    bool over_time = false;
    bool hard_time = false;
    int soft_budget = (o.round == 1) ? 50000 : 1800;
    int hard_budget = (o.round == 1) ? 100000 : 3500;
    for (size_t idx = 0; idx < order.size(); ++idx) {
        if (w.orders_used >= MAX_ORDERS) break;
        if ((idx & 3) == 0) {
            int eus = o.elapsed_us();
            if (eus > soft_budget) over_time = true;
            if (eus > hard_budget) hard_time = true;
        }
        const Unit* u = order[idx];
        if (hard_time) { commit_stay(u); continue; }
        int max_hp = unit_max_hp(u->kind, o.mask);
        bool def_stand = (valid(S.my_base) && distance(u->pos, S.my_base) <= 10 &&
                          (u->kind == Shield || u->kind == Spear || u->kind == Knight));
        bool low_hp = (u->hp * 100 < max_hp * (def_stand ? 22 : 34));
        int rng = eff_range(u->kind, o.mask);

        // --- MEDIC ---
        if (u->kind == Medic) {
            bool dmg_near = false; int follow_p = -1; double best_inj = -1e9;
            for (const Unit* ally : w.my_units) {
                if (ally->id == u->id || !is_bio(ally->kind)) continue;
                int miss = unit_max_hp(ally->kind, o.mask) - ally->hp;
                int d = distance(u->pos, ally->pos);
                if (miss > 0 && d <= 2) dmg_near = true;
                double sc = miss * 2.2 + (ally->kind == Knight ? 42.0 : (ally->kind == Gunner ? 26.0 : 10.0)) - d * 6.0;
                if (sc > best_inj) { best_inj = sc; follow_p = ally->pos; }
            }
            bool fatal = (w.enemy_threat[u->pos] >= u->hp * 0.72);
            if (dmg_near && !fatal) { commit_stay(u); continue; }
            int best_p = -1; double best_sc = -1e18;
            for (int n : neighbors(u->pos)) {
                if (!can_enter(u, n, -1)) continue;
                double sc = -w.enemy_threat[n] * 2.6;
                if (valid(follow_p)) sc -= std::abs(distance(n, follow_p) - 2) * 8.0;
                else sc -= distance(n, rally) * 3.0;
                if (sc > best_sc) { best_sc = sc; best_p = n; }
            }
            if (valid(best_p) && (fatal || (valid(follow_p) && distance(u->pos, follow_p) > 2))) {
                c.step(u->id, best_p); ++w.orders_used; commit_move(u, best_p, -1);
            } else {
                commit_stay(u);
            }
            continue;
        }

        // --- SCOUT (BFS exploration + safety!) ---
        if (u->kind == Scout) {
            int bp1 = -1, bp2 = -1;
            if (w.enemy_threat[u->pos] > 0) {
                if (pick_move(u, S.base_dist, true, true, bp1, bp2)) {
                    c.step(u->id, bp1, bp2); ++w.orders_used; commit_move(u, bp1, bp2); continue;
                }
            }
            if (valid(scout_goal) && pick_move(u, S.cached_scout_bfs, false, true, bp1, bp2)) {
                c.step(u->id, bp1, bp2); ++w.orders_used; commit_move(u, bp1, bp2); continue;
            }
            commit_stay(u);
            continue;
        }

        // --- LOW-HP RETREAT (non-siege) ---
        if (low_hp && !is_siege_unit(u->kind) && w.enemy_threat[u->pos] > 0 &&
            valid(S.my_base) && distance(u->pos, S.my_base) > 3) {
            int bp1 = -1, bp2 = -1;
            if (pick_move(u, S.base_dist, true, true, bp1, bp2)) {
                c.step(u->id, bp1, bp2); ++w.orders_used; commit_move(u, bp1, bp2); continue;
            }
        }

        // --- ARCHER SURVIVAL KITE (when jumped in melee at <55% HP) ---
        if (u->kind == Archer && u->hp * 100 < max_hp * 58 && !over_time) {
            bool adj_melee = false;
            for (const Unit* eu : w.enemy_units) {
                if (eff_range(eu->kind, S.enemy_mask_est) <= 1 && distance(u->pos, eu->pos) == 1) {
                    adj_melee = true; break;
                }
            }
            if (adj_melee && valid(S.my_base)) {
                int bp1 = -1, bp2 = -1;
                if (pick_move(u, S.base_dist, true, true, bp1, bp2)) {
                    c.step(u->id, bp1, bp2); ++w.orders_used; commit_move(u, bp1, bp2); continue;
                }
            }
        }

        // --- KNIGHT CHARGE (step_attack) ---
        if (u->kind == Knight && u->ready == 0 && !over_time) {
            gather_near(u->pos, 3, near_u, near_b);
            if (near_u.size() > 10) near_u.resize(10);
            TargetChoice stay_t = pick_best_target_list(o, w, u->kind, u->pos, 0, u->stationary, near_u, near_b, ehp_u, ehp_b, false);
            bool stay_kills_good = (stay_t.id >= 0 && stay_t.is_unit && stay_t.kills);
            if (!stay_kills_good && (!near_u.empty() || !near_b.empty()) && w.orders_used + 2 <= MAX_ORDERS) {
                int bp1 = -1, bp2 = -1; TargetChoice best_ct;
                double best_sc = (stay_t.id >= 0) ? (stay_t.score - w.enemy_threat[u->pos] * 0.4 + (o.tiles[u->pos] == '^' ? 22.0 : 0.0) + (stay_t.is_unit ? 18.0 : 0.0)) : -1e18;
                auto eval_dest = [&](int p1, int p2) {
                    int endp = valid(p2) ? p2 : p1;
                    if (!adj_enemy[endp]) return;
                    if (is_stopper(o.tiles, w.friend_wall, endp)) return;
                    if (w.enemy_bld_threat[endp] >= u->hp) return;
                    // Avoid diving solo under an enemy fort without army/siege!
                    if (w.enemy_bld_threat[endp] > 0 && (w.my_army_pow < 450 || (valid(siege_anchor) && siege_target_hp > 350))) return;
                    TargetChoice ct = pick_best_target_list(o, w, u->kind, endp, 0, 0, near_u, near_b, ehp_u, ehp_b, false);
                    if (ct.id < 0) return;
                    double sc = ct.score - w.enemy_threat[endp] * 0.45 + (o.tiles[endp] == '^' ? 22.0 : 0.0);
                    if (ct.is_unit && (ct.kind == Ballista || ct.kind == Trebuchet || ct.kind == Gunner || ct.kind == Medic)) sc += 120.0;
                    if (enemy_has_splash && w.enemy_threat[endp] > 0) sc -= count_adj_allies(endp, u->id) * 6.0;
                    bool defend_dive = (valid(S.my_base) && distance(endp, S.my_base) <= 14 && ct.is_unit &&
                                        (ct.kind == Ballista || ct.kind == Trebuchet || ct.kind == Archer || ct.kind == Gunner));
                    if (!defend_dive && w.enemy_threat[endp] > u->hp * 0.85 && w.my_army_pow < 450) sc -= 140.0;
                    if (sc > best_sc + 6.0) { best_sc = sc; bp1 = p1; bp2 = p2; best_ct = ct; }
                };
                for (int n1 : neighbors(u->pos)) {
                    if (can_enter(u, n1, -1)) eval_dest(n1, -1);
                    if (tile_free_static(n1) && !is_stopper(o.tiles, w.friend_wall, n1) &&
                        step1_occ[n1] == -1 && (cur_my_id[n1] == -1 || cur_my_id[n1] == u->id || left_tile[n1])) {
                        for (int n2 : neighbors(n1)) {
                            if (can_enter(u, n1, n2)) eval_dest(n1, n2);
                        }
                    }
                }
                if (valid(bp1) && best_ct.id >= 0) {
                    c.step_attack(u->id, bp1, best_ct.id, bp2);
                    w.orders_used += 2;
                    commit_move(u, bp1, bp2);
                    apply_dmg(w, best_ct, ehp_u, ehp_b);
                    continue;
                }
            }
            if (stay_t.id >= 0) {
                c.attack(u->id, stay_t.id); ++w.orders_used; commit_stay(u);
                apply_dmg(w, stay_t, ehp_u, ehp_b); continue;
            }
        }

        // --- RIDER 1-STEP KITE/SHOOT ---
        if (u->kind == Rider && u->ready == 0 && !over_time) {
            gather_near(u->pos, rng + 1, near_u, near_b);
            if (near_u.size() > 10) near_u.resize(10);
            int min_md = INF;
            for (int i : near_u) {
                const Unit* eu = w.enemy_units[i];
                if (eff_range(eu->kind, S.enemy_mask_est) <= 1 && eu->kind != Medic) {
                    min_md = std::min(min_md, distance(u->pos, eu->pos));
                }
            }
            TargetChoice stay_t = pick_best_target_list(o, w, u->kind, u->pos, 0, u->stationary, near_u, near_b, ehp_u, ehp_b, false);
            bool rider_stay_kill = (stay_t.id >= 0 && stay_t.is_unit && stay_t.kills && min_md >= 2);
            if (!rider_stay_kill && (!near_u.empty() || !near_b.empty()) && w.orders_used + 2 <= MAX_ORDERS &&
                (min_md <= 2 || stay_t.id < 0 || o.tiles[u->pos] != '^')) {
                int bp1 = -1; TargetChoice best_rt;
                double best_sc = (stay_t.id >= 0) ? (stay_t.score - w.enemy_threat[u->pos] * 0.9 + (min_md <= 1 ? -90.0 : 0.0)) : -1e18;
                for (int n1 : neighbors(u->pos)) {
                    if (!can_enter(u, n1, -1) || is_stopper(o.tiles, w.friend_wall, n1)) continue;
                    TargetChoice rt = pick_best_target_list(o, w, u->kind, n1, 0, 0, near_u, near_b, ehp_u, ehp_b, false);
                    if (rt.id < 0) continue;
                    double sc = rt.score - w.enemy_threat[n1] * 0.9 + (o.tiles[n1] == '^' ? 20.0 : 0.0);
                    for (int i : near_u) {
                        const Unit* eu = w.enemy_units[i];
                        if (eff_range(eu->kind, S.enemy_mask_est) <= 1 && distance(eu->pos, n1) == 1) sc -= 65.0;
                    }
                    if (sc > best_sc + 5.0) { best_sc = sc; bp1 = n1; best_rt = rt; }
                }
                if (valid(bp1) && best_rt.id >= 0) {
                    c.step_attack(u->id, bp1, best_rt.id);
                    w.orders_used += 2;
                    commit_move(u, bp1, -1);
                    apply_dmg(w, best_rt, ehp_u, ehp_b);
                    continue;
                }
            }
            if (stay_t.id >= 0) {
                c.attack(u->id, stay_t.id); ++w.orders_used; commit_stay(u);
                apply_dmg(w, stay_t, ehp_u, ehp_b); continue;
            }
        }

        // --- GUNNER FREE REPOSITION ON COOLDOWN ---
        if (u->kind == Gunner && u->ready > 0) {
            int bp = -1;
            int nd_cur = INF;
            for (const Unit* eu : w.enemy_units) nd_cur = std::min(nd_cur, distance(u->pos, eu->pos));
            double best_sc = -w.enemy_threat[u->pos] * 1.6 + (o.tiles[u->pos] == '^' ? 18.0 : 0.0) -
                             (nd_cur < INF ? std::abs(nd_cur - rng) * 12.0 : 0.0);
            for (int n1 : neighbors(u->pos)) {
                if (!can_enter(u, n1, -1)) continue;
                int nd = INF;
                for (const Unit* eu : w.enemy_units) nd = std::min(nd, distance(n1, eu->pos));
                double sc = -w.enemy_threat[n1] * 1.6 + (o.tiles[n1] == '^' ? 18.0 : 0.0) -
                            (nd < INF ? std::abs(nd - rng) * 12.0 : 0.0);
                if (sc > best_sc + 4.0) { best_sc = sc; bp = n1; }
            }
            if (valid(bp)) { c.step(u->id, bp); ++w.orders_used; commit_move(u, bp, -1); }
            else commit_stay(u);
            continue;
        }

        // --- SIEGE (Trebuchet / Ballista) ---
        if (is_siege_unit(u->kind)) {
            int min_ed = INF;
            for (const Unit* eu : w.enemy_units) {
                if (eu->kind == Medic) continue;
                min_ed = std::min(min_ed, distance(u->pos, eu->pos));
            }
            if (u->kind == Trebuchet && min_ed <= 2 && valid(S.my_base)) {
                int bp1 = -1, bp2 = -1;
                if (pick_move(u, S.base_dist, true, true, bp1, bp2)) {
                    c.step(u->id, bp1); ++w.orders_used; commit_move(u, bp1, -1); continue;
                }
            }
            gather_near(u->pos, rng, near_u, near_b);
            TargetChoice st = pick_best_target_list(o, w, u->kind, u->pos, u->ready, u->stationary, near_u, near_b, ehp_u, ehp_b, false);
            if (st.id >= 0) {
                c.attack(u->id, st.id); ++w.orders_used; commit_stay(u);
                apply_dmg(w, st, ehp_u, ehp_b); continue;
            }
            int min_r = (u->kind == Trebuchet) ? 4 : 1;
            bool tgt_in_rng = false;
            for (int i : near_u) {
                int d = distance(u->pos, w.enemy_units[i]->pos);
                if (d >= min_r && d <= rng) { tgt_in_rng = true; break; }
            }
            if (!tgt_in_rng) {
                for (int i : near_b) {
                    int d = distance(u->pos, w.enemy_blds[i]->pos) - radius(w.enemy_blds[i]->kind);
                    if (d >= min_r && d <= rng) { tgt_in_rng = true; break; }
                }
            }
            if (tgt_in_rng && ((u->kind == Trebuchet ? u->stationary < 2 : u->stationary < 1) || u->ready > 0)) {
                commit_stay(u); continue;
            }
        }

        // --- GENERAL STATIONARY ATTACK ---
        gather_near(u->pos, rng, near_u, near_b);
        TargetChoice t = pick_best_target_list(o, w, u->kind, u->pos, u->ready, u->stationary, near_u, near_b, ehp_u, ehp_b, false);
        if (t.id >= 0) {
            c.attack(u->id, t.id); ++w.orders_used; commit_stay(u);
            apply_dmg(w, t, ehp_u, ehp_b); continue;
        }

        // --- MOVEMENT TOWARD OBJECTIVE ---
        const std::array<int, MAP_N>* field = &bfs_rally;
        bool avoid_fort = true;
        if (w.real_threat && valid(defend_goal)) {
            field = &bfs_defend;
            avoid_fort = false;
        } else if (shrine_assign[idx] >= 0 && size_t(shrine_assign[idx]) < S.shrine_dist.size()) {
            int si = shrine_assign[idx];
            const auto& s = o.sites[si];
            if (distance(u->pos, s.pos) <= 2 || (s.second >= 0 && distance(u->pos, s.second) <= 2)) {
                commit_stay(u); continue;
            }
            field = &S.shrine_dist[si];
            avoid_fort = true;
        } else if (home_guard[idx]) {
            field = &bfs_rally;
            avoid_fort = true;
        } else if (!big_swarm && valid(siege_anchor) && !is_siege_unit(u->kind) && u->kind != Sapper &&
                   valid(siege_target_fort) && distance(u->pos, siege_target_fort) <= 10 &&
                   siege_target_hp > 350) {
            // Protect our active firing siege WITHOUT feeding blindly into Castle/Cannon/Tower range!
            int guard_r = siege_is_treb ? 3 : 2;
            if (distance(u->pos, siege_anchor) <= guard_r && w.enemy_bld_threat[u->pos] == 0) {
                commit_stay(u); continue;
            }
            field = &bfs_siege;
            avoid_fort = true;
        } else if (w.push_now && valid(push_goal)) {
            field = &bfs_push;
            bool overwhelm = big_swarm || (w.my_army_pow >= 950 && !valid(siege_anchor));
            avoid_fort = !overwhelm && !is_siege_unit(u->kind) && u->kind != Sapper && w.enemy_has_fort_near_goal;
        }

        int bp1 = -1, bp2 = -1;
        if (pick_move(u, *field, false, avoid_fort, bp1, bp2)) {
            c.step(u->id, bp1, bp2); ++w.orders_used; commit_move(u, bp1, bp2);
        } else {
            commit_stay(u);
        }
    }
}

} // namespace

void act(const Obs& o, Commands& c) {
    if (o.round <= 1 || o.round <= S.last_round) init_first_round(o);
    S.last_round = o.round;
    update_intel(o);

    WorldCtx w;
    build_world_ctx(o, w);

    std::vector<PendingBuild> pending;
    plan_economy(o, w, c, pending);
    plan_military(o, w, c);

    S.prev_builds = pending;
    std::string note = "R" + std::to_string(o.round) +
                       " A" + std::to_string(o.age) +
                       " $" + std::to_string(o.money) +
                       " I" + std::to_string(o.income) +
                       " C" + std::to_string(w.active_collectors) +
                       " B" + std::to_string(w.my_cnt[Ballista]) +
                       " T" + std::to_string(w.my_cnt[Trebuchet]) +
                       " G" + std::to_string(w.my_cnt[Gunner]) +
                       " Sh" + std::to_string(w.my_shrines) +
                       (w.real_threat ? " DEF" : (w.push_now ? " ATK" : " ECO")) +
                       " rej" + std::to_string(S.total_rej) +
                       " stp" + std::to_string(S.total_stp) +
                       " us" + std::to_string(o.elapsed_us());
    c.think(note);
}
