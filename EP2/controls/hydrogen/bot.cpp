#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <limits>
#include <queue>
#include <string>
#include <vector>

namespace bot {
using namespace arena;

constexpr int MAP_N = 2500;
constexpr int INF_DIST = 1000000;

struct PlannedBuild {
    int kind;
    int pos;
    int ore;
};

struct KnownBuilding {
    Building b;
    int last_round;
};

struct KnownUnit {
    int id;
    int team;
    int pos;
    int kind;
    int hp;
    int round;
};

struct KnownOre {
    int pos;
    int left;
    int owner;
    int last_round;
};

struct FlowField {
    int goal = -1;
    std::array<int, MAP_N> dist;
};

struct BotState {
    bool initialized = false;
    int num_teams = 2;
    bool is_ffa = false;
    int home_base_pos = -1;
    std::vector<int> my_base_positions;
    int map_ore_count = 0;

    std::array<bool, MAP_N> visible{};
    std::array<int, MAP_N> last_seen_tile{};
    std::array<bool, MAP_N> static_walk{};
    std::array<bool, MAP_N> stopping_tile{};
    std::array<bool, MAP_N> dynamic_blocked{};
    std::array<bool, MAP_N> own_completed_wall{};
    std::array<bool, MAP_N> high_ground_or_bldg{};
    std::array<bool, MAP_N> shrine_zone{};
    std::array<bool, MAP_N> build_site_block_0{};
    std::array<bool, MAP_N> build_site_block_1{};
    std::array<bool, MAP_N> build_land_0{};
    std::array<bool, MAP_N> build_land_1{};

    std::array<bool, MAP_N> build_in_range_0{};
    std::array<bool, MAP_N> build_in_range_1{};
    std::array<bool, MAP_N> build_enemy_block_0{};
    std::array<bool, MAP_N> build_enemy_block_1{};
    std::vector<int> cand_build_0;
    std::vector<int> cand_build_1;

    std::array<int, MAP_N> base_dist{};
    std::vector<std::array<int, MAP_N>> enemy_base_dist;
    std::array<std::array<int, MAP_N>, 3> shrine_dist{};

    std::vector<KnownBuilding> enemy_buildings;
    std::vector<KnownUnit> enemy_units;
    std::vector<KnownOre> ores;
    std::array<int, MAP_N> ore_index{};

    std::array<int, 4> enemy_power{};
    std::array<int, 4> enemy_bldg_count{};
    std::array<bool, 4> enemy_has_powder{};

    int last_beacon_round = -100;
    std::array<int, MAP_N> bad_site_until{};
    std::vector<std::pair<int, int>> last_build_orders;
    std::vector<FlowField> flow_cache;

    void reset(const Obs& o) {
        initialized = true;
        num_teams = std::max(2, (int)o.alive.size());
        is_ffa = num_teams > 2;
        visible.fill(false);
        last_seen_tile.fill(-1);
        bad_site_until.fill(-1);
        last_build_orders.clear();
        static_walk.fill(false);
        stopping_tile.fill(false);
        dynamic_blocked.fill(false);
        own_completed_wall.fill(false);
        shrine_zone.fill(false);
        build_site_block_0.fill(false);
        build_site_block_1.fill(false);
        build_land_0.fill(false);
        build_land_1.fill(false);
        base_dist.fill(INF_DIST);
        enemy_base_dist.assign(num_teams, {});
        for (auto& arr : enemy_base_dist) arr.fill(INF_DIST);
        for (auto& arr : shrine_dist) arr.fill(INF_DIST);

        enemy_buildings.clear();
        enemy_units.clear();
        ores.clear();
        ore_index.fill(-1);
        enemy_power.fill(0);
        enemy_bldg_count.fill(0);
        enemy_has_powder.fill(false);
        last_beacon_round = -100;

        home_base_pos = (o.me >= 0 && o.me < (int)o.bases.size()) ? o.bases[o.me] : -1;
        my_base_positions.clear();
        if (valid(home_base_pos)) my_base_positions.push_back(home_base_pos);

        auto is_land = [&](int i) { return o.tiles[i] == '.' || o.tiles[i] == '^'; };
        map_ore_count = 0;
        for (int p = 0; p < MAP_N; ++p) {
            char t = o.tiles[p];
            static_walk[p] = walkableTerrain(t);
            stopping_tile[p] = (t == '~' || t == 'T');
            if (t == '$' || t == '*') {
                ore_index[p] = (int)ores.size();
                ores.push_back({p, -1, -2, 0});
                ++map_ore_count;
            }
            build_land_0[p] = is_land(p);
            build_land_1[p] = build_land_0[p] && neighbors(p).size() == 6 &&
                              std::all_of(neighbors(p).begin(), neighbors(p).end(), is_land);
        }

        for (const auto& s : o.sites) {
            for (int p = 0; p < MAP_N; ++p) {
                int d1 = distance(p, s.pos);
                int d2 = (s.second >= 0) ? distance(p, s.second) : INF_DIST;
                int d = std::min(d1, d2);
                if (d <= 2) shrine_zone[p] = true;
                if (d <= 1) build_site_block_0[p] = true;
                if (d <= 2) build_site_block_1[p] = true;
            }
        }

        auto run_static_bfs = [&](const std::vector<int>& starts, std::array<int, MAP_N>& out) {
            out.fill(INF_DIST);
            std::queue<int> q;
            for (int s : starts) {
                if (!valid(s)) continue;
                for (int nb : neighbors(s)) {
                    if (static_walk[nb] && out[nb] > 1) {
                        out[nb] = 1;
                        q.push(nb);
                    }
                }
                if (static_walk[s]) {
                    out[s] = 0;
                    q.push(s);
                }
            }
            while (!q.empty()) {
                int u = q.front();
                q.pop();
                int nd = out[u] + 1;
                for (int v : neighbors(u)) {
                    if (static_walk[v] && out[v] > nd) {
                        out[v] = nd;
                        q.push(v);
                    }
                }
            }
        };

        if (valid(home_base_pos)) run_static_bfs({home_base_pos}, base_dist);
        for (int t = 0; t < num_teams && t < (int)o.bases.size(); ++t) {
            if (valid(o.bases[t])) run_static_bfs({o.bases[t]}, enemy_base_dist[t]);
        }
        for (int si = 0; si < (int)o.sites.size() && si < 3; ++si) {
            std::vector<int> anchors = {o.sites[si].pos};
            if (o.sites[si].second >= 0) anchors.push_back(o.sites[si].second);
            run_static_bfs(anchors, shrine_dist[si]);
        }
    }
};

BotState& state() {
    static BotState st;
    return st;
}

inline int unit_max_hp(int kind, int mask) {
    return veteranStat(kind, health[kind], mask);
}

inline int unit_range(int kind, int mask) {
    int r = ranges[kind];
    if ((mask & (1 << Powder)) && (kind == Archer || kind == Rider || kind == Gunner || kind == Tower || kind == Castle)) {
        ++r;
    }
    return r;
}

inline int unit_value(int kind) {
    if (kind < 0 || kind > Trebuchet) return 0;
    return prices[kind];
}

inline bool is_bio(int kind) {
    return kind >= Spear && kind <= Gunner && kind != Ballista;
}

inline int estimate_building_dmg(int kind, int mask) {
    int pwr = combatPower(kind, mask);
    if (kind == Archer || kind == Rider) return pwr / 2;
    if (kind == Gunner) return (pwr * 3) / 4;
    if (kind == Sapper) return veteranStat(Sapper, 54, mask);
    if (kind == Ballista) {
        int d = veteranStat(Ballista, 84, mask);
        if (mask & (1 << Powder)) d = (d * 6) / 5;
        return d;
    }
    if (kind == Trebuchet) {
        int d = 210;
        if (mask & (1 << Powder)) d = (d * 6) / 5;
        return d;
    }
    return pwr;
}

inline int estimate_unit_dmg(int atk_kind, int def_kind, int atk_mask, char def_tile) {
    int pwr = combatPower(atk_kind, atk_mask);
    int dmg = counterDamage(atk_kind, def_kind, pwr);
    if (def_kind == Shield && (atk_kind == Archer || atk_kind == Rider || atk_kind == Tower || atk_kind == Castle)) {
        dmg /= 2;
    }
    if (def_tile == 'T' && (atk_kind == Archer || atk_kind == Rider || atk_kind == Tower || atk_kind == Castle || atk_kind == Gunner)) {
        dmg = (dmg * 4) / 5;
    }
    return std::max(1, dmg);
}

bool has_direct_los(int p, int q, const Obs& o, const BotState& st) {
    if (!valid(p) || !valid(q)) return false;
    if (p == q) return true;
    int x1 = axial(p), z1 = p / 50, y1 = -x1 - z1;
    int x2 = axial(q), z2 = q / 50, y2 = -x2 - z2;
    int N = distance(p, q);
    if (N <= 1) return true;

    bool high_endpoint = st.high_ground_or_bldg[p] || st.high_ground_or_bldg[q];

    for (int i = 1; i < N; ++i) {
        double t = (double)i / (double)N;
        double rx = x1 + (x2 - x1) * t + 1e-6;
        double ry = y1 + (y2 - y1) * t + 1e-6;
        double rz = z1 + (z2 - z1) * t - 2e-6;
        int ix = (int)std::llround(rx);
        int iy = (int)std::llround(ry);
        int iz = (int)std::llround(rz);
        double dx = std::abs(ix - rx);
        double dy = std::abs(iy - ry);
        double dz = std::abs(iz - rz);
        if (dx > dy && dx > dz) ix = -iy - iz;
        else if (dy > dz) iy = -ix - iz;
        else iz = -ix - iy;

        int col = ix + (iz >= 0 ? iz / 2 : (iz - 1) / 2);
        int row = iz;
        if (col < 0 || col >= 50 || row < 0 || row >= 50) return false;
        int mid = row * 50 + col;
        char ch = o.tiles[mid];
        if (ch == '#') return false;
        if (ch == 'T' && !high_endpoint) return false;
    }
    return true;
}

void update_knowledge(const Obs& o, BotState& st) {
    for (const auto& iss : o.issues) {
        if (iss.reason == Problem::BadSite) {
            for (const auto& lb : st.last_build_orders) {
                if (lb.first == iss.index && valid(lb.second)) {
                    st.bad_site_until[lb.second] = o.round + 50;
                }
            }
        }
    }
    st.last_build_orders.clear();

    st.visible.fill(false);
    for (int p : o.visible) {
        if (valid(p)) {
            st.visible[p] = true;
            st.last_seen_tile[p] = o.round;
        }
    }

    st.my_base_positions.clear();
    bool home_alive = false;
    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.kind == Base && b.hp > 0) {
            st.my_base_positions.push_back(b.pos);
            if (b.pos == st.home_base_pos) home_alive = true;
        }
    }
    if (!home_alive && !st.my_base_positions.empty()) {
        st.home_base_pos = st.my_base_positions[0];
    }

    for (const auto& m : o.ores) {
        if (!valid(m.pos)) continue;
        int idx = st.ore_index[m.pos];
        if (idx < 0) {
            idx = (int)st.ores.size();
            st.ore_index[m.pos] = idx;
            st.ores.push_back({m.pos, m.left, m.owner, o.round});
        } else {
            if (m.left >= 0) st.ores[idx].left = m.left;
            if (m.owner >= -1) st.ores[idx].owner = m.owner;
            if (m.left >= 0 || m.owner >= -1) st.ores[idx].last_round = o.round;
        }
    }

    std::vector<KnownBuilding> next_eb;
    next_eb.reserve(st.enemy_buildings.size() + 16);
    for (const auto& kb : st.enemy_buildings) {
        if (kb.b.team >= 0 && kb.b.team < (int)o.alive.size() && !o.alive[kb.b.team]) continue;
        if (valid(kb.b.pos) && st.visible[kb.b.pos]) continue;
        next_eb.push_back(kb);
    }
    for (const auto& b : o.buildings) {
        if (b.team != o.me && b.hp > 0) next_eb.push_back({b, o.round});
    }
    st.enemy_buildings.swap(next_eb);

    std::vector<KnownUnit> next_eu;
    next_eu.reserve(64);
    for (const auto& ku : st.enemy_units) {
        if (ku.team >= 0 && ku.team < (int)o.alive.size() && !o.alive[ku.team]) continue;
        if (valid(ku.pos) && st.visible[ku.pos]) continue;
        if (o.round - ku.round > 60) continue;
        next_eu.push_back(ku);
    }
    auto upsert_eu = [&](int id, int team, int pos, int kind, int hp, int rnd) {
        for (auto& e : next_eu) {
            if (e.id == id) {
                if (rnd >= e.round) e = {id, team, pos, kind, hp, rnd};
                return;
            }
        }
        next_eu.push_back({id, team, pos, kind, hp, rnd});
    };
    for (const auto& m : o.last_seen) {
        if (m.team != o.me && m.hp > 0 && o.round - m.round <= 60) {
            if (!(valid(m.pos) && st.visible[m.pos])) {
                upsert_eu(m.id, m.team, m.pos, m.kind, m.hp, m.round);
            }
        }
    }
    for (const auto& u : o.units) {
        if (u.team != o.me && u.hp > 0) {
            upsert_eu(u.id, u.team, u.pos, u.kind, u.hp, o.round);
            if (u.kind == Gunner && u.team >= 0 && u.team < 4) st.enemy_has_powder[u.team] = true;
        }
    }
    st.enemy_units.swap(next_eu);

    st.enemy_power.fill(0);
    st.enemy_bldg_count.fill(0);
    for (const auto& ku : st.enemy_units) {
        if (ku.team >= 0 && ku.team < 4) {
            int recency = (o.round - ku.round <= 15) ? 2 : 1;
            st.enemy_power[ku.team] += (unit_value(ku.kind) * recency) / 2;
        }
    }
    for (const auto& kb : st.enemy_buildings) {
        if (kb.b.team >= 0 && kb.b.team < 4) {
            st.enemy_bldg_count[kb.b.team]++;
            if (kb.b.kind == Cannon) st.enemy_has_powder[kb.b.team] = true;
        }
    }

    st.dynamic_blocked.fill(false);
    st.own_completed_wall.fill(false);
    for (int p = 0; p < MAP_N; ++p) {
        if (!st.static_walk[p]) st.dynamic_blocked[p] = true;
    }
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (o.alive[i] && valid(o.bases[i])) {
            st.dynamic_blocked[o.bases[i]] = true;
            for (int nb : neighbors(o.bases[i])) st.dynamic_blocked[nb] = true;
        }
    }
    auto block_bldg = [&](const Building& b) {
        if (b.team == o.me && b.kind == Wall && b.left == 0) {
            if (valid(b.pos)) st.own_completed_wall[b.pos] = true;
            return;
        }
        int r = radius(b.kind);
        if (valid(b.pos)) st.dynamic_blocked[b.pos] = true;
        if (r > 0) {
            for (int nb : neighbors(b.pos)) st.dynamic_blocked[nb] = true;
        }
    };
    for (const auto& b : o.buildings) {
        if (b.hp > 0) block_bldg(b);
    }
    for (const auto& kb : st.enemy_buildings) {
        if (kb.b.hp > 0 && !(valid(kb.b.pos) && st.visible[kb.b.pos])) {
            block_bldg(kb.b);
        }
    }

    // Precompute fast build masks & tall-sight masks once per turn!
    for (int p = 0; p < MAP_N; ++p) st.high_ground_or_bldg[p] = (o.tiles[p] == '^');
    for (const auto& b : o.buildings) {
        if (b.hp > 0 && b.left == 0 && (b.kind == Tower || b.kind == Castle || b.kind == Cannon || b.kind == Base)) {
            if (valid(b.pos)) st.high_ground_or_bldg[b.pos] = true;
            if (radius(b.kind) > 0) {
                for (int nb : neighbors(b.pos)) st.high_ground_or_bldg[nb] = true;
            }
        }
    }
    st.build_in_range_0.fill(false);
    st.build_in_range_1.fill(false);
    st.build_enemy_block_0.fill(false);
    st.build_enemy_block_1.fill(false);

    auto mark_hex_disk = [&](int center, int rad, std::array<bool, MAP_N>& arr) {
        if (!valid(center)) return;
        int cy = center / 50, cx = center % 50;
        int y0 = std::max(0, cy - rad), y1 = std::min(49, cy + rad);
        int x_pad = rad + rad / 2 + 2;
        int x0 = std::max(0, cx - x_pad), x1 = std::min(49, cx + x_pad);
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int q = y * 50 + x;
                if (distance(center, q) <= rad) arr[q] = true;
            }
        }
    };

    for (const auto& b : o.buildings) {
        if (b.hp <= 0) continue;
        int br = radius(b.kind);
        if (b.team == o.me) {
            if (!b.left && extends(b.kind)) {
                mark_hex_disk(b.pos, 5 + br, st.build_in_range_0);
                mark_hex_disk(b.pos, 6 + br, st.build_in_range_1);
            }
            mark_hex_disk(b.pos, br + (br ? 1 : 0), st.build_enemy_block_0);
            mark_hex_disk(b.pos, br + 2, st.build_enemy_block_1);
        } else {
            int excl = (b.kind == Wall ? 3 : 9) + br;
            mark_hex_disk(b.pos, excl, st.build_enemy_block_0);
            mark_hex_disk(b.pos, excl + 1, st.build_enemy_block_1);
        }
    }
    for (const auto& kb : st.enemy_buildings) {
        if (valid(kb.b.pos) && st.visible[kb.b.pos]) continue;
        int br = radius(kb.b.kind);
        int excl = (kb.b.kind == Wall ? 3 : 9) + br;
        mark_hex_disk(kb.b.pos, excl, st.build_enemy_block_0);
        mark_hex_disk(kb.b.pos, excl + 1, st.build_enemy_block_1);
    }
    for (const auto& u : o.units) {
        if (u.hp <= 0 || !valid(u.pos)) continue;
        st.build_enemy_block_0[u.pos] = true;
        st.build_enemy_block_1[u.pos] = true;
        for (int nb : neighbors(u.pos)) st.build_enemy_block_1[nb] = true;
    }

    st.cand_build_0.clear();
    st.cand_build_1.clear();
    for (int p = 0; p < MAP_N; ++p) {
        if (st.build_land_0[p] && st.build_in_range_0[p] && !st.build_site_block_0[p] && !st.build_enemy_block_0[p]) {
            st.cand_build_0.push_back(p);
        }
        if (st.build_land_1[p] && st.build_in_range_1[p] && !st.build_site_block_1[p] && !st.build_enemy_block_1[p]) {
            st.cand_build_1.push_back(p);
        }
    }

    st.flow_cache.clear();
}

}

namespace bot {

const std::array<int, MAP_N>& get_flow_field(int goal, BotState& st) {
    for (const auto& ff : st.flow_cache) {
        if (ff.goal == goal) return ff.dist;
    }
    st.flow_cache.emplace_back();
    FlowField& ff = st.flow_cache.back();
    ff.goal = goal;
    ff.dist.fill(INF_DIST);
    if (!valid(goal)) return ff.dist;

    std::queue<int> q;
    if (!st.dynamic_blocked[goal]) {
        ff.dist[goal] = 0;
        q.push(goal);
    } else {
        for (int nb : neighbors(goal)) {
            if (!st.dynamic_blocked[nb] && ff.dist[nb] > 1) {
                ff.dist[nb] = 1;
                q.push(nb);
            }
        }
        if (q.empty()) {
            for (int nb : neighbors(goal)) {
                for (int nb2 : neighbors(nb)) {
                    if (!st.dynamic_blocked[nb2] && ff.dist[nb2] > 2) {
                        ff.dist[nb2] = 2;
                        q.push(nb2);
                    }
                }
            }
        }
    }
    while (!q.empty()) {
        int u = q.front();
        q.pop();
        int nd = ff.dist[u] + 1;
        for (int v : neighbors(u)) {
            if (!st.dynamic_blocked[v] && ff.dist[v] > nd) {
                ff.dist[v] = nd;
                q.push(v);
            }
        }
    }
    return ff.dist;
}

int min_my_base_dist(int p, const BotState& st) {
    int best = INF_DIST;
    for (int bp : st.my_base_positions) {
        best = std::min(best, distance(p, bp));
    }
    return best < INF_DIST ? best : (valid(st.home_base_pos) ? distance(p, st.home_base_pos) : 25);
}

int closest_enemy_base_dist(int p, const Obs& o) {
    int best = INF_DIST;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if ((int)i == o.me || !o.alive[i] || !valid(o.bases[i])) continue;
        best = std::min(best, distance(p, o.bases[i]));
    }
    return best;
}

bool can_build_fast(int kind, int p, int ore, int avail_money,
                    const std::vector<PlannedBuild>& planned,
                    const Obs& o, const BotState& st) {
    if (kind <= Base || !o.unlocked(kind) || !valid(p) || avail_money < prices[kind]) return false;
    if (st.bad_site_until[p] > o.round) return false;
    int r = radius(kind);
    if (r == 0) {
        if (!st.build_land_0[p] || !st.build_in_range_0[p] || st.build_site_block_0[p] || st.build_enemy_block_0[p])
            return false;
    } else {
        if (!st.build_land_1[p] || !st.build_in_range_1[p] || st.build_site_block_1[p] || st.build_enemy_block_1[p])
            return false;
    }
    if (kind == Collector) {
        if (!valid(ore) || distance(p, ore) != 1) return false;
        int idx = st.ore_index[ore];
        if (idx < 0 || st.ores[idx].left == 0 || st.ores[idx].owner >= 0) return false;
    } else if (ore != -1) {
        return false;
    }
    for (const auto& pb : planned) {
        const int gap = distance(p, pb.pos) - r - radius(pb.kind);
        if (gap <= int(r || radius(pb.kind)) || (kind == Collector && ore == pb.ore)) return false;
    }
    return o.can_build(kind, p, ore);
}

int find_best_build_site(int kind, int prefer_target, int min_home_dist, int max_home_dist,
                         int avail_money, const std::vector<PlannedBuild>& planned,
                         const Obs& o, const BotState& st) {
    if (!o.unlocked(kind) || avail_money < prices[kind]) return -1;
    const auto& cands = (radius(kind) == 0) ? st.cand_build_0 : st.cand_build_1;
    int best_p = -1;
    int best_score = -INF_DIST;
    for (int p : cands) {
        int hd = min_my_base_dist(p, st);
        if (hd < min_home_dist || hd > max_home_dist) continue;
        if (!can_build_fast(kind, p, -1, avail_money, planned, o, st)) continue;

        int sc = 0;
        if (o.tiles[p] == '^') sc += 30;
        if (valid(prefer_target)) sc -= distance(p, prefer_target) * 14;
        sc -= hd * 3;

        if (kind == Workshop) {
            int boosted = 0;
            for (const auto& b : o.buildings) {
                if (b.team == o.me && (b.kind == Barracks || b.kind == Castle)) {
                    int gap = distance(p, b.pos) - 2;
                    if (gap <= 3) ++boosted;
                }
            }
            sc += boosted * 150;
        } else if (kind == Tower || kind == Cannon || kind == Castle) {
            int ed = closest_enemy_base_dist(p, o);
            if (ed < INF_DIST) sc -= ed * 5;
            if (o.tiles[p] == '^') sc += 45;
            if (kind == Castle && hd < 3) sc -= 80;
        } else if (kind == Academy) {
            int ed = closest_enemy_base_dist(p, o);
            if (ed < INF_DIST) sc += ed * 4; // tuck Academy safely away from enemy
        } else if (kind == Barracks) {
            int ed = closest_enemy_base_dist(p, o);
            if (ed < INF_DIST) sc += ed * 3; // tuck Barracks behind Base/Castle so enemies cannot snipe cap!
        }
        if (sc > best_score) {
            best_score = sc;
            best_p = p;
        }
    }
    return best_p;
}

struct MacroSummary {
    int my_bases = 0;
    int barracks_done = 0, barracks_all = 0;
    int collectors_done = 0, collectors_all = 0;
    int active_collectors = 0;
    int castles_done = 0, castles_all = 0;
    int workshops_all = 0;
    int academies_done = 0, academies_all = 0;
    int towers_all = 0;
    int cannons_all = 0;
    int beacons_all = 0;

    int my_combat_units = 0;
    int my_scouts = 0;
    int my_medics = 0;
    int my_spears = 0;
    int my_shields = 0;
    int my_archers = 0;
    int my_sappers = 0;
    int my_knights = 0;
    int my_ballistas = 0;
    int my_riders = 0;
    int my_gunners = 0;
    int my_trebuchets = 0;
    int my_army_value = 0;

    int enemy_near_home_power = 0;
    int nearest_enemy_home_dist = INF_DIST;
    int enemy_cav_threat = 0;
    int enemy_ranged_threat = 0;
    int enemy_melee_threat = 0;
    int enemy_gunner_threat = 0;
    int enemy_siege_threat = 0;
    int enemy_bldg_threat = 0;
    int visible_enemy_power = 0;
};

MacroSummary summarize_macro(const Obs& o, const BotState& st) {
    MacroSummary m;
    for (const auto& b : o.buildings) {
        if (b.hp <= 0) continue;
        if (b.team == o.me) {
            if (b.kind == Base) ++m.my_bases;
            else if (b.kind == Barracks) { ++m.barracks_all; if (!b.left) ++m.barracks_done; }
            else if (b.kind == Collector) {
                ++m.collectors_all;
                if (!b.left) {
                    ++m.collectors_done;
                    int idx = valid(b.ore) ? st.ore_index[b.ore] : -1;
                    if (idx < 0 || st.ores[idx].left != 0) ++m.active_collectors;
                }
            }
            else if (b.kind == Castle) { ++m.castles_all; if (!b.left) ++m.castles_done; }
            else if (b.kind == Workshop) ++m.workshops_all;
            else if (b.kind == Academy) { ++m.academies_all; if (!b.left) ++m.academies_done; }
            else if (b.kind == Tower) ++m.towers_all;
            else if (b.kind == Cannon) ++m.cannons_all;
            else if (b.kind == Beacon) ++m.beacons_all;
        } else {
            if (b.kind == Tower || b.kind == Castle || b.kind == Wall || b.kind == Cannon) {
                ++m.enemy_bldg_threat;
            }
        }
    }
    for (const auto& kb : st.enemy_buildings) {
        if (valid(kb.b.pos) && st.visible[kb.b.pos]) continue;
        if (kb.b.kind == Tower || kb.b.kind == Castle || kb.b.kind == Wall || kb.b.kind == Cannon) {
            ++m.enemy_bldg_threat;
        }
    }
    for (const auto& u : o.units) {
        if (u.hp <= 0) continue;
        if (u.team == o.me) {
            if (u.kind == Scout) ++m.my_scouts;
            else {
                ++m.my_combat_units;
                m.my_army_value += unit_value(u.kind);
            }
            if (u.kind == Medic) ++m.my_medics;
            else if (u.kind == Spear) ++m.my_spears;
            else if (u.kind == Shield) ++m.my_shields;
            else if (u.kind == Archer) ++m.my_archers;
            else if (u.kind == Sapper) ++m.my_sappers;
            else if (u.kind == Knight) ++m.my_knights;
            else if (u.kind == Ballista) ++m.my_ballistas;
            else if (u.kind == Rider) ++m.my_riders;
            else if (u.kind == Gunner) ++m.my_gunners;
            else if (u.kind == Trebuchet) ++m.my_trebuchets;
        } else {
            m.visible_enemy_power += unit_value(u.kind);
            int d = min_my_base_dist(u.pos, st);
            for (const auto& b : o.buildings) {
                if (b.team == o.me && b.kind == Collector && b.hp > 0) {
                    d = std::min(d, distance(u.pos, b.pos) + 4);
                }
            }
            m.nearest_enemy_home_dist = std::min(m.nearest_enemy_home_dist, d);
            if (d <= 18) m.enemy_near_home_power += unit_value(u.kind);
        }
    }
    for (const auto& ku : st.enemy_units) {
        if (o.round - ku.round > 45) continue;
        int val = unit_value(ku.kind);
        if (ku.kind == Knight || ku.kind == Rider || ku.kind == Scout) m.enemy_cav_threat += val;
        else if (ku.kind == Archer || ku.kind == Gunner || ku.kind == Ballista || ku.kind == Trebuchet) m.enemy_ranged_threat += val;
        else if (ku.kind == Spear || ku.kind == Shield || ku.kind == Sapper) m.enemy_melee_threat += val;
        if (ku.kind == Gunner) m.enemy_gunner_threat += val;
        if (ku.kind == Ballista || ku.kind == Trebuchet) m.enemy_siege_threat += val;
    }
    return m;
}

int choose_unit_to_train(const Building& b, const MacroSummary& m, const Obs& o, const BotState& st) {
    int avail_pop = o.cap - o.pop;
    if (avail_pop <= 0) return -1;

    int desired_scouts = st.is_ffa ? 2 : 1;
    if (m.my_scouts < desired_scouts && o.round < 220 && b.kind == Barracks) {
        return Scout;
    }

    bool under_rush = m.enemy_near_home_power >= 120 && m.nearest_enemy_home_dist <= 13 &&
                      m.my_army_value < m.enemy_near_home_power * 11 / 10;
    bool heavy_gunners = m.enemy_gunner_threat >= 180;
    bool enemy_has_siege = m.enemy_siege_threat >= 130;
    bool heavy_cav = m.enemy_cav_threat >= 150;
    bool heavy_ranged = m.enemy_ranged_threat >= 180;
    bool heavy_spears = !heavy_cav && (m.enemy_melee_threat > m.enemy_cav_threat + 120);

    // Castle trains double speed -> prioritize Knights, Trebuchets, Ballistas, Gunners, Riders!
    if (b.kind == Castle) {
        if (o.age >= 3 && avail_pop >= 2 && m.my_combat_units >= 12 && m.my_trebuchets < 3 &&
            (m.enemy_bldg_threat >= 1 || o.round >= 240)) {
            return Trebuchet;
        }
        if (o.unlocked(Knight)) {
            int want_ballistas = (heavy_cav && !heavy_ranged && m.enemy_bldg_threat == 0) ? 0 : ((m.enemy_bldg_threat >= 1 || m.my_combat_units >= 12) ? 3 : 2);
            if (m.my_ballistas < want_ballistas && m.my_combat_units >= 9 && !under_rush && o.age == 2) {
                return Ballista;
            }
            int want_knights_pct = enemy_has_siege ? 36 : (heavy_spears ? 20 : 28);
            if (m.my_knights < std::max(4, m.my_combat_units * want_knights_pct / 100) || !under_rush) {
                if (heavy_spears && o.unlocked(Rider) && m.my_riders < std::max(4, m.my_combat_units * 28 / 100)) {
                    return Rider;
                }
                return Knight;
            }
        }
        if (o.unlocked(Gunner) && m.my_gunners < std::max(4, m.my_combat_units * 30 / 100)) return Gunner;
        if (o.unlocked(Rider)) return Rider;
    }

    // Siege support from Barracks if needed
    if (o.age >= 3 && avail_pop >= 2 && m.my_combat_units >= 15 && m.my_trebuchets < 2 &&
        !under_rush && (m.enemy_bldg_threat >= 2 || o.round >= 280)) {
        return Trebuchet;
    }
    int max_ballistas = (heavy_cav && !heavy_ranged && m.enemy_bldg_threat == 0) ? 0 : 2;
    if (o.age >= 2 && m.my_combat_units >= 9 && m.my_ballistas < max_ballistas && !under_rush &&
        (m.enemy_bldg_threat >= 1 || m.my_combat_units >= 12 || o.round > 160)) {
        return Ballista;
    }
    if (o.age == 1 && m.my_combat_units >= 8 && m.my_sappers < 2 && !under_rush && m.enemy_bldg_threat >= 1) {
        return Sapper;
    }

    int bio_count = m.my_combat_units - m.my_ballistas - m.my_trebuchets;
    int desired_medics = std::min(6, bio_count / 6);
    if (bio_count >= 5 && m.my_medics < desired_medics && !under_rush) {
        return Medic;
    }

    // Keep Shields in front to halve Archer/Tower/Castle damage, UNLESS enemy has heavy Gunners!
    if (o.unlocked(Gunner)) {
        int want_shields = heavy_gunners ? 0 : std::max(3, m.my_combat_units * 20 / 100);
        int want_spears = std::max(3, heavy_cav ? (m.my_combat_units * 28 / 100) : (m.my_combat_units * 16 / 100));
        int want_knights = std::max(4, m.my_combat_units * (enemy_has_siege ? 34 : (heavy_spears ? 20 : 28)) / 100);
        int want_gunners = std::max(4, m.my_combat_units * (heavy_spears ? 34 : 28) / 100);
        if (m.my_shields < want_shields) return Shield;
        if (m.my_spears < want_spears) return Spear;
        if (m.my_gunners < want_gunners) return Gunner;
        if (m.my_knights < want_knights) return Knight;
        if (!heavy_cav && m.my_riders < std::max(2, m.my_combat_units * 18 / 100)) return Rider;
        return (m.my_gunners <= m.my_knights) ? Gunner : Knight;
    }

    if (o.age >= 2) {
        int want_shields = heavy_gunners ? 0 : std::max(3, (m.enemy_ranged_threat > 100) ? (m.my_combat_units * 24 / 100) : (m.my_combat_units * 18 / 100));
        int desired_spears = std::max(3, heavy_cav ? (m.my_combat_units * 28 / 100) : (m.my_combat_units * 18 / 100));
        int want_knights = std::max(4, m.my_combat_units * (enemy_has_siege ? 34 : (heavy_spears ? 20 : 28)) / 100);
        int want_riders = std::max(3, m.my_combat_units * (heavy_cav ? 15 : (heavy_spears ? 32 : 24)) / 100);
        if (m.my_shields < want_shields) return Shield;
        if (m.my_spears < desired_spears) return Spear;
        if (m.my_riders < want_riders) return Rider;
        if (m.my_knights < want_knights) return Knight;
        return heavy_cav ? Knight : ((m.my_riders <= m.my_knights) ? Rider : Knight);
    }

    int want_shields = (m.enemy_ranged_threat > m.enemy_cav_threat) ? 44 : 32;
    int want_spears = (m.enemy_cav_threat > 100) ? 28 : 18;
    if (m.my_combat_units == 0) return Spear;
    if (m.my_shields * 100 < std::max(1, m.my_combat_units) * want_shields) return Shield;
    if (m.my_spears * 100 < std::max(1, m.my_combat_units) * want_spears) return Spear;
    return Archer;
}

void run_macro(const Obs& o, BotState& st, Commands& c, int& avail_money, std::vector<PlannedBuild>& planned) {
    MacroSummary m = summarize_macro(o, st);
    bool under_rush = (m.enemy_near_home_power >= 120 && m.nearest_enemy_home_dist <= 13 &&
                       m.my_army_value < m.enemy_near_home_power * 11 / 10);
    if (avail_money >= 240 && m.nearest_enemy_home_dist > 10) under_rush = false;

    // 1. Tech Research (keep academy_idle == 0!)
    if (m.academies_done > 0 && o.research < 0 && (int)c.orders.size() < 500) {
        int chosen_tech = -1;
        int t1_t2_army = m.my_combat_units - m.my_gunners - m.my_trebuchets;
        if (!(o.mask & (1 << Veterans)) && t1_t2_army >= 12) {
            chosen_tech = Veterans;
        } else if (!(o.mask & (1 << Powder))) {
            chosen_tech = Powder;
        } else if (!(o.mask & (1 << Veterans))) {
            chosen_tech = Veterans;
        } else if (!(o.mask & (1 << Mining))) {
            chosen_tech = Mining;
        }
        if (chosen_tech >= 0 && avail_money >= tech_price(chosen_tech) && o.can_research(chosen_tech)) {
            c.research(chosen_tech);
            avail_money -= tech_price(chosen_tech);
        }
    }

    // 2. Age Upgrades
    bool ready_age2 = (o.age == 1 && o.upgrade == 0 && !under_rush &&
                       m.barracks_done >= 1 && m.my_combat_units >= 6 &&
                       m.my_army_value >= m.visible_enemy_power * 8 / 10 &&
                       (m.collectors_all >= 2 || o.round >= 50));
    int min_age3_units = st.is_ffa ? 11 : 13;
    int enemy_cmp_pct = st.is_ffa ? 85 : 100;
    bool ready_age3 = (o.age == 2 && o.upgrade == 0 && !under_rush &&
                       m.castles_done >= 1 &&
                       ((m.my_combat_units >= min_age3_units && m.my_army_value >= m.visible_enemy_power * enemy_cmp_pct / 100) ||
                        (o.income >= 26 && m.my_combat_units >= 11 && m.my_army_value >= m.visible_enemy_power * 9 / 10)));
    if (ready_age2 && avail_money >= 280) {
        c.upgrade();
        avail_money -= 280;
        ready_age2 = false;
    } else if (ready_age3 && avail_money >= 520) {
        c.upgrade();
        avail_money -= 520;
        ready_age3 = false;
    }

    // Determine clean macro saving goal
    int save_target = 0;
    bool army_healthy_for_castle = (m.my_combat_units >= 7 || m.my_army_value >= 380);
    bool army_healthy_for_age3 = (m.my_combat_units >= min_age3_units &&
                                  m.my_army_value >= std::max(550, m.visible_enemy_power * enemy_cmp_pct / 100));
    if (!under_rush) {
        if (o.age >= 3 && m.academies_all == 0) {
            save_target = prices[Academy]; // 180
        } else if (o.age == 2 && m.castles_all == 0 && army_healthy_for_castle) {
            save_target = prices[Castle]; // 260
        } else if (ready_age2) {
            save_target = 280;
        } else if (ready_age3 && (army_healthy_for_age3 || o.income >= 26)) {
            save_target = 520;
        } else if (m.academies_done > 0 && o.research < 0 && m.my_combat_units >= 9) {
            if (!(o.mask & (1 << Veterans)) && (m.my_combat_units - m.my_gunners - m.my_trebuchets) >= 11) save_target = 300;
            else if (!(o.mask & (1 << Powder))) save_target = 260;
            else if (!(o.mask & (1 << Veterans))) save_target = 300;
            else if (!(o.mask & (1 << Mining)) && m.active_collectors >= 3 && o.round < 650) save_target = 180;
        }
    }

    // 3. First Barracks always top priority
    if (m.barracks_all == 0 && avail_money >= prices[Barracks] && (int)c.orders.size() < 500) {
        int site = find_best_build_site(Barracks, st.home_base_pos, 2, 11, avail_money, planned, o, st);
        if (valid(site)) {
            c.build(Barracks, site);
            planned.push_back({Barracks, site, -1});
            avail_money -= prices[Barracks];
            ++m.barracks_all;
        }
    }

    // Center / primary shrine reference for forward placement
    int center_shrine = (!o.sites.empty()) ? o.sites[0].pos : st.home_base_pos;
    int best_sh_d = INF_DIST;
    for (const auto& s : o.sites) {
        int d = min_my_base_dist(s.pos, st);
        if (s.second >= 0) d -= 4;
        if (d < best_sh_d) { best_sh_d = d; center_shrine = s.pos; }
    }

    // 4. Castle (Age 2) & Academy (Age 3)
    if (o.age >= 2 && m.castles_all == 0 && avail_money >= prices[Castle] && (int)c.orders.size() < 500) {
        int site = find_best_build_site(Castle, center_shrine, 3, 10, avail_money, planned, o, st);
        if (!valid(site)) site = find_best_build_site(Castle, st.home_base_pos, 2, 16, avail_money, planned, o, st);
        if (valid(site)) {
            c.build(Castle, site);
            planned.push_back({Castle, site, -1});
            avail_money -= prices[Castle];
            ++m.castles_all;
            if (save_target == prices[Castle]) save_target = 0;
        }
    }
    if (o.age >= 3 && m.academies_all == 0 && avail_money >= prices[Academy] && (int)c.orders.size() < 500) {
        int site = find_best_build_site(Academy, st.home_base_pos, 2, 12, avail_money, planned, o, st);
        if (!valid(site)) site = find_best_build_site(Academy, st.home_base_pos, 2, 20, avail_money, planned, o, st);
        if (valid(site)) {
            c.build(Academy, site);
            planned.push_back({Academy, site, -1});
            avail_money -= prices[Academy];
            ++m.academies_all;
            if (save_target == prices[Academy]) save_target = 0;
        }
    }

    // 5. Collectors on safe ores (allow Collectors even while saving unless right next to goal!)
    bool allow_collector_spend = (!under_rush || m.active_collectors < 3) && o.round < 900 &&
                                 (m.collectors_all < 2 || save_target == 0 ||
                                  avail_money >= save_target + prices[Collector] ||
                                  (m.active_collectors < 6 && avail_money + 60 < save_target));
    if (allow_collector_spend && (int)c.orders.size() < 500) {
        struct OreCand { int ore_pos; int build_pos; int score; };
        std::vector<OreCand> cands;
        for (const auto& ko : st.ores) {
            if (ko.left == 0 || ko.owner >= 0) continue;
            bool already_claimed = false;
            for (const auto& pb : planned) {
                if (pb.kind == Collector && pb.ore == ko.pos) { already_claimed = true; break; }
            }
            if (already_claimed) continue;

            int hd = min_my_base_dist(ko.pos, st);
            int ed = closest_enemy_base_dist(ko.pos, o);
            if (ed < hd - 2 && o.round < 180) continue;
            bool enemy_near = false;
            for (const auto& u : o.units) {
                if (u.team != o.me && distance(u.pos, ko.pos) <= 7) { enemy_near = true; break; }
            }
            if (enemy_near) continue;

            int best_bp = -1;
            int best_bp_sc = -INF_DIST;
            for (int nb : neighbors(ko.pos)) {
                if (!can_build_fast(Collector, nb, ko.pos, avail_money, planned, o, st)) continue;
                int bsc = (o.tiles[nb] == '^' ? 10 : 0) - hd;
                if (bsc > best_bp_sc) { best_bp_sc = bsc; best_bp = nb; }
            }
            if (valid(best_bp)) {
                int sc = (o.tiles[ko.pos] == '*' ? 90 : 35) - hd * 4;
                cands.push_back({ko.pos, best_bp, sc});
            }
        }
        std::sort(cands.begin(), cands.end(), [](const OreCand& a, const OreCand& b) { return a.score > b.score; });
        int max_collectors_now = (o.round < 25) ? 2 : (o.round < 90 ? 4 : 12);
        for (const auto& oc : cands) {
            if (m.collectors_all >= max_collectors_now) break;
            if (avail_money < prices[Collector]) break;
            if (save_target > 0 && m.collectors_all >= 3 && avail_money - prices[Collector] < save_target &&
                !(m.active_collectors < 6 && avail_money + 40 < save_target)) break;
            if (can_build_fast(Collector, oc.build_pos, oc.ore_pos, avail_money, planned, o, st)) {
                c.build(Collector, oc.build_pos, oc.ore_pos);
                planned.push_back({Collector, oc.build_pos, oc.ore_pos});
                avail_money -= prices[Collector];
                ++m.collectors_all;
            }
        }

        // Step-by-step Beacon expansion toward unclaimed ores or our nearest shrine
        bool allow_beacon = (save_target == 0 || (m.active_collectors < 5 && avail_money + 40 < save_target));
        if (o.round >= 75 && o.round - st.last_beacon_round >= 18 && m.beacons_all < 5 &&
            allow_beacon && avail_money >= prices[Beacon]) {
            int expand_target = -1;
            int best_ore_sc = -INF_DIST;
            if (m.active_collectors < 6) {
                for (const auto& ko : st.ores) {
                    if (ko.left == 0 || ko.owner >= 0) continue;
                    int hd = min_my_base_dist(ko.pos, st);
                    int ed = closest_enemy_base_dist(ko.pos, o);
                    if (hd <= 7) continue;
                    if (o.round < 140 && ed < hd - 2) continue;
                    if (ed <= 7) continue;
                    bool enemy_near = false;
                    for (const auto& u : o.units) {
                        if (u.team != o.me && distance(u.pos, ko.pos) <= 6) { enemy_near = true; break; }
                    }
                    if (enemy_near) continue;
                    int sc = (o.tiles[ko.pos] == '*' ? 65 : 25) - hd * 3;
                    if (sc > best_ore_sc) { best_ore_sc = sc; expand_target = ko.pos; }
                }
            }
            if (!valid(expand_target) && st.is_ffa && valid(center_shrine)) {
                expand_target = center_shrine;
            }
            if (valid(expand_target)) {
                int min_existing_d = INF_DIST;
                for (const auto& b : o.buildings) {
                    if (b.team == o.me && !b.left && extends(b.kind)) {
                        min_existing_d = std::min(min_existing_d, distance(b.pos, expand_target));
                    }
                }
                int bsite = find_best_build_site(Beacon, expand_target, 4, 28, avail_money, planned, o, st);
                if (valid(bsite) && distance(bsite, expand_target) <= min_existing_d - 1) {
                    c.build(Beacon, bsite);
                    planned.push_back({Beacon, bsite, -1});
                    avail_money -= prices[Beacon];
                    st.last_beacon_round = o.round;
                    ++m.beacons_all;
                }
            }
        }
    }

    // 6. Barracks, Workshop, 2nd Castle, Defensive / Shrine Towers & Cannons
    int age_max_cap = (o.age == 1 ? 45 : (o.age == 2 ? 75 : 110));
    int target_barracks = (o.age == 1) ? 2 : (o.age == 2 ? 3 : 4);
    bool need_cap = (o.cap < age_max_cap && o.pop + 4 >= o.cap);
    bool allow_extra_prod = (save_target == 0);
    if ((need_cap || (m.barracks_all < target_barracks && allow_extra_prod && avail_money >= 130)) &&
        avail_money >= prices[Barracks] && (save_target == 0 || need_cap || avail_money >= save_target + prices[Barracks]) &&
        (int)c.orders.size() < 500) {
        int site = find_best_build_site(Barracks, st.home_base_pos, 2, 9, avail_money, planned, o, st);
        if (!valid(site)) site = find_best_build_site(Barracks, st.home_base_pos, 2, 16, avail_money, planned, o, st);
        if (valid(site)) {
            c.build(Barracks, site);
            planned.push_back({Barracks, site, -1});
            avail_money -= prices[Barracks];
            ++m.barracks_all;
        }
    }

    if (o.age >= 2 && m.workshops_all == 0 && m.castles_all >= 1 && allow_extra_prod &&
        avail_money >= prices[Workshop] + 60 && (int)c.orders.size() < 500) {
        int site = find_best_build_site(Workshop, st.home_base_pos, 2, 14, avail_money, planned, o, st);
        if (valid(site)) {
            c.build(Workshop, site);
            planned.push_back({Workshop, site, -1});
            avail_money -= prices[Workshop];
            ++m.workshops_all;
        }
    }

    if (o.age >= 3 && m.academies_all >= 1 && m.castles_all < 2 && o.cap < 110 &&
        save_target == 0 && avail_money >= prices[Castle] + 150 && (int)c.orders.size() < 500) {
        int site = find_best_build_site(Castle, center_shrine, 4, 26, avail_money, planned, o, st);
        if (valid(site)) {
            c.build(Castle, site);
            planned.push_back({Castle, site, -1});
            avail_money -= prices[Castle];
            ++m.castles_all;
        }
    }

    int desired_towers = st.is_ffa ? 3 : (under_rush ? 2 : (o.age >= 2 ? 1 : 0));
    bool allow_tower = (save_target == 0 || under_rush);
    if (m.towers_all < desired_towers && m.barracks_done >= 1 && allow_tower &&
        avail_money >= prices[Tower] && (under_rush || (o.age >= 2 && m.my_combat_units >= 10)) &&
        (int)c.orders.size() < 500) {
        int site = find_best_build_site(Tower, center_shrine, 2, 28, avail_money, planned, o, st);
        if (valid(site)) {
            c.build(Tower, site);
            planned.push_back({Tower, site, -1});
            avail_money -= prices[Tower];
            ++m.towers_all;
        }
    }

    int desired_cannons = st.is_ffa ? 3 : 2;
    if (o.unlocked(Cannon) && m.cannons_all < desired_cannons && save_target == 0 &&
        avail_money >= prices[Cannon] && m.my_combat_units >= 12 && (int)c.orders.size() < 500) {
        int site = find_best_build_site(Cannon, center_shrine, 3, 28, avail_money, planned, o, st);
        if (valid(site)) {
            c.build(Cannon, site);
            planned.push_back({Cannon, site, -1});
            avail_money -= prices[Cannon];
            ++m.cannons_all;
        }
    }

    // 7. Train Units: Castle first (double speed!), then Barracks
    std::vector<const Building*> producers;
    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.hp > 0 && b.left == 0 && (b.kind == Castle || b.kind == Barracks)) {
            producers.push_back(&b);
        }
    }
    std::sort(producers.begin(), producers.end(), [](const Building* a, const Building* b) {
        if (a->kind != b->kind) return a->kind == Castle;
        return a->queue < b->queue;
    });

    int current_pop = o.pop;
    for (const Building* pb : producers) {
        if ((int)c.orders.size() >= 505) break;
        if (pb->queue >= 2) continue;
        if (pb->queue == 1 && pb->remaining > 2) continue;
        int kind = choose_unit_to_train(*pb, m, o, st);
        if (kind < 0 || !o.unlocked(kind)) continue;
        int w = weight(kind);
        if (current_pop + w > o.cap) continue;
        int cost = prices[kind];
        if (avail_money < cost) continue;

        if (!under_rush && save_target > 0) {
            if (avail_money - cost < save_target) {
                bool allow_castle_trickle = (save_target == 520 && pb->kind == Castle && o.income >= 24 && m.my_combat_units < 14 && avail_money < 240);
                if (!allow_castle_trickle) continue;
            }
        }

        c.train(pb->id, kind);
        avail_money -= cost;
        current_pop += w;
        if (kind == Scout) ++m.my_scouts;
        else {
            ++m.my_combat_units;
            if (kind == Medic) ++m.my_medics;
            else if (kind == Spear) ++m.my_spears;
            else if (kind == Shield) ++m.my_shields;
            else if (kind == Archer) ++m.my_archers;
            else if (kind == Sapper) ++m.my_sappers;
            else if (kind == Knight) ++m.my_knights;
            else if (kind == Ballista) ++m.my_ballistas;
            else if (kind == Rider) ++m.my_riders;
            else if (kind == Gunner) ++m.my_gunners;
            else if (kind == Trebuchet) ++m.my_trebuchets;
        }
    }
}

}

namespace bot {

struct CombatContext {
    std::array<int, MAP_N> friendly_occ;
    std::array<bool, MAP_N> enemy_occ;
    std::array<int, 4> shrine_counts{};
    int max_enemy_shrines = 0;
    int primary_enemy_team = -1;
    int primary_attack_goal = -1;
};

int pick_primary_enemy_team(const Obs& o, const BotState& st) {
    int best_team = -1;
    int best_score = -INF_DIST;
    std::array<int, 4> team_shrines{};
    for (const auto& s : o.sites) {
        if (s.owner >= 0 && s.owner < 4) ++team_shrines[s.owner];
    }
    for (int t = 0; t < st.num_teams && t < (int)o.alive.size(); ++t) {
        if (t == o.me || !o.alive[t]) continue;
        int bpos = (t < (int)o.bases.size()) ? o.bases[t] : -1;
        int dist = (valid(bpos) && valid(st.home_base_pos)) ? st.base_dist[bpos] : 40;
        if (dist >= INF_DIST) dist = 45;
        int sc = -dist * 5;
        if (st.is_ffa) {
            sc += team_shrines[t] * 140;
            sc -= st.enemy_power[t] / 8;
        }
        if (sc > best_score) {
            best_score = sc;
            best_team = t;
        }
    }
    return best_team;
}

void run_building_targeting(const Obs& o, const BotState& st, Commands& c) {
    std::vector<const Unit*> enemy_units;
    for (const auto& u : o.units) {
        if (u.team != o.me && u.hp > 0) enemy_units.push_back(&u);
    }
    if (enemy_units.empty()) return;

    std::vector<int> planned_dmg(enemy_units.size(), 0);
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.hp <= 0 || b.left > 0) continue;
        if ((int)c.orders.size() >= 508) break;
        if (b.kind != Tower && b.kind != Castle && b.kind != Cannon) continue;
        if (b.kind == Cannon && b.ready > 0) continue;

        int rng = unit_range(b.kind, o.mask);
        int best_idx = -1;
        int best_sc = -INF_DIST;
        for (size_t i = 0; i < enemy_units.size(); ++i) {
            const Unit* eu = enemy_units[i];
            int d = distance(b.pos, eu->pos);
            if (d > rng) continue;
            if (!has_direct_los(b.pos, eu->pos, o, st)) continue;
            int rem_hp = eu->hp - planned_dmg[i];
            if (rem_hp <= 0) continue;

            int dmg = estimate_unit_dmg(b.kind, eu->kind, o.mask, o.tiles[eu->pos]);
            int sc = unit_value(eu->kind) * 3;
            if (eu->kind == Trebuchet || eu->kind == Ballista || eu->kind == Sapper) sc += 260;
            else if (eu->kind == Gunner || eu->kind == Medic) sc += 140;
            if (dmg >= rem_hp) sc += 450;
            sc += std::max(0, 200 - rem_hp);
            sc -= d * 4;
            if (sc > best_sc) {
                best_sc = sc;
                best_idx = (int)i;
            }
        }
        if (best_idx >= 0) {
            c.attack(b.id, enemy_units[best_idx]->id);
            int hits = (b.kind == Castle) ? 2 : 1;
            int dmg = estimate_unit_dmg(b.kind, enemy_units[best_idx]->kind, o.mask, o.tiles[enemy_units[best_idx]->pos]);
            planned_dmg[best_idx] += dmg * hits;
        }
    }
}

void run_combat_and_movement(const Obs& o, BotState& st, Commands& c) {
    CombatContext ctx;
    ctx.friendly_occ.fill(-1);
    ctx.enemy_occ.fill(false);

    std::vector<const Unit*> my_units;
    std::vector<const Unit*> enemy_units;
    std::vector<const Building*> enemy_bldgs;
    for (const auto& u : o.units) {
        if (u.hp <= 0) continue;
        if (u.team == o.me) {
            if (valid(u.pos)) ctx.friendly_occ[u.pos] = (int)my_units.size();
            my_units.push_back(&u);
        } else {
            if (valid(u.pos)) ctx.enemy_occ[u.pos] = true;
            enemy_units.push_back(&u);
        }
    }
    for (const auto& b : o.buildings) {
        if (b.team != o.me && b.hp > 0) enemy_bldgs.push_back(&b);
    }

    for (const auto& s : o.sites) {
        if (s.owner >= 0 && s.owner < 4) ++ctx.shrine_counts[s.owner];
    }
    for (int t = 0; t < st.num_teams; ++t) {
        if (t != o.me) ctx.max_enemy_shrines = std::max(ctx.max_enemy_shrines, ctx.shrine_counts[t]);
    }
    ctx.primary_enemy_team = pick_primary_enemy_team(o, st);
    if (ctx.primary_enemy_team >= 0 && ctx.primary_enemy_team < (int)o.bases.size()) {
        ctx.primary_attack_goal = o.bases[ctx.primary_enemy_team];
    }

    // Home threat across ALL our bases and collectors
    int home_threat_pos = -1;
    int best_threat_dist = INF_DIST;
    int home_enemy_power = 0;
    int my_combat_power = 0;
    int siege_count = 0;
    std::vector<int> siege_positions;
    int friendly_castle_pos = -1;

    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.hp > 0 && b.kind == Castle) friendly_castle_pos = b.pos;
    }

    for (const Unit* u : my_units) {
        if (u->kind != Scout) my_combat_power += unit_value(u->kind);
        if (u->kind == Ballista || u->kind == Trebuchet || u->kind == Sapper) {
            ++siege_count;
            if (u->kind == Ballista || u->kind == Trebuchet) siege_positions.push_back(u->pos);
        }
    }

    for (const Unit* eu : enemy_units) {
        int d = min_my_base_dist(eu->pos, st);
        for (const auto& b : o.buildings) {
            if (b.team == o.me && b.hp > 0 && (b.kind == Collector || b.kind == Castle || b.kind == Academy || b.kind == Barracks)) {
                d = std::min(d, distance(eu->pos, b.pos) + 3);
            }
        }
        if (d <= 15) {
            home_enemy_power += unit_value(eu->kind);
            if (d < best_threat_dist) {
                best_threat_dist = d;
                home_threat_pos = eu->pos;
            }
        }
    }
    if (home_enemy_power < 60 && best_threat_dist > 11) {
        home_threat_pos = -1;
    }

    // Rank shrines (in FFA target shrine leader instead of wasting army in 3-way center brawl!)
    struct ShrineScore { int idx; int pos; int score; };
    std::vector<ShrineScore> desired_shrines;
    for (int si = 0; si < (int)o.sites.size(); ++si) {
        const auto& s = o.sites[si];
        int hd = valid(st.home_base_pos) ? st.shrine_dist[si][st.home_base_pos] : distance(s.pos, 1275);
        if (hd >= INF_DIST) hd = 45;
        int sc = -hd * 3;
        bool need_shrine_urgently = (o.round >= 480 && ctx.shrine_counts[o.me] < ctx.max_enemy_shrines);
        if (s.owner != o.me) {
            sc += need_shrine_urgently ? 420 : ((o.round >= 450) ? 260 : 120);
            if (s.owner == -1) sc += 30;
            else if (s.owner >= 0) {
                sc += 40;
                if (st.is_ffa && s.owner < 4 && ctx.shrine_counts[s.owner] >= 2) sc += 140;
            }
            if (st.is_ffa && s.second >= 0 && ctx.max_enemy_shrines >= 2 && s.owner != -1 &&
                (s.owner < 0 || s.owner >= 4 || ctx.shrine_counts[s.owner] < 2)) {
                sc -= 60;
            }
        } else {
            bool threatened = false;
            for (const Unit* eu : enemy_units) {
                if (distance(eu->pos, s.pos) <= 6 || (s.second >= 0 && distance(eu->pos, s.second) <= 6)) {
                    threatened = true; break;
                }
            }
            sc += threatened ? 300 : 40;
        }
        desired_shrines.push_back({si, s.pos, sc});
    }
    std::sort(desired_shrines.begin(), desired_shrines.end(),
              [](const ShrineScore& a, const ShrineScore& b) { return a.score > b.score; });

    int primary_shrine = (!desired_shrines.empty()) ? desired_shrines[0].pos : st.home_base_pos;
    int secondary_shrine = (desired_shrines.size() >= 2) ? desired_shrines[1].pos : primary_shrine;

    // Pick best enemy fortification / siege target (known or visible)
    int best_siege_target_pos = -1;
    int best_siege_sc = -INF_DIST;
    auto consider_siege_bldg = [&](const Building& b) {
        if (valid(ctx.primary_attack_goal) && distance(b.pos, ctx.primary_attack_goal) > 25 &&
            b.team != ctx.primary_enemy_team) return;
        int d = min_my_base_dist(b.pos, st);
        int sc = -d * 3;
        if (b.kind == Cannon) sc += 200;
        else if (b.kind == Castle) sc += 180;
        else if (b.kind == Tower) sc += 150;
        else if (b.kind == Base) sc += 120;
        else if (b.kind == Wall) sc += 60;
        if (sc > best_siege_sc) {
            best_siege_sc = sc;
            best_siege_target_pos = b.pos;
        }
    };
    for (const Building* eb : enemy_bldgs) consider_siege_bldg(*eb);
    for (const auto& kb : st.enemy_buildings) {
        if (!(valid(kb.b.pos) && st.visible[kb.b.pos])) consider_siege_bldg(kb.b);
    }
    if (!valid(best_siege_target_pos)) best_siege_target_pos = ctx.primary_attack_goal;

    // Compute army center and rally anchor
    int army_cx = 0, army_cy = 0, army_cnt = 0;
    for (const Unit* u : my_units) {
        if (u->kind != Scout) {
            army_cx += u->pos % 50;
            army_cy += u->pos / 50;
            ++army_cnt;
        }
    }
    int army_avg = (army_cnt > 0) ? ((army_cy / army_cnt) * 50 + (army_cx / army_cnt)) : st.home_base_pos;
    int army_center = st.home_base_pos;
    if (army_cnt > 0) {
        int best_ad = INF_DIST;
        for (const Unit* u : my_units) {
            if (u->kind != Scout) {
                int d = distance(u->pos, army_avg);
                if (d < best_ad) { best_ad = d; army_center = u->pos; }
            }
        }
    }
    int slow_cx = 0, slow_cy = 0, slow_cnt = 0;
    for (const Unit* u : my_units) {
        if (u->kind != Scout && !fast(u->kind)) {
            slow_cx += u->pos % 50;
            slow_cy += u->pos / 50;
            ++slow_cnt;
        }
    }
    int slow_avg = (slow_cnt > 0) ? ((slow_cy / slow_cnt) * 50 + (slow_cx / slow_cnt)) : army_center;
    int slow_anchor = -1;
    if (slow_cnt >= 3) {
        int best_sd = INF_DIST;
        for (const Unit* u : my_units) {
            if (u->kind != Scout && !fast(u->kind)) {
                int d = distance(u->pos, slow_avg);
                if (d < best_sd) { best_sd = d; slow_anchor = u->pos; }
            }
        }
    }
    int rally_anchor = valid(friendly_castle_pos) ? friendly_castle_pos : (valid(st.home_base_pos) ? st.home_base_pos : army_center);

    // Check if primary enemy base has known static defenses (Tower/Castle/Cannon/Age2+ Base)
    bool target_is_fortified = false;
    for (const Building* eb : enemy_bldgs) {
        if (eb->team == ctx.primary_enemy_team &&
            (eb->kind == Tower || eb->kind == Castle || eb->kind == Cannon || (eb->kind == Base && eb->hp > 1800))) {
            target_is_fortified = true; break;
        }
    }
    for (const auto& kb : st.enemy_buildings) {
        if (kb.b.team == ctx.primary_enemy_team &&
            (kb.b.kind == Tower || kb.b.kind == Castle || kb.b.kind == Cannon)) {
            target_is_fortified = true; break;
        }
    }

    // Precompute enemy building danger zone once per turn!
    std::array<int, MAP_N> enemy_fort_dmg_map{};
    enemy_fort_dmg_map.fill(0);
    for (const Building* eb : enemy_bldgs) {
        if (eb->left > 0 || !valid(eb->pos)) continue;
        int rng = 0;
        int dmg = 0;
        if (eb->kind == Tower || eb->kind == Castle || eb->kind == Cannon) {
            rng = unit_range(eb->kind, 0) + 1;
            dmg = attackPower[eb->kind];
        } else if (eb->kind == Base && eb->hp > 1800) {
            rng = 5;
            dmg = 25;
        }
        if (rng > 0) {
            int cy = eb->pos / 50, cx = eb->pos % 50;
            int y0 = std::max(0, cy - rng), y1 = std::min(49, cy + rng);
            int xpad = rng + rng / 2 + 2;
            int x0 = std::max(0, cx - xpad), x1 = std::min(49, cx + xpad);
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    int q = y * 50 + x;
                    if (distance(eb->pos, q) <= rng) enemy_fort_dmg_map[q] += dmg;
                }
            }
        }
    }

    int visible_enemy_power = 0;
    std::array<int, 4> team_vis_power{};
    for (const Unit* eu : enemy_units) {
        int v = unit_value(eu->kind);
        visible_enemy_power += v;
        if (eu->team >= 0 && eu->team < 4) team_vis_power[eu->team] += v;
    }
    int max_team_visible_power = 0;
    for (int t = 0; t < 4; ++t) max_team_visible_power = std::max(max_team_visible_power, team_vis_power[t]);
    int primary_vis_power = (ctx.primary_enemy_team >= 0 && ctx.primary_enemy_team < 4)
                                ? std::max(team_vis_power[ctx.primary_enemy_team], max_team_visible_power / 2)
                                : max_team_visible_power;

    bool have_siege_ready = (siege_count >= 2) || (siege_count >= 1 && my_combat_power >= 1200);
    bool we_are_strong = (my_combat_power >= std::max(400, visible_enemy_power * 12 / 10)) && (army_cnt >= 10);
    if (st.is_ffa) {
        we_are_strong = (my_combat_power >= std::max(750, primary_vis_power * 13 / 10)) && (army_cnt >= 15);
        if (ctx.shrine_counts[o.me] < 2 && o.round >= 360) we_are_strong = false;
    }
    if (target_is_fortified && !have_siege_ready && my_combat_power < std::max(1600, visible_enemy_power * 22 / 10)) {
        // Never suicide field army into enemy Castle/Age2+ Base without siege!
        we_are_strong = false;
    }

    // Also find exposed enemy collectors we can raid cleanly
    int exposed_enemy_collector = -1;
    int best_col_d = INF_DIST;
    for (const auto& kb : st.enemy_buildings) {
        if (kb.b.kind != Collector) continue;
        int d = valid(army_center) ? distance(army_center, kb.b.pos) : 30;
        bool near_fort = false;
        for (const auto& fb : st.enemy_buildings) {
            if ((fb.b.kind == Tower || fb.b.kind == Castle || fb.b.kind == Cannon || fb.b.kind == Base) &&
                distance(fb.b.pos, kb.b.pos) <= 6) {
                near_fort = true; break;
            }
        }
        if (!near_fort && d < best_col_d) {
            best_col_d = d;
            exposed_enemy_collector = kb.b.pos;
        }
    }

    // Pick ONE primary shrine focus and optionally a 2nd shrine when army is large
    int held_shrine_pos = -1;
    bool held_shrine_threatened = false;
    int contest_shrine_pos = primary_shrine;
    for (const auto& sh : desired_shrines) {
        if (o.sites[sh.idx].owner == o.me) {
            if (!valid(held_shrine_pos)) held_shrine_pos = sh.pos;
            for (const Unit* eu : enemy_units) {
                if (distance(eu->pos, sh.pos) <= 9 || (o.sites[sh.idx].second >= 0 && distance(eu->pos, o.sites[sh.idx].second) <= 9)) {
                    held_shrine_threatened = true;
                }
            }
        } else {
            contest_shrine_pos = sh.pos;
            break;
        }
    }

    int num_my = (int)my_units.size();
    std::vector<int> unit_goal(num_my, -1);
    std::vector<bool> is_garrison(num_my, false);

    // Precompute local danger / balance at unit positions (wide friendly radius so reinforcements count!)
    auto local_power_balance = [&](int pos, int& out_friendly, int& out_enemy) {
        out_friendly = 0;
        out_enemy = 0;
        for (const Unit* f : my_units) {
            if (f->kind != Scout && distance(f->pos, pos) <= 10) out_friendly += unit_value(f->kind);
        }
        for (const Unit* eu : enemy_units) {
            if (distance(eu->pos, pos) <= 9) out_enemy += unit_value(eu->kind);
        }
        for (const Building* eb : enemy_bldgs) {
            if (eb->left == 0 && (eb->kind == Tower || eb->kind == Castle || eb->kind == Cannon) &&
                distance(eb->pos, pos) <= unit_range(eb->kind, 0) + 2) {
                out_enemy += prices[eb->kind];
            }
        }
    };

    int combat_idx = 0;
    for (int i = 0; i < num_my; ++i) {
        const Unit* u = my_units[i];
        if (u->kind == Scout) {
            int best_tile = -1;
            int best_sc = -INF_DIST;
            for (int t = 0; t < st.num_teams && t < (int)o.bases.size(); ++t) {
                if (t == o.me || !o.alive[t] || !valid(o.bases[t])) continue;
                int p = o.bases[t];
                int age_unseen = o.round - st.last_seen_tile[p];
                int sc = age_unseen * 3 - distance(u->pos, p);
                if (sc > best_sc) { best_sc = sc; best_tile = p; }
            }
            for (const auto& s : o.sites) {
                int age_unseen = o.round - st.last_seen_tile[s.pos];
                int sc = age_unseen * 4 - distance(u->pos, s.pos);
                if (s.owner != o.me && o.round > 30) sc += 30;
                if (sc > best_sc) { best_sc = sc; best_tile = s.pos; }
            }
            for (const auto& ko : st.ores) {
                int age_unseen = o.round - st.last_seen_tile[ko.pos];
                int sc = age_unseen * 2 - distance(u->pos, ko.pos);
                if (sc > best_sc) { best_sc = sc; best_tile = ko.pos; }
            }
            unit_goal[i] = valid(best_tile) ? best_tile : primary_shrine;
            continue;
        }

        if (u->kind == Medic) {
            int best_f = -1;
            int worst_hp = 0;
            int best_d = INF_DIST;
            for (int j = 0; j < num_my; ++j) {
                if (i == j || !is_bio(my_units[j]->kind)) continue;
                int mhp = unit_max_hp(my_units[j]->kind, o.mask);
                int missing = mhp - my_units[j]->hp;
                int d = distance(u->pos, my_units[j]->pos);
                if (missing > 0 && (missing > worst_hp || (missing == worst_hp && d < best_d))) {
                    worst_hp = missing;
                    best_d = d;
                    best_f = my_units[j]->pos;
                }
            }
            unit_goal[i] = valid(best_f) ? best_f : (valid(army_center) ? army_center : primary_shrine);
            continue;
        }

        if (u->kind == Ballista || u->kind == Trebuchet) {
            if (valid(home_threat_pos) && min_my_base_dist(home_threat_pos, st) <= 12) {
                unit_goal[i] = home_threat_pos;
            } else if (we_are_strong && valid(best_siege_target_pos)) {
                unit_goal[i] = best_siege_target_pos;
            } else {
                unit_goal[i] = valid(army_center) ? army_center : contest_shrine_pos;
            }
            continue;
        }

        // Home defense scaled proportionally to threat!
        if (valid(home_threat_pos) &&
            (home_enemy_power >= 180 || (home_enemy_power >= 80 && combat_idx % 2 == 0) || (combat_idx % 4 == 0))) {
            unit_goal[i] = home_threat_pos;
            is_garrison[i] = true;
            ++combat_idx;
            continue;
        }

        // If our army was depleted mid/late game, regroup under Castle/Base until >= 6 units before marching out!
        if (o.round >= 140 && army_cnt < 6 && max_team_visible_power >= std::max(320, my_combat_power * 15 / 10)) {
            unit_goal[i] = rally_anchor;
            is_garrison[i] = true;
            ++combat_idx;
            continue;
        }

        // Check local balance before engaging nearby enemy (never bounce off shrines over tiny margins!)
        int lf = 0, le = 0;
        local_power_balance(u->pos, lf, le);
        bool near_own_fort = min_my_base_dist(u->pos, st) <= 8 ||
                             (valid(friendly_castle_pos) && distance(u->pos, friendly_castle_pos) <= 6);
        int retreat_ratio = (ctx.shrine_counts[o.me] == 0 && o.round >= 80) ? 21 : 17;
        if (!near_own_fort && le > 0 && lf * retreat_ratio < le * 10) {
            unit_goal[i] = (valid(army_center) && distance(army_center, u->pos) > 4) ? army_center : rally_anchor;
            ++combat_idx;
            continue;
        }

        // Knights & Riders dive exposed enemy Ballistas/Trebuchets!
        if (u->kind == Knight || u->kind == Rider) {
            int siege_dive_pos = -1;
            int best_sd = 15;
            for (const Unit* eu : enemy_units) {
                if (eu->kind != Ballista && eu->kind != Trebuchet) continue;
                if (!we_are_strong && enemy_fort_dmg_map[eu->pos] > 40) continue;
                int d = distance(u->pos, eu->pos);
                if (d < best_sd) {
                    best_sd = d;
                    siege_dive_pos = eu->pos;
                }
            }
            if (valid(siege_dive_pos)) {
                unit_goal[i] = siege_dive_pos;
                ++combat_idx;
                continue;
            }
        }

        // Nearest visible enemy unit within 9 hexes that isn't baiting us inside enemy Castle/Tower!
        int near_e_pos = -1;
        int near_e_dist = 10;
        for (const Unit* eu : enemy_units) {
            if (!we_are_strong && enemy_fort_dmg_map[eu->pos] > 0) continue;
            int d = distance(u->pos, eu->pos);
            if (d < near_e_dist) {
                near_e_dist = d;
                near_e_pos = eu->pos;
            }
        }
        if (valid(near_e_pos)) {
            unit_goal[i] = near_e_pos;
        } else if (we_are_strong && valid(ctx.primary_attack_goal) &&
                   (ctx.shrine_counts[o.me] >= ctx.max_enemy_shrines || o.round < 440)) {
            if (!siege_positions.empty() && combat_idx % 3 == 1) {
                unit_goal[i] = siege_positions[combat_idx % siege_positions.size()];
            } else if (st.is_ffa && valid(held_shrine_pos) && combat_idx % 5 == 0) {
                unit_goal[i] = held_shrine_pos;
            } else {
                unit_goal[i] = valid(best_siege_target_pos) ? best_siege_target_pos : ctx.primary_attack_goal;
            }
        } else if (valid(exposed_enemy_collector) && (u->kind == Rider || u->kind == Knight) && combat_idx % 4 == 0) {
            unit_goal[i] = exposed_enemy_collector;
        } else {
            // Cohesive shrine control!
            if (valid(held_shrine_pos) && held_shrine_threatened && (combat_idx % 2 == 0 || army_cnt < 12)) {
                unit_goal[i] = held_shrine_pos;
            } else if (valid(held_shrine_pos) && st.is_ffa && combat_idx % 4 == 0) {
                unit_goal[i] = held_shrine_pos;
            } else {
                unit_goal[i] = contest_shrine_pos;
            }
        }
        ++combat_idx;
    }

    // Speed sync: prevent Knights & Riders from sprinting far ahead of Shield/Spear/Medic/Siege core and dying solo!
    std::vector<int> eu_dmg_taken(enemy_units.size(), 0);
    std::vector<int> eb_dmg_taken(enemy_bldgs.size(), 0);
    std::vector<bool> unit_acted(num_my, false);
    std::vector<bool> unit_moved(num_my, false);
    std::array<int, MAP_N> reserved_dest;
    reserved_dest.fill(-1);

    auto pick_target_from_list = [&](const Unit* u, int from_pos, bool mobile_phase,
                                     const std::vector<int>& eu_indices, const std::vector<int>& eb_indices,
                                     int& out_target_id, bool& out_is_unit, int& out_idx, int& out_score) {
        out_target_id = -1;
        out_is_unit = false;
        out_idx = -1;
        out_score = -INF_DIST;
        int rng = unit_range(u->kind, o.mask);
        int min_rng = (u->kind == Trebuchet) ? 4 : 1;
        bool need_los = (u->kind == Archer || u->kind == Rider || u->kind == Gunner || u->kind == Ballista);
        if (u->kind == Medic || (u->kind == Scout && rng == 0)) return;

        for (int ei : eu_indices) {
            const Unit* eu = enemy_units[ei];
            int d = distance(from_pos, eu->pos);
            if (d < min_rng || d > rng) continue;
            if (need_los && !has_direct_los(from_pos, eu->pos, o, st)) continue;
            int rem_hp = eu->hp - eu_dmg_taken[ei];
            if (rem_hp <= 0) continue;

            int dmg = estimate_unit_dmg(u->kind, eu->kind, o.mask, o.tiles[eu->pos]);
            if (o.tiles[from_pos] == '^' && o.tiles[eu->pos] != '^') dmg = (dmg * 5) / 4;
            int sc = unit_value(eu->kind) * 4;
            if (eu->kind == Trebuchet || eu->kind == Ballista) sc += ((u->kind == Knight || u->kind == Rider) ? 380 : 220);
            else if (eu->kind == Medic || eu->kind == Gunner) sc += 200;
            if (counterDamage(u->kind, eu->kind, 100) > 100) sc += 150;
            if (dmg >= rem_hp) sc += 380;
            sc += std::max(0, 180 - rem_hp);
            if (u->kind == Sapper || u->kind == Trebuchet) sc -= 220;
            if (mobile_phase && u->kind == Knight && eu->kind == Spear) sc -= 60;

            if (sc > out_score) {
                out_score = sc;
                out_target_id = eu->id;
                out_is_unit = true;
                out_idx = ei;
            }
        }

        for (int bi : eb_indices) {
            const Building* eb = enemy_bldgs[bi];
            int d = distance(from_pos, eb->pos) - radius(eb->kind);
            if (d < min_rng || d > rng) continue;
            if (need_los && !has_direct_los(from_pos, eb->pos, o, st)) continue;
            int rem_hp = eb->hp - eb_dmg_taken[bi];
            if (rem_hp <= 0) continue;

            int dmg = estimate_building_dmg(u->kind, o.mask);
            int sc = 110;
            if (eb->kind == Cannon) sc += 240;
            else if (eb->kind == Castle) sc += 220;
            else if (eb->kind == Base) sc += 200;
            else if (eb->kind == Tower) sc += 180;
            else if (eb->kind == Collector) sc += 150;
            if (u->kind == Sapper || u->kind == Ballista || u->kind == Trebuchet) sc += 380;
            if (dmg >= rem_hp) sc += 320;
            sc += std::max(0, 220 - rem_hp / 5);

            if (sc > out_score) {
                out_score = sc;
                out_target_id = eb->id;
                out_is_unit = false;
                out_idx = bi;
            }
        }
    };

    std::vector<int> all_eu_idx(enemy_units.size());
    for (size_t i = 0; i < enemy_units.size(); ++i) all_eu_idx[i] = (int)i;
    std::vector<int> all_eb_idx(enemy_bldgs.size());
    for (size_t i = 0; i < enemy_bldgs.size(); ++i) all_eb_idx[i] = (int)i;

    // Phase 1: Main Attack, Heal, Siege Setup
    for (int i = 0; i < num_my; ++i) {
        const Unit* u = my_units[i];
        if ((int)c.orders.size() >= 505) break;

        if (u->kind == Medic) {
            bool heal_ready = false;
            for (const Unit* f : my_units) {
                if (f->id != u->id && is_bio(f->kind) && distance(u->pos, f->pos) <= 2 &&
                    f->hp < unit_max_hp(f->kind, o.mask)) {
                    heal_ready = true;
                    break;
                }
            }
            if (heal_ready) {
                unit_acted[i] = true;
                reserved_dest[u->pos] = u->id;
            }
            continue;
        }

        if (u->kind == Scout) continue;

        if (u->kind == Ballista || u->kind == Trebuchet) {
            int req_stat = (u->kind == Ballista) ? 1 : 2;
            int tid = -1, tidx = -1, tsc = -INF_DIST;
            bool is_u = false;
            pick_target_from_list(u, u->pos, false, all_eu_idx, all_eb_idx, tid, is_u, tidx, tsc);
            if (tid >= 0) {
                if (u->stationary >= req_stat && u->ready == 0) {
                    c.attack(u->id, tid);
                    if (is_u) eu_dmg_taken[tidx] += estimate_unit_dmg(u->kind, enemy_units[tidx]->kind, o.mask, o.tiles[enemy_units[tidx]->pos]);
                    else eb_dmg_taken[tidx] += estimate_building_dmg(u->kind, o.mask);
                } else {
                    c.hold(u->id);
                }
                unit_acted[i] = true;
                reserved_dest[u->pos] = u->id;
            }
            continue;
        }

        if (u->kind == Gunner && u->ready > 0) {
            bool enemy_close = false;
            for (const Unit* eu : enemy_units) {
                if (distance(u->pos, eu->pos) <= 2) { enemy_close = true; break; }
            }
            if (!enemy_close) {
                int tid = -1, tidx = -1, tsc = -INF_DIST;
                bool is_u = false;
                pick_target_from_list(u, u->pos, false, all_eu_idx, all_eb_idx, tid, is_u, tidx, tsc);
                if (tid >= 0) {
                    unit_acted[i] = true;
                    reserved_dest[u->pos] = u->id;
                }
            }
            continue;
        }

        if (u->kind == Rider) {
            bool melee_adjacent = false;
            for (const Unit* eu : enemy_units) {
                if (distance(u->pos, eu->pos) == 1 && ranges[eu->kind] == 1) {
                    melee_adjacent = true; break;
                }
            }
            if (melee_adjacent) continue;
        }

        int tid = -1, tidx = -1, tsc = -INF_DIST;
        bool is_u = false;
        pick_target_from_list(u, u->pos, false, all_eu_idx, all_eb_idx, tid, is_u, tidx, tsc);
        if (tid >= 0) {
            c.attack(u->id, tid);
            if (is_u) eu_dmg_taken[tidx] += estimate_unit_dmg(u->kind, enemy_units[tidx]->kind, o.mask, o.tiles[enemy_units[tidx]->pos]);
            else eb_dmg_taken[tidx] += estimate_building_dmg(u->kind, o.mask);
            unit_acted[i] = true;
            reserved_dest[u->pos] = u->id;
        }
    }

    // Speed sync: Knights/Riders well ahead of our Shield/Spear/Medic/Siege core wait briefly to arrive together!
    if (valid(slow_anchor)) {
        for (int i = 0; i < num_my; ++i) {
            if (unit_acted[i]) continue;
            const Unit* u = my_units[i];
            if ((u->kind != Knight && u->kind != Rider) || is_garrison[i] || !valid(unit_goal[i])) continue;
            if (unit_goal[i] == exposed_enemy_collector) continue;
            int min_ed = INF_DIST;
            for (const Unit* eu : enemy_units) min_ed = std::min(min_ed, distance(u->pos, eu->pos));
            if (min_ed <= 5) continue;
            int d_me = distance(u->pos, unit_goal[i]);
            int d_slow = distance(slow_anchor, unit_goal[i]);
            if (d_me + 3 < d_slow && distance(u->pos, slow_anchor) >= 6) {
                unit_acted[i] = true;
                reserved_dest[u->pos] = u->id;
            }
        }
    }

    // Phase 2: Multi-pass collision-free movement
    std::vector<int> move_indices;
    move_indices.reserve(num_my);
    for (int i = 0; i < num_my; ++i) {
        if (!unit_acted[i]) move_indices.push_back(i);
    }

    std::sort(move_indices.begin(), move_indices.end(), [&](int a, int b) {
        int da = valid(unit_goal[a]) ? distance(my_units[a]->pos, unit_goal[a]) : INF_DIST;
        int db = valid(unit_goal[b]) ? distance(my_units[b]->pos, unit_goal[b]) : INF_DIST;
        if (da != db) return da < db;
        return my_units[a]->id < my_units[b]->id;
    });

    std::array<int, MAP_N> seen_step2_stamp{};
    std::array<bool, MAP_N> reserved_step1{};
    reserved_step1.fill(false);
    int step2_stamp = 0;
    std::vector<int> local_eu;
    std::vector<int> local_eb;
    std::vector<int> local_wounded;

    for (int pass = 0; pass < 3; ++pass) {
        bool any_progress = false;
        for (int idx : move_indices) {
            if (unit_acted[idx] || unit_moved[idx]) continue;
            if ((int)c.orders.size() >= 505) break;
            if (o.round > 1 && o.elapsed_us() > 5000) break;

            const Unit* u = my_units[idx];
            int goal = unit_goal[idx];
            const std::array<int, MAP_N>* ff = nullptr;
            if (valid(goal) && (st.flow_cache.size() < 24 || std::any_of(st.flow_cache.begin(), st.flow_cache.end(),
                                                                          [&](const FlowField& f) { return f.goal == goal; }))) {
                ff = &get_flow_field(goal, st);
            }

            // Prefilter nearby enemies/buildings/wounded ONCE per moving unit!
            local_eu.clear();
            local_eb.clear();
            local_wounded.clear();
            int filter_r = (u->kind == Scout || u->kind == Trebuchet) ? 13 : 10;
            for (size_t ei = 0; ei < enemy_units.size(); ++ei) {
                if (distance(u->pos, enemy_units[ei]->pos) <= filter_r) local_eu.push_back((int)ei);
            }
            for (size_t bi = 0; bi < enemy_bldgs.size(); ++bi) {
                if (distance(u->pos, enemy_bldgs[bi]->pos) <= filter_r + 1) local_eb.push_back((int)bi);
            }
            if (u->kind == Medic) {
                for (int j = 0; j < num_my; ++j) {
                    if (j != idx && is_bio(my_units[j]->kind) && distance(u->pos, my_units[j]->pos) <= 4 &&
                        my_units[j]->hp < unit_max_hp(my_units[j]->kind, o.mask)) {
                        local_wounded.push_back(j);
                    }
                }
            }

            auto dist_to_goal = [&](int p) -> int {
                if (!valid(goal)) return 0;
                if (ff && (*ff)[p] < INF_DIST) return (*ff)[p];
                return distance(p, goal) * 2;
            };

            auto is_tile_free_for_entry = [&](int p) -> bool {
                if (!valid(p) || st.dynamic_blocked[p] || ctx.enemy_occ[p]) return false;
                if (reserved_dest[p] != -1) return false;
                int occ = ctx.friendly_occ[p];
                if (occ >= 0 && !unit_moved[occ]) return false;
                return true;
            };

            struct MoveCand {
                int p1 = -1;
                int p2 = -1;
                int dest = -1;
                int steps = 0;
                int score = -INF_DIST;
                int mob_tid = -1;
                bool mob_is_u = false;
                int mob_tidx = -1;
            };

            bool near_home_ore_zone = min_my_base_dist(u->pos, st) <= 11;

            auto eval_pos_score = [&](int p, int steps, int& mob_tid, bool& mob_is_u, int& mob_tidx) -> int {
                int dgoal = dist_to_goal(p);
                int sc = -dgoal * 100;
                if (o.tiles[p] == '^') sc += 20;
                if (o.tiles[p] == '~') sc -= 28;
                if (o.tiles[p] == 'T' && (u->kind == Archer || u->kind == Rider || u->kind == Gunner || u->kind == Medic)) sc += 16;

                if (dgoal <= 8 && u->kind != Scout) {
                    int adj_friends = 0;
                    for (int nb : neighbors(p)) {
                        if (ctx.friendly_occ[nb] >= 0 || reserved_dest[nb] != -1) ++adj_friends;
                    }
                    sc -= adj_friends * 6;
                }

                if (near_home_ore_zone) {
                    for (int nb : neighbors(p)) {
                        int oi = st.ore_index[nb];
                        if (oi >= 0 && st.ores[oi].owner < 0 && st.ores[oi].left != 0) {
                            sc -= 28;
                            break;
                        }
                    }
                }

                if (u->kind == Scout) {
                    for (int ei : local_eu) {
                        const Unit* eu = enemy_units[ei];
                        int d = distance(p, eu->pos);
                        int erng = ranges[eu->kind] + (fast(eu->kind) ? 2 : 1);
                        if (d <= erng) sc -= 380;
                    }
                    for (int bi : local_eb) {
                        const Building* eb = enemy_bldgs[bi];
                        if (eb->left == 0 && (eb->kind == Tower || eb->kind == Castle || eb->kind == Cannon)) {
                            if (distance(p, eb->pos) <= unit_range(eb->kind, 0) + 1) sc -= 420;
                        }
                    }
                    sc += (o.round - st.last_seen_tile[p]) / 4;
                    return sc;
                }

                if (u->kind == Medic) {
                    for (int ei : local_eu) {
                        int d = distance(p, enemy_units[ei]->pos);
                        if (d <= 2) sc -= 320;
                        else if (d <= 4) sc -= 90;
                    }
                    for (int j : local_wounded) {
                        if (distance(p, my_units[j]->pos) <= 2) sc += 220;
                    }
                    return sc;
                }

                if (u->kind == Trebuchet) {
                    for (int ei : local_eu) {
                        if (distance(p, enemy_units[ei]->pos) < 4) sc -= 450;
                    }
                    for (int bi : local_eb) {
                        const Building* eb = enemy_bldgs[bi];
                        int d = distance(p, eb->pos) - radius(eb->kind);
                        if (d >= 6 && d <= 9) sc += 280;
                        else if (d == 5 || d == 4) sc += 160;
                        else if (d < 4) sc -= 350;
                    }
                    return sc;
                }

                if (u->kind == Ballista) {
                    for (int ei : local_eu) {
                        const Unit* eu = enemy_units[ei];
                        int d = distance(p, eu->pos);
                        if (d <= 2) sc -= 260;
                        else if (d >= 4 && d <= 6 && has_direct_los(p, eu->pos, o, st)) sc += 140;
                    }
                    for (int bi : local_eb) {
                        const Building* eb = enemy_bldgs[bi];
                        int d = distance(p, eb->pos) - radius(eb->kind);
                        if (d >= 5 && d <= 6 && has_direct_los(p, eb->pos, o, st)) sc += 280;
                    }
                    return sc;
                }

                if (!we_are_strong || (!siege_positions.empty() && u->kind != Sapper)) {
                    int fdmg = enemy_fort_dmg_map[p];
                    if (fdmg > 0) {
                        bool enemy_or_weak = false;
                        if (we_are_strong) {
                            for (int ei : local_eu) {
                                if (distance(p, enemy_units[ei]->pos) <= 2) { enemy_or_weak = true; break; }
                            }
                            if (!enemy_or_weak) {
                                for (int bi : local_eb) {
                                    const Building* eb = enemy_bldgs[bi];
                                    if (distance(p, eb->pos) <= 3 && eb->hp <= 400) { enemy_or_weak = true; break; }
                                }
                            }
                        }
                        if (!enemy_or_weak) sc -= fdmg * (we_are_strong ? 4 : 9);
                    }
                }

                if ((u->kind == Archer || u->kind == Gunner || u->kind == Rider) && !local_eu.empty()) {
                    int my_r = unit_range(u->kind, o.mask);
                    for (int ei : local_eu) {
                        const Unit* eu = enemy_units[ei];
                        int d = distance(p, eu->pos);
                        if (ranges[eu->kind] == 1 && d <= 1) sc -= 150;
                        else if (d >= 2 && d <= my_r && has_direct_los(p, eu->pos, o, st)) sc += 45;
                    }
                }

                if (u->kind == Knight && !local_eu.empty()) {
                    for (int ei : local_eu) {
                        const Unit* eu = enemy_units[ei];
                        if (eu->kind == Spear && distance(p, eu->pos) == 1) sc -= 35;
                    }
                }

                mob_tid = -1;
                if (steps > 0 && (!local_eu.empty() || !local_eb.empty())) {
                    bool can_mob = (u->kind == Knight && !st.stopping_tile[p] && !st.own_completed_wall[p]) ||
                                   (u->kind == Rider && steps == 1);
                    if (can_mob) {
                        int msc = -INF_DIST;
                        pick_target_from_list(u, p, true, local_eu, local_eb, mob_tid, mob_is_u, mob_tidx, msc);
                        if (mob_tid >= 0) sc += 270 + msc / 4;
                    }
                }
                return sc;
            };

            int dummy_tid = -1, dummy_tidx = -1;
            bool dummy_is_u = false;
            int stay_score = eval_pos_score(u->pos, 0, dummy_tid, dummy_is_u, dummy_tidx);

            MoveCand best;
            best.score = stay_score;

            ++step2_stamp;
            for (int p1 : neighbors(u->pos)) {
                if (!is_tile_free_for_entry(p1) || reserved_step1[p1]) continue;
                int tid = -1, tidx = -1;
                bool is_u = false;
                int sc1 = eval_pos_score(p1, 1, tid, is_u, tidx);
                if (sc1 > best.score) {
                    best = {p1, -1, p1, 1, sc1, tid, is_u, tidx};
                }
                if (fast(u->kind) && !st.stopping_tile[p1] && !st.own_completed_wall[p1]) {
                    for (int p2 : neighbors(p1)) {
                        if (p2 == u->pos || seen_step2_stamp[p2] == step2_stamp) continue;
                        if (!is_tile_free_for_entry(p2)) continue;
                        seen_step2_stamp[p2] = step2_stamp;
                        int tid2 = -1, tidx2 = -1;
                        bool is_u2 = false;
                        int sc2 = eval_pos_score(p2, 2, tid2, is_u2, tidx2);
                        if (sc2 > best.score) {
                            best = {p1, p2, p2, 2, sc2, tid2, is_u2, tidx2};
                        }
                    }
                }
            }

            if (best.steps > 0 && valid(best.dest)) {
                if (best.mob_tid >= 0 && (int)c.orders.size() + 2 <= 512) {
                    c.step_attack(u->id, best.p1, best.mob_tid, best.p2);
                    if (best.mob_is_u && best.mob_tidx >= 0) {
                        eu_dmg_taken[best.mob_tidx] += estimate_unit_dmg(u->kind, enemy_units[best.mob_tidx]->kind, o.mask, o.tiles[enemy_units[best.mob_tidx]->pos]);
                    } else if (!best.mob_is_u && best.mob_tidx >= 0) {
                        eb_dmg_taken[best.mob_tidx] += estimate_building_dmg(u->kind, o.mask);
                    }
                } else {
                    c.step(u->id, best.p1, best.p2);
                }
                unit_moved[idx] = true;
                unit_acted[idx] = true;
                reserved_step1[best.p1] = true;
                reserved_dest[best.dest] = u->id;
                any_progress = true;
            } else if (pass == 2) {
                reserved_dest[u->pos] = u->id;
            }
        }
        if (!any_progress && pass < 2) {
            for (int idx : move_indices) {
                if (!unit_acted[idx] && !unit_moved[idx]) reserved_dest[my_units[idx]->pos] = my_units[idx]->id;
            }
            break;
        }
    }
}

} // namespace bot

void act(const arena::Obs& o, arena::Commands& c) {
    auto& st = bot::state();
    if (!st.initialized || o.round <= 1) {
        st.reset(o);
    }
    bot::update_knowledge(o, st);

    int avail_money = o.money;
    std::vector<bot::PlannedBuild> planned;

    bot::run_macro(o, st, c, avail_money, planned);
    for (size_t oi = 0; oi < c.orders.size(); ++oi) {
        if (c.orders[oi].op == 4) {
            st.last_build_orders.push_back({(int)oi, c.orders[oi].b});
        }
    }
    for (const auto& pb : planned) {
        if (arena::valid(pb.pos)) st.dynamic_blocked[pb.pos] = true;
        if (arena::radius(pb.kind) > 0) {
            for (int nb : arena::neighbors(pb.pos)) st.dynamic_blocked[nb] = true;
        }
    }
    bot::run_building_targeting(o, st, c);
    bot::run_combat_and_movement(o, st, c);

    std::string note = "R" + std::to_string(o.round) +
                       " A" + std::to_string(o.age) +
                       " $" + std::to_string(o.money) +
                       "(+" + std::to_string(o.income) + ")" +
                       " P" + std::to_string(o.pop) + "/" + std::to_string(o.cap) +
                       " O" + std::to_string(c.orders.size()) +
                       " us" + std::to_string(o.elapsed_us());
    if (!o.issues.empty()) {
        note += " iss" + std::to_string(o.issues.size()) + ":" + std::to_string((int)o.issues[0].reason);
    }
    c.think(note);
}
