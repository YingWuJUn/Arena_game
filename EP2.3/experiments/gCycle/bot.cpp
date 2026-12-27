#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <queue>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr int N = 2500;

int own_base_pos(const arena::Obs& o) {
    if (o.me >= 0 && o.me < (int)o.bases.size() && o.bases[o.me] >= 0) return o.bases[o.me];
    for (const auto& b : o.buildings) if (b.team == o.me && b.kind == arena::Base) return b.pos;
    return -1;
}

bool is_army(int k) { return k >= arena::Spear && k <= arena::Trebuchet; }
bool is_melee(int k) {
    return k == arena::Spear || k == arena::Shield || k == arena::Knight || k == arena::Sapper;
}
bool is_medic(int k) { return k == arena::Medic; }

int powder_bonus_range(int k, int mask) {
    if (!(mask & (1 << arena::Powder))) return 0;
    if (k == arena::Archer || k == arena::Rider || k == arena::Gunner ||
        k == arena::Tower || k == arena::Castle) return 1;
    return 0;
}
int unit_range(int k, int mask) {
    return arena::ranges[k] + powder_bonus_range(k, mask);
}
int building_radius(int k) { return arena::radius(k); }

int count_kind(const arena::Obs& o, int kind, bool need_done) {
    int n = 0;
    for (const auto& b : o.buildings)
        if (b.team == o.me && b.kind == kind && (!need_done || (b.left == 0 && b.hp > 0))) n++;
    return n;
}

int count_own_army(const arena::Obs& o) {
    int n = 0;
    for (const auto& u : o.units)
        if (u.team == o.me && u.hp > 0 && is_army(u.kind)) n++;
    return n;
}

int count_own_kind(const arena::Obs& o, int kind) {
    int n = 0;
    for (const auto& u : o.units)
        if (u.team == o.me && u.hp > 0 && u.kind == kind) n++;
    return n;
}

int count_enemy_kind(const arena::Obs& o, int kind) {
    int n = 0;
    for (const auto& u : o.units)
        if (u.team != o.me && u.hp > 0 && u.kind == kind) n++;
    return n;
}

bool cell_ok_for_build(const arena::Obs& o, int kind, int p, int ore) {
    if (!arena::valid(p)) return false;
    if (!o.can_build(kind, p, ore)) return false;
    int r = arena::radius(kind);
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (o.alive[i] && arena::distance(p, o.bases[i]) <= 1 + r) return false;
    }
    for (const auto& u : o.units) {
        if (arena::distance(p, u.pos) <= r) return false;
    }
    return true;
}

int find_site_near(const arena::Obs& o, int kind, int anchor, int max_dist = 40) {
    int best = -1;
    int best_score = 1000000;
    for (int p = 0; p < N; ++p) {
        if (!cell_ok_for_build(o, kind, p, -1)) continue;
        int d = anchor >= 0 ? arena::distance(p, anchor) : 0;
        if (d > max_dist) continue;
        int score = d * 10 + (p % 50) + (p / 50) * 3;
        for (const auto& m : o.ores) {
            if (m.left == 0) continue;
            if (arena::distance(p, m.pos) <= 2) score += 25;
        }
        if (score < best_score) { best_score = score; best = p; }
    }
    return best;
}

int find_collector_site(const arena::Obs& o, int base, int& out_ore) {
    int best_pos = -1;
    int best_ore = -1;
    int best_score = 1000000;
    int col = count_kind(o, arena::Collector, false);
    for (const auto& m : o.ores) {
        if (m.left == 0) continue;
        bool free_known = (m.owner == -1);
        bool unknown_near = (m.owner == -2 && col < 3);
        if (!free_known && !unknown_near) continue;
        if (base >= 0 && arena::distance(m.pos, base) > 26) continue;
        for (int nb : arena::neighbors(m.pos)) {
            if (!cell_ok_for_build(o, arena::Collector, nb, m.pos)) continue;
            int d = base >= 0 ? arena::distance(nb, base) : 0;
            int score = d * 14 + (m.left > 0 && m.left < 400 ? 8 : 0);
            if (!free_known) score += 15;
            if (score < best_score) {
                best_score = score;
                best_pos = nb;
                best_ore = m.pos;
            }
        }
    }
    out_ore = best_ore;
    return best_pos;
}

int target_collectors(const arena::Obs& o) {
    if (o.round < 28) return 3;
    if (o.round < 70) return 4;
    if (o.round < 150) return 5;
    return 6;
}

int target_barracks(const arena::Obs& o) {
    if (o.age <= 1) return 2;
    if (o.age == 2) return 3;
    return 7;
}

int desired_tech(const arena::Obs& o) {
    if (!(o.mask & (1 << arena::Powder))) return arena::Powder;
    if (!(o.mask & (1 << arena::Veterans))) return arena::Veterans;
    if (!(o.mask & (1 << arena::Mining))) return arena::Mining;
    return -1;
}

int max_base_hp(const arena::Obs& o) {
    if (o.age <= 1) return 1800;
    if (o.age == 2) return 2400;
    return 3200;
}

int desired_pop(const arena::Obs& o) {
    if (o.age <= 1) return 10;
    if (o.age == 2) return 28;
    return 70;
}

// How much cash we try to keep for the next strategic improvement.
int strategic_reserve(const arena::Obs& o, int base, int col, int bar, int cas_done, int aca_done, int pop_now) {
    if (base < 0) return 0;
    if (bar < 1 || col < 2) return 0;
    if (o.age == 1) {
        if (o.upgrade == 0 && pop_now >= 6) return 280;
        return 0;
    }
    if (o.age == 2) {
        if (cas_done < 1) return pop_now >= 10 ? 260 : 0;
        if (o.upgrade == 0) return pop_now >= 16 ? 520 : 0;
        return 0;
    }
    if (o.age >= 3) {
        if (aca_done < 1) return pop_now >= 18 ? 220 : 0;
        int t = desired_tech(o);
        if (o.research < 0 && t >= 0) {
            if (t == arena::Mining && pop_now < 24) return 0;
            return arena::tech_price(t);
        }
        return 0;
    }
    return 0;
}

int choose_train_kind(const arena::Obs& o, int army, int cycle, bool ready) {
    int medics = count_own_kind(o, arena::Medic);
    int sappers = count_own_kind(o, arena::Sapper);
    int e_arch = count_enemy_kind(o, arena::Archer) + count_enemy_kind(o, arena::Rider) +
                 count_enemy_kind(o, arena::Gunner) + count_enemy_kind(o, arena::Ballista) +
                 count_enemy_kind(o, arena::Trebuchet);
    int e_shield = count_enemy_kind(o, arena::Shield);
    int e_knight = count_enemy_kind(o, arena::Knight);
    int e_melee = count_enemy_kind(o, arena::Spear) + e_shield + e_knight + count_enemy_kind(o, arena::Sapper);
    bool heavy_knight = (e_knight >= 3 && e_knight * 2 >= e_arch);
    bool heavy_arch = (e_arch >= 4 && e_arch >= e_melee * 2 && !heavy_knight);

    if (ready && army >= 7 && medics < std::min(4, (army + 5) / 8)) return arena::Medic;
    if (army >= 12 && sappers < (o.age >= 3 ? 2 : (o.age == 2 ? 2 : 1))) return arena::Sapper;

    if (o.age >= 3 && (o.mask & (1 << arena::Powder))) {
        static const int base[] = {arena::Shield, arena::Spear, arena::Gunner, arena::Knight,
                                   arena::Spear, arena::Shield, arena::Gunner, arena::Spear,
                                   arena::Knight, arena::Archer};
        int c = base[cycle % 10];
        if (heavy_knight && (c == arena::Shield || c == arena::Archer)) c = arena::Spear;
        else if (heavy_arch && (c == arena::Spear || c == arena::Archer)) c = arena::Shield;
        if (e_shield >= 5 && c == arena::Shield) c = arena::Gunner;
        if (e_shield >= 5 && c == arena::Spear) c = arena::Gunner;
        if (e_knight >= 2 && c == arena::Archer) c = arena::Spear;
        return c;
    }
    if (o.age == 2) {
        static const int base[] = {arena::Shield, arena::Spear, arena::Knight, arena::Shield,
                                   arena::Spear, arena::Archer, arena::Knight, arena::Spear,
                                   arena::Shield, arena::Archer};
        int c = base[cycle % 10];
        if (heavy_knight && (c == arena::Shield || c == arena::Archer)) c = arena::Spear;
        else if (heavy_arch && (c == arena::Spear || c == arena::Archer)) c = arena::Shield;
        if (e_shield >= 5 && c == arena::Spear) c = arena::Knight;
        if (e_knight >= 2 && c == arena::Archer) c = arena::Spear;
        return c;
    }
    static const int early[] = {arena::Shield, arena::Spear, arena::Archer, arena::Shield,
                                arena::Spear, arena::Archer, arena::Scout, arena::Shield};
    int c = early[cycle % 8];
    if (heavy_knight && (c == arena::Shield || c == arena::Archer)) c = arena::Spear;
    else if (heavy_arch && (c == arena::Spear || c == arena::Archer)) c = arena::Shield;
    if (e_knight >= 2 && c == arena::Archer) c = arena::Spear;
    return c;
}

int cheapest_fallback(const arena::Obs& o, int wanted, int affordable) {
    if (arena::prices[wanted] <= affordable) return wanted;
    int candidates[4] = {arena::Archer, arena::Shield, arena::Spear, arena::Archer};
    if (o.age >= 2) candidates[3] = arena::Knight;
    for (int k : candidates) {
        if (o.unlocked(k) && arena::prices[k] <= affordable) return k;
    }
    return -1;
}

} // namespace

namespace {

struct BfsData {
    std::array<int16_t, N> dist;
    std::array<int16_t, N> next;
};

void build_bfs(const std::array<uint8_t, N>& walk, int goal, int goal_radius, BfsData& b) {
    b.dist.fill(-1);
    b.next.fill(-1);
    if (!arena::valid(goal)) return;
    std::array<int, N> q{};
    int head = 0, tail = 0;
    if (walk[goal]) {
        b.dist[goal] = 0;
        q[tail++] = goal;
    } else {
        int lim = goal_radius + 1;
        int seed_count = 0;
        for (; lim <= goal_radius + 20 && seed_count == 0; ++lim) {
            for (int p = 0; p < N; ++p) {
                if (!walk[p]) continue;
                if (arena::distance(p, goal) <= lim) {
                    b.dist[p] = 1;
                    q[tail++] = p;
                    seed_count++;
                }
            }
        }
        if (seed_count == 0) return;
    }
    while (head < tail) {
        int cur = q[head++];
        int cd = b.dist[cur];
        if (cd > 100) continue;
        for (int nb : arena::neighbors(cur)) {
            if (b.dist[nb] >= 0 || !walk[nb]) continue;
            b.dist[nb] = (int16_t)(cd + 1);
            b.next[nb] = (int16_t)cur;
            q[tail++] = nb;
        }
    }
}

int path_next(const std::array<uint8_t, N>& walk, const BfsData& b, int from) {
    if (!arena::valid(from)) return -1;
    if (b.dist[from] < 0) return -1;
    if (b.dist[from] <= 1) return from;
    int nx = b.next[from];
    if (nx < 0 || nx == from || !walk[nx]) return -1;
    return nx;
}

int site_anchor_for(const arena::Site& s, int from) {
    int a = s.pos;
    if (s.second >= 0 && arena::distance(s.second, from) < arena::distance(s.pos, from)) a = s.second;
    return a;
}

bool in_site_radius(const arena::Site& s, int p) {
    if (arena::distance(p, s.pos) <= 2) return true;
    if (s.second >= 0 && arena::distance(p, s.second) <= 2) return true;
    return false;
}

int dist_to_site(const arena::Site& s, int p) {
    int d = arena::distance(p, s.pos);
    if (s.second >= 0) d = std::min(d, arena::distance(p, s.second));
    return d;
}

int g_focus_id = -1;

int counter_priority(int atk, int vic) {
    switch (atk) {
        case arena::Knight:
            if (vic == arena::Spear || vic == arena::Scout) return 55;
            if (vic == arena::Shield || vic == arena::Archer || vic == arena::Medic ||
                vic == arena::Ballista || vic == arena::Rider || vic == arena::Gunner ||
                vic == arena::Trebuchet) return -70;
            return -15;
        case arena::Shield:
            if (vic == arena::Archer || vic == arena::Rider) return -70;
            if (vic == arena::Knight) return 55;
            if (vic == arena::Gunner) return 35;
            return -10;
        case arena::Spear:
            if (vic == arena::Knight || vic == arena::Rider || vic == arena::Scout) return -85;
            if (vic == arena::Archer || vic == arena::Gunner) return 40;
            return 0;
        case arena::Archer:
            if (vic == arena::Spear || vic == arena::Sapper) return -65;
            if (vic == arena::Knight) return 30;
            if (vic == arena::Shield) return 18;
            return 0;
        case arena::Gunner:
            if (vic == arena::Spear || vic == arena::Sapper) return -80;
            if (vic == arena::Shield) return -75;
            if (vic == arena::Knight) return 45;
            return 0;
        case arena::Rider:
            if (vic == arena::Spear || vic == arena::Sapper) return -75;
            if (vic == arena::Knight) return 35;
            if (vic == arena::Archer || vic == arena::Gunner || vic == arena::Medic ||
                vic == arena::Ballista || vic == arena::Trebuchet) return -25;
            return 0;
        case arena::Ballista:
        case arena::Trebuchet:
            if (vic == arena::Spear || vic == arena::Sapper) return -50;
            if (vic == arena::Knight) return 65;
            return 15;
        case arena::Sapper:
            return 60;
        case arena::Scout:
            return 40;
        default:
            return 0;
    }
}

int pick_enemy_target(const arena::Obs& o, const arena::Unit& u, int base,
                      int objective_pos, const arena::Site* role_site, bool base_threat,
                      const std::vector<const arena::Unit*>& enemies) {
    if (u.kind == arena::Medic || u.kind == arena::Scout) return -1;
    int aggro = 9;
    if (u.kind == arena::Sapper) aggro = 2;
    else if (is_melee(u.kind)) aggro = 7;
    else aggro = unit_range(u.kind, o.mask) + 3;
    int best = -1;
    int best_score = 100000000;
    for (const auto* e : enemies) {
        if (!e || e->hp <= 0) continue;
        int d = arena::distance(u.pos, e->pos);
        int de = base >= 0 ? arena::distance(e->pos, base) : 99;
        int ds = role_site ? dist_to_site(*role_site, e->pos) : 99;
        bool rel = false;
        if (base_threat && role_site == nullptr && de <= 20) rel = true;
        if (role_site && ds <= 6) rel = true;
        if (d <= aggro) rel = true;
        if (objective_pos >= 0 && arena::distance(e->pos, objective_pos) <= 8 && d <= 20) rel = true;
        if (!rel) continue;
        if (u.kind == arena::Sapper && d > 1) continue;
        int score = d * 12 + counter_priority(u.kind, e->kind);
        if (base_threat && role_site == nullptr && de <= 20) score -= 95;
        if (role_site && ds <= 6) score -= 65;
        if (objective_pos >= 0 && arena::distance(e->pos, objective_pos) <= 8) score -= 35;
        if (e->id == g_focus_id) score -= (is_melee(u.kind) ? 18 : 60);
        if (e->hp <= 25) score -= 18;
        if (e->kind == arena::Medic) score -= 18;
        if (e->kind == arena::Trebuchet || e->kind == arena::Ballista) score -= 25;
        if (score < best_score) { best_score = score; best = e->id; }
    }
    return best;
}

struct UAction {
    int id = -1;
    int kind = -1;
    int attack = -1;
    int p1 = -1;
    int p2 = -1;
    int mobile_target = -1;
    int goal = -1;
    int fallback_attack = -1;
};

// Persistent assignment of a unit to a site garrison/capture role (1..3).
std::unordered_map<int, int> g_roles;
int g_last_round = -1;

} // namespace

namespace {
int g_train_cycle = 0;
int g_last_medic_round = -1000;
int g_last_sapper_round = -1000;
int g_scout_orders = 0;
int g_last_age = -1;
bool g_ready_age2 = false;
bool g_ready_castle = false;
int g_spend_credit = 0;
bool g_push = false;
bool g_mil_ready = false;
bool g_site_mode = false;
bool g_ffa_match = false;
bool g_start_age2 = false;
bool g_age1_ready = false;
int g_age2_start_round = 0;

int estimate_income(const arena::Obs& o) {
    int inc = 0;
    if (o.age <= 1) inc += 5;
    else if (o.age == 2) inc += 8;
    else inc += 12;
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.kind != arena::Collector || b.left != 0 || b.hp <= 0) continue;
        bool producing = true;
        if (b.ore >= 0) {
            for (const auto& m : o.ores) {
                if (m.pos == b.ore) {
                    if (m.left == 0) producing = false;
                    break;
                }
            }
        }
        if (!producing) continue;
        inc += 2;
        if (b.ore >= 0 && arena::valid(b.ore) && o.tiles[b.ore] == '*') inc += 1;
        if (o.mask & (1 << arena::Mining)) inc += 1;
    }
    for (const auto& s : o.sites) {
        if (s.owner == o.me) inc += (o.round >= 800 ? 4 : 2);
    }
    return std::max(0, inc);
}
}

void act(const arena::Obs& o, arena::Commands& c) {
    if (o.round <= 1 || o.round < g_last_round) {
        g_roles.clear();
        g_train_cycle = 0;
        g_last_medic_round = -1000;
        g_last_sapper_round = -1000;
        g_scout_orders = 0;
        g_last_age = -1;
        g_age1_ready = false;
        g_age2_start_round = 0;
        g_ready_age2 = false;
        g_ready_castle = false;
        g_spend_credit = 0;
        g_push = false;
        g_mil_ready = false;
        g_site_mode = false;
    }
    g_last_round = o.round;
    if (o.round <= 1) {
        g_ffa_match = (o.bases.size() >= 3 || o.alive.size() >= 3);
        g_start_age2 = (o.age >= 2);
    }
    if (g_last_age != o.age) {
        g_last_age = o.age;
        if (o.age == 2) g_age2_start_round = o.round;
    }

    int base = own_base_pos(o);
    int money = o.money;
    int col = count_kind(o, arena::Collector, false);
    int bar = count_kind(o, arena::Barracks, false);
    int cas_all = count_kind(o, arena::Castle, false);
    int cas_done = count_kind(o, arena::Castle, true);
    int aca_all = count_kind(o, arena::Academy, false);
    int aca_done = count_kind(o, arena::Academy, true);
    int pop_now = o.pop;
    bool issued_build = false;
    bool upgrade_active = (o.upgrade > 0);
    bool research_active = (o.research >= 0);

    auto build_now = [&](int kind, int pos, int ore) -> bool {
        if (issued_build || pos < 0 || money < arena::prices[kind]) return false;
        c.build(kind, pos, ore);
        money -= arena::prices[kind];
        issued_build = true;
        if (kind == arena::Collector) col++;
        else if (kind == arena::Barracks) bar++;
        else if (kind == arena::Castle) cas_all++;
        else if (kind == arena::Academy) aca_all++;
        return true;
    };

    // Critical opening: mining first, then a barracks, then more miners.
    if (base >= 0 && col == 0 && money >= arena::prices[arena::Collector] && !issued_build) {
        int ore = -1;
        int p = find_collector_site(o, base, ore);
        build_now(arena::Collector, p, ore);
    }
    if (base >= 0 && bar == 0 && money >= arena::prices[arena::Barracks] && !issued_build) {
        int p = find_site_near(o, arena::Barracks, base, 36);
        build_now(arena::Barracks, p, -1);
    }
    if (base >= 0 && col < 2 && money >= arena::prices[arena::Collector] && !issued_build) {
        int ore = -1;
        int p = find_collector_site(o, base, ore);
        build_now(arena::Collector, p, ore);
    }

    bool ffa = (o.bases.size() >= 3 || o.alive.size() >= 3);
    if (!ffa && o.age >= 2 && pop_now >= 26) g_mil_ready = true;
    if (!ffa && o.age >= 2) g_site_mode = true;
    if (!ffa && !g_start_age2 && o.age == 1 && (pop_now >= 8 || o.round >= 55)) {
        g_age1_ready = true;
    }
    bool allow_strategic = ffa || g_mil_ready || (g_push && pop_now < 8) ||
                           (o.age >= 2 && o.round >= 130);
    bool age1_ready = ffa || g_start_age2 || g_age1_ready;

    // Strategic age and technology races.
    if (o.age == 1 && !upgrade_active && age1_ready && bar >= 1 && col >= 2 && money >= 280) {
        c.upgrade();
        money -= 280;
        upgrade_active = true;
    }
    if (!issued_build && allow_strategic && o.age == 2 && cas_all == 0 &&
        money >= arena::prices[arena::Castle]) {
        int p = find_site_near(o, arena::Castle, base, 36);
        build_now(arena::Castle, p, -1);
    }
    if (allow_strategic && !upgrade_active && o.age == 2 && cas_done >= 1 && money >= 520) {
        c.upgrade();
        money -= 520;
        upgrade_active = true;
    }
    if (!issued_build && o.age >= 3 && aca_all == 0 && money >= arena::prices[arena::Academy]) {
        int p = find_site_near(o, arena::Academy, base, 36);
        build_now(arena::Academy, p, -1);
    }
    if (o.age >= 3 && aca_done >= 1 && !research_active) {
        int t = desired_tech(o);
        if (t >= 0 && o.can_research(t) && money >= arena::tech_price(t)) {
            c.research(t);
            money -= arena::tech_price(t);
            research_active = true;
        }
    }

    // Identify the next savings goal and current army comfort size.
    int goal_cost = 0, goal_S = 0;
    if (base >= 0 && bar >= 1 && col >= 2) {
        if (o.age == 1) {
            if (!upgrade_active && age1_ready && bar >= 1 && col >= 2) {
                goal_cost = 280; goal_S = ffa ? 10 : 10;
            }
        } else if (o.age == 2) {
            if (allow_strategic) {
                if (cas_all == 0) { goal_cost = 260; goal_S = ffa ? 16 : 12; }
                else if (cas_done >= 1 && !upgrade_active) { goal_cost = 520; goal_S = ffa ? 22 : 16; }
            }
        } else if (o.age >= 3) {
            if (aca_all == 0) { goal_cost = 220; goal_S = ffa ? 24 : 18; }
            else if (aca_done >= 1 && !research_active) {
                int t = desired_tech(o);
                if (t >= 0) { goal_cost = arena::tech_price(t); goal_S = ffa ? 30 : 22; }
            }
        }
    }
    bool saving = (goal_cost > 0);
    int avail = money;
    if (saving) {
        if (pop_now >= goal_S) {
            avail = 0;
            g_spend_credit = 0;
        } else {
            int inc = estimate_income(o);
            bool pressure = false;
            if (base >= 0) {
                for (const auto& u : o.units) {
                    if (u.team != o.me && u.hp > 0 && arena::distance(u.pos, base) <= 15) {
                        pressure = true;
                        break;
                    }
                }
            }
            int pct = (pop_now * 2 < goal_S) ? 70 : 40;
            if (pressure) pct = std::min(65, pct + 15);
            g_spend_credit += (inc * pct) / 100;
            if (g_spend_credit > 160) g_spend_credit = 160;
            avail = std::min(money, g_spend_credit);
        }
    } else {
        g_spend_credit = 0;
    }

    // In a duel, build finite infrastructure targets before spending the rest on troops.
    // In construction/research phases, build finite infrastructure before training.
    if (!saving && !issued_build) {
        int ct_pre = target_collectors(o);
        if (!ffa) {
            if (o.age <= 1) ct_pre = g_age1_ready ? std::min(ct_pre, 3) : 2;
            else if (o.age == 2 && pop_now < 18) ct_pre = std::min(ct_pre, 3);
        }
        if (col < ct_pre && money >= arena::prices[arena::Collector] + 25) {
            int ore = -1;
            int p = find_collector_site(o, base, ore);
            build_now(arena::Collector, p, ore);
        }
        int bt_pre;
        if (ffa) bt_pre = target_barracks(o);
        else bt_pre = (o.age <= 1 ? 2 : (o.age == 2 ? (pop_now < 18 ? 2 : 3) : 5));
        if (!issued_build && bar < bt_pre && money >= arena::prices[arena::Barracks] + 25) {
            int p = find_site_near(o, arena::Barracks, base, 60);
            build_now(arena::Barracks, p, -1);
        }
        int tt_pre;
        if (ffa) tt_pre = (o.age >= 3 ? 4 : (o.age == 2 ? 2 : 0));
        else tt_pre = (o.age >= 3 ? 3 : (o.age == 2 ? 2 : 0));
        int towers_pre = count_kind(o, arena::Tower, false);
        if (!issued_build && towers_pre < tt_pre && money >= arena::prices[arena::Tower] + 25) {
            int p = find_site_near(o, arena::Tower, base, 14);
            build_now(arena::Tower, p, -1);
        }
    }

    // Train from all completed barracks and castles, one new order per building per round.
    // Army production comes before discretionary construction so that banks are not
    // drained by extra buildings while the enemy is attacking.
    int pop_local = o.pop;
    int pop_target = desired_pop(o);
    if (!ffa && o.age == 1) pop_target = 12;
    if (!ffa && o.age == 2) pop_target = 45;
    if (!ffa && o.age >= 3) pop_target = 65;
    int budget = saving ? avail : money;
    int need_next = 0;
    struct Prod { const arena::Building* b; int q; };
    std::vector<Prod> prods;
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.left != 0 || b.hp <= 0) continue;
        if (b.kind != arena::Barracks && b.kind != arena::Castle) continue;
        prods.push_back({&b, std::max(0, b.queue)});
    }
    for (auto& prod : prods) {
        if (pop_local >= pop_target) break;
        if (prod.q >= 5) continue;
        int k;
        bool scout_order = false;
        int scout_quota = (ffa || g_start_age2) ? 3 : 1;
        if (o.age <= 2 && g_scout_orders < scout_quota && pop_local < 5) {
            k = arena::Scout;
            scout_order = true;
        } else if (o.age <= 2 && g_scout_orders < scout_quota + 3 &&
                   count_own_kind(o, arena::Scout) == 0 && o.round > 50) {
            k = arena::Scout;
            scout_order = true;
        } else {
            k = choose_train_kind(o, pop_local, g_train_cycle, o.round - g_last_medic_round >= 12);
        }
        if (!scout_order) {
            if (k == arena::Medic) {
                if (o.round - g_last_medic_round < 12) k = arena::Archer;
                else g_last_medic_round = o.round;
            }
            if (k == arena::Sapper) {
                if (o.round - g_last_sapper_round < 10) k = (o.age >= 2 ? arena::Knight : arena::Archer);
                else g_last_sapper_round = o.round;
            }
        }
        if (k < 0) continue;
        int w = arena::weight(k);
        if (pop_local + w > o.cap) break;
        int cost = arena::prices[k];
        if (cost > budget) { need_next = cost; break; }
        c.train(prod.b->id, k);
        money -= cost;
        budget -= cost;
        pop_local += w;
        prod.q++;
        if (k == arena::Scout) g_scout_orders++;
        g_train_cycle++;
    }
    if (saving) {
        g_spend_credit = std::max(0, budget);
    } else {
        g_spend_credit = 0;
        bool extra_ok = ffa || pop_now >= 18 || o.age >= 3;
        // Spend what is left after training on one extra structure.
        if (extra_ok && !issued_build && money - arena::prices[arena::Collector] >= need_next &&
            col < target_collectors(o)) {
            int ore = -1;
            int p = find_collector_site(o, base, ore);
            build_now(arena::Collector, p, ore);
        }
        int bt = target_barracks(o);
        if (!ffa) bt = (o.age <= 2 ? 3 : 5);
        if (extra_ok && !issued_build && money - arena::prices[arena::Barracks] >= need_next &&
            bar < bt) {
            int p = find_site_near(o, arena::Barracks, base, 60);
            build_now(arena::Barracks, p, -1);
        }
        if (extra_ok && !issued_build && o.age >= 3 && cas_all < 2 && bar >= 5 && pop_now >= 30 &&
            money - arena::prices[arena::Castle] >= need_next) {
            int p = find_site_near(o, arena::Castle, base, 42);
            build_now(arena::Castle, p, -1);
        }
        int tower_count = count_kind(o, arena::Tower, false);
        int tower_target = ffa ? (o.age >= 3 ? 4 : (o.age == 2 ? 2 : 0))
                               : (o.age >= 3 ? 4 : (o.age == 2 ? 3 : 0));
        if (extra_ok && !issued_build && tower_count < tower_target &&
            money - arena::prices[arena::Tower] >= need_next) {
            int p = find_site_near(o, arena::Tower, base, 14);
            build_now(arena::Tower, p, -1);
        }
    }

    // Gather visible forces.
    std::vector<const arena::Unit*> my_units;
    std::vector<const arena::Unit*> enemies;
    for (const auto& u : o.units) {
        if (u.hp <= 0) continue;
        if (u.team == o.me) my_units.push_back(&u);
        else enemies.push_back(&u);
    }
    std::vector<const arena::Building*> enemy_buildings;
    for (const auto& b : o.buildings) {
        if (b.team != o.me && b.hp > 0) enemy_buildings.push_back(&b);
    }

    g_focus_id = -1;
    {
        int fsc = 1000000000;
        for (const auto* e : enemies) {
            int dmin = 99;
            for (const auto* u : my_units) {
                int d = arena::distance(u->pos, e->pos);
                if (d < dmin) dmin = d;
            }
            if (dmin > 12) continue;
            int sc = e->hp * 2 + dmin * 5;
            if (e->kind == arena::Archer || e->kind == arena::Gunner || e->kind == arena::Medic ||
                e->kind == arena::Rider || e->kind == arena::Ballista || e->kind == arena::Trebuchet) {
                sc -= 35;
            }
            if (e->hp <= 30) sc -= 60;
            if (sc < fsc) { fsc = sc; g_focus_id = e->id; }
        }
    }

    int enemy_base = -1;
    if (base >= 0) {
        int bd = 100000000;
        for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
            if ((int)i == o.me || !o.alive[i]) continue;
            int d = arena::distance(base, o.bases[i]);
            if (d < bd) { bd = d; enemy_base = o.bases[i]; }
        }
    }

    int own_base_hp = max_base_hp(o);
    for (const auto& b : o.buildings) {
        if (b.team == o.me && b.kind == arena::Base && b.hp > 0) own_base_hp = b.hp;
    }
    bool base_threat = false;
    int raider_pos = -1;
    if (base >= 0) {
        int best_key = 100000000;
        for (const auto* e : enemies) {
            int d = arena::distance(e->pos, base);
            bool threatens = (d <= 14);
            if (!threatens) {
                for (const auto& b : o.buildings) {
                    if (b.team != o.me || b.hp <= 0 || b.kind == arena::Wall) continue;
                    int db = arena::distance(b.pos, base);
                    if (db > 14) continue;
                    if (arena::distance(e->pos, b.pos) <= 5 + arena::radius(b.kind)) {
                        threatens = true;
                        break;
                    }
                }
            }
            if (threatens) {
                base_threat = true;
                int key = d;
                if (key < best_key) { best_key = key; raider_pos = e->pos; }
            }
        }
    }

    int ns = (int)o.sites.size();
    if (ns > 3) ns = 3;
    std::array<int, 3> role_cnt{0, 0, 0};
    std::array<uint8_t, 3> enemy_near_site{0, 0, 0};

    std::vector<int> unit_role(my_units.size(), 0);
    for (size_t i = 0; i < my_units.size(); ++i) {
        auto it = g_roles.find(my_units[i]->id);
        if (it != g_roles.end()) {
            if (it->second >= 1 && it->second <= ns) {
                unit_role[i] = it->second;
                role_cnt[it->second - 1]++;
            } else if (it->second == 4 && !ffa) {
                unit_role[i] = 4;
            }
        }
    }
    for (int si = 0; si < ns; ++si) {
        for (const auto* e : enemies) {
            if (dist_to_site(o.sites[si], e->pos) <= 4) { enemy_near_site[si] = 1; break; }
        }
    }

    // All early scouts are assigned to sites; the main army stays concentrated.
    if (false && !ffa) {
        bool has_scout_eye = false;
        for (int r : unit_role) if (r == 4) has_scout_eye = true;
        if (!has_scout_eye) {
            for (size_t i = 0; i < my_units.size(); ++i) {
                if (my_units[i]->kind == arena::Scout && unit_role[i] == 0) {
                    unit_role[i] = 4;
                    g_roles[my_units[i]->id] = 4;
                    break;
                }
            }
        }
    }

    // In a duel, let a roaming scout move on to the next unclaimed site.
    if (!ffa) {
        for (size_t i = 0; i < my_units.size(); ++i) {
            int r = unit_role[i];
            if (r < 1 || r > ns) continue;
            if (my_units[i]->kind != arena::Scout) continue;
            int cur = r - 1;
            if (o.sites[cur].owner == o.me && !enemy_near_site[cur]) {
                int nxt = -1;
                for (int j = 0; j < ns; ++j) {
                    if (o.sites[j].owner != o.me && role_cnt[j] == 0) { nxt = j; break; }
                }
                if (nxt >= 0) {
                    role_cnt[cur]--;
                    unit_role[i] = nxt + 1;
                    role_cnt[nxt]++;
                    g_roles[my_units[i]->id] = nxt + 1;
                }
            }
        }
    }

    int main_site = -1;
    if (ffa || g_site_mode) {
        int best_pri = 100000000;
        for (int si = 0; si < ns; ++si) {
            const auto& s = o.sites[si];
            bool owned = (s.owner == o.me);
            bool own_inside = false;
            for (const auto* u : my_units) {
                if (in_site_radius(s, u->pos)) { own_inside = true; break; }
            }
            int pri = 100000000;
            int db = base >= 0 ? dist_to_site(s, base) : 0;
            if (owned && enemy_near_site[si]) pri = -1000 + db;
            else if (!owned && enemy_near_site[si]) pri = -500 + db;
            else if (!owned) pri = db;
            if (pri < best_pri) { best_pri = pri; main_site = si; }
        }
    }

    auto eligible_for_site = [&](int kind) -> bool {
        return kind == arena::Scout || kind == arena::Spear || kind == arena::Shield ||
               kind == arena::Archer || kind == arena::Knight || kind == arena::Rider ||
               kind == arena::Gunner;
    };
    std::vector<int> unassigned;
    for (size_t i = 0; i < my_units.size(); ++i) {
        if (unit_role[i] == 0 && eligible_for_site(my_units[i]->kind)) unassigned.push_back((int)i);
    }
    auto assign_unit = [&](int idx, int si) {
        unit_role[idx] = si + 1;
        g_roles[my_units[idx]->id] = si + 1;
        role_cnt[si]++;
        auto it = std::find(unassigned.begin(), unassigned.end(), idx);
        if (it != unassigned.end()) unassigned.erase(it);
    };
    bool full_roles = ffa || g_site_mode;
    for (int si = 0; si < ns; ++si) {
        int want_roles = (ffa && (int)my_units.size() >= 20 && unassigned.size() >= 4) ? 2 : 1;
        if (role_cnt[si] >= want_roles || si == main_site) continue;
        const auto& s = o.sites[si];
        bool owned = (s.owner == o.me);
        // A unit already standing in the site is the natural capper/garrison.
        int best = -1, best_sc = 100000000;
        for (int idx : unassigned) {
            const auto* u = my_units[idx];
            if (!in_site_radius(s, u->pos)) continue;
            if (!full_roles && u->kind != arena::Scout) continue;
            int sc = arena::distance(u->pos, site_anchor_for(s, u->pos)) * 10 + arena::prices[u->kind] / 2;
            if (sc < best_sc) { best_sc = sc; best = idx; }
        }
        if (best >= 0) { assign_unit(best, si); continue; }
        if (!owned) {
            // Fast scouts make excellent site cappers in both modes.
            int scout_idx = -1, sd = 100000000;
            for (int idx : unassigned) {
                if (my_units[idx]->kind != arena::Scout) continue;
                int d = arena::distance(my_units[idx]->pos, site_anchor_for(s, my_units[idx]->pos));
                if (d < sd) { sd = d; scout_idx = idx; }
            }
            if (scout_idx >= 0) { assign_unit(scout_idx, si); continue; }
            if (full_roles && (int)my_units.size() >= 8 && unassigned.size() >= 3) {
                int pick = -1, psc = 100000000;
                for (int idx : unassigned) {
                    const auto* u = my_units[idx];
                    int d = arena::distance(u->pos, site_anchor_for(s, u->pos));
                    int sc = d * 5 + arena::prices[u->kind] / 3;
                    if (sc < psc) { psc = sc; pick = idx; }
                }
                if (pick >= 0) assign_unit(pick, si);
            }
        } else {
            if (full_roles && unassigned.size() >= 2 && (int)my_units.size() >= 4) {
                int pick = -1, psc = 100000000;
                for (int idx : unassigned) {
                    const auto* u = my_units[idx];
                    int d = arena::distance(u->pos, site_anchor_for(s, u->pos));
                    int sc = d * 5 + arena::prices[u->kind] / 4 + (u->kind == arena::Scout ? 18 : 0);
                    if (sc < psc) { psc = sc; pick = idx; }
                }
                if (pick >= 0) assign_unit(pick, si);
            }
        }
    }

    if (!ffa && !g_push) {
        int owned_sites = 0;
        for (const auto& s : o.sites) if (s.owner == o.me) owned_sites++;
        if ((o.age == 2 && pop_now >= 38) ||
            (o.age == 2 && o.round >= 260) ||
            (g_site_mode && owned_sites >= 2 && pop_now >= 20) ||
            (o.age >= 3 && (o.mask & (1 << arena::Powder)) && pop_now >= 24) ||
            (o.age >= 3 && o.round >= 330)) {
            g_push = true;
        }
    }

    // Walkability and cached BFS maps.
    std::array<uint8_t, N> walk;
    for (int p = 0; p < N; ++p) walk[p] = o.walk(p) ? 1 : 0;
    int rally = -1;
    if (!ffa && base >= 0) {
        int bsc = 1000000000;
        for (int p = 0; p < N; ++p) {
            if (!walk[p]) continue;
            int db = arena::distance(p, base);
            if (db < 3) continue;
            int de = enemy_base >= 0 ? arena::distance(p, enemy_base) : 0;
            int diff = db - 7; if (diff < 0) diff = -diff;
            int sc = diff * 20 + de;
            if (sc < bsc) { bsc = sc; rally = p; }
        }
        if (rally < 0) rally = base;
    }
    static BfsData g_bfs[64];
    int bfs_used = 0;
    std::array<int, 64> bfs_goal{};
    std::array<int, 64> bfs_rad{};
    auto get_bfs = [&](int goal, int rad) -> BfsData* {
        if (!arena::valid(goal)) return nullptr;
        for (int i = 0; i < bfs_used; ++i) {
            if (bfs_goal[i] == goal && bfs_rad[i] == rad) return &g_bfs[i];
        }
        if (bfs_used >= 64) return nullptr;
        int i = bfs_used++;
        bfs_goal[i] = goal;
        bfs_rad[i] = rad;
        build_bfs(walk, goal, rad, g_bfs[i]);
        return &g_bfs[i];
    };

    auto enemy_by_id = [&](int id) -> const arena::Unit* {
        for (const auto* e : enemies) if (e->id == id) return e;
        return nullptr;
    };
    auto unit_reach = [&](int kind) -> int {
        return is_melee(kind) ? 1 : unit_range(kind, o.mask);
    };
    auto can_hit_building = [&](const arena::Unit& u, const arena::Building& b) -> bool {
        int reach = unit_reach(u.kind) + building_radius(b.kind);
        return arena::distance(u.pos, b.pos) <= reach;
    };
    auto best_building_in_reach = [&](const arena::Unit& u) -> const arena::Building* {
        const arena::Building* best = nullptr;
        int bsc = 100000000;
        for (const auto* eb : enemy_buildings) {
            if (!can_hit_building(u, *eb)) continue;
            int sc = arena::distance(u.pos, eb->pos) * 5;
            if (eb->pos == enemy_base) sc -= 220;
            if (eb->kind == arena::Base) sc -= 80;
            else if (eb->kind == arena::Castle || eb->kind == arena::Academy) sc -= 40;
            else if (eb->kind == arena::Barracks || eb->kind == arena::Workshop) sc -= 20;
            if (sc < bsc) { bsc = sc; best = eb; }
        }
        return best;
    };

    // Build per-unit intents.
    std::vector<UAction> acts(my_units.size());
    for (size_t ai = 0; ai < my_units.size(); ++ai) {
        const arena::Unit& u = *my_units[ai];
        UAction& a = acts[ai];
        a.id = u.id;
        a.kind = u.kind;
        int role = unit_role[ai];
        const arena::Site* rsite = (role > 0 && role <= ns) ? &o.sites[role - 1] : nullptr;
        int rsite_pos = rsite ? site_anchor_for(*rsite, u.pos) : -1;
        bool unit_threat = base_threat;
        if (!ffa && g_push && own_base_hp * 2 >= max_base_hp(o) && base >= 0 &&
            arena::distance(u.pos, base) > 18) {
            unit_threat = false;
        }

        int objective_pos = -1;
        if (rsite) objective_pos = rsite_pos;
        else if (unit_threat) objective_pos = raider_pos;
        else if (!ffa) {
            if (main_site >= 0) objective_pos = site_anchor_for(o.sites[main_site], u.pos);
            else objective_pos = g_push ? enemy_base : base;
        } else if (main_site >= 0) objective_pos = site_anchor_for(o.sites[main_site], u.pos);
        else objective_pos = enemy_base;

        if (u.kind == arena::Medic) {
            bool need_heal = false;
            for (const auto* ally : my_units) {
                if (ally->id == u.id) continue;
                if (ally->kind == arena::Ballista || ally->kind == arena::Trebuchet) continue;
                int mx = arena::veteranStat(ally->kind, arena::health[ally->kind], o.mask);
                if (ally->hp < mx && arena::distance(u.pos, ally->pos) <= 2) { need_heal = true; break; }
            }
            if (need_heal) continue;
            int anchor = -1, ad = 100000000;
            for (const auto* ally : my_units) {
                if (ally->id == u.id || ally->kind == arena::Medic || ally->kind == arena::Scout ||
                    ally->kind == arena::Sapper) continue;
                int d = arena::distance(u.pos, ally->pos);
                if (d < ad) { ad = d; anchor = ally->pos; }
            }
            if (anchor < 0 && base >= 0) { anchor = base; ad = arena::distance(u.pos, base); }
            if (anchor >= 0 && ad > 3) {
                BfsData* b = get_bfs(anchor, 0);
                if (b) {
                    int p1 = path_next(walk, *b, u.pos);
                    if (p1 >= 0 && p1 != u.pos) { a.p1 = p1; a.goal = anchor; }
                }
            }
            continue;
        }

        if (u.kind == arena::Scout) {
            if (role == 4) {
                int nearest_e = 99;
                for (const auto* e : enemies) {
                    int d = arena::distance(u.pos, e->pos);
                    if (d < nearest_e) nearest_e = d;
                }
                if (nearest_e <= 3) {
                    int curmd = nearest_e;
                    int best = -1, bestsc = -1000000000;
                    for (int nb : arena::neighbors(u.pos)) {
                        if (!walk[nb]) continue;
                        bool blocked = false;
                        int md = 99;
                        for (const auto* e : enemies) {
                            if (e->pos == nb) blocked = true;
                            int d = arena::distance(nb, e->pos);
                            if (d < md) md = d;
                        }
                        if (blocked) continue;
                        int sc = md * 100;
                        if (md > curmd && sc > bestsc) { bestsc = sc; best = nb; }
                    }
                    if (best >= 0) { a.p1 = best; a.goal = best; }
                    continue;
                }
                if (enemy_base >= 0 && arena::distance(u.pos, enemy_base) > 7) {
                    BfsData* b = get_bfs(enemy_base, 1);
                    if (b) {
                        int p1 = path_next(walk, *b, u.pos);
                        if (p1 >= 0 && p1 != u.pos) {
                            a.p1 = p1; a.goal = enemy_base;
                            int p2 = path_next(walk, *b, p1);
                            if (p2 >= 0 && p2 != p1) a.p2 = p2;
                        }
                    }
                }
                continue;
            }
            if (rsite && in_site_radius(*rsite, u.pos)) {
                int ed = 99;
                for (const auto* e : enemies) {
                    int d = arena::distance(u.pos, e->pos);
                    if (d < ed) ed = d;
                }
                if (ed <= 3) {
                    int curmd = ed;
                    int best = -1, bestsc = -1000000000;
                    for (int nb : arena::neighbors(u.pos)) {
                        if (!walk[nb] || !in_site_radius(*rsite, nb)) continue;
                        bool blocked = false;
                        int md = 99;
                        for (const auto* e : enemies) {
                            if (e->pos == nb) blocked = true;
                            int d = arena::distance(nb, e->pos);
                            if (d < md) md = d;
                        }
                        if (blocked) continue;
                        int sc = md * 100 - arena::distance(nb, site_anchor_for(*rsite, nb)) * 2;
                        if (md > curmd && sc > bestsc) { bestsc = sc; best = nb; }
                    }
                    if (best >= 0) { a.p1 = best; a.goal = best; continue; }
                }
                continue;
            }
            int goal = -1, grad = 0;
            if (rsite) { goal = rsite_pos; grad = 0; }
            else if (!ffa) {
                if (main_site >= 0) {
                    const auto& s = o.sites[main_site];
                    if (in_site_radius(s, u.pos)) continue;
                    goal = site_anchor_for(s, u.pos); grad = 0;
                } else if (g_push) { goal = enemy_base; grad = 1; }
                else if (rally >= 0) { goal = rally; grad = 0; }
                else continue;
            } else if (main_site >= 0) {
                const auto& s = o.sites[main_site];
                if (in_site_radius(s, u.pos)) continue;
                goal = site_anchor_for(s, u.pos);
                grad = 0;
            } else {
                goal = enemy_base;
                grad = 1;
            }
            if (goal < 0) continue;
            BfsData* b = get_bfs(goal, grad);
            if (!b) continue;
            int p1 = path_next(walk, *b, u.pos);
            if (p1 < 0 || p1 == u.pos) continue;
            a.p1 = p1; a.goal = goal;
            int p2 = path_next(walk, *b, p1);
            if (p2 >= 0 && p2 != p1) a.p2 = p2;
            continue;
        }

        if (u.kind == arena::Sapper) {
            if (u.ready <= 0) {
                const arena::Building* eb = best_building_in_reach(u);
                if (eb) { a.attack = eb->id; continue; }
                int adj = -1;
                for (const auto* e : enemies) if (arena::distance(u.pos, e->pos) <= 1) { adj = e->id; break; }
                if (adj >= 0) { a.attack = adj; continue; }
            }
            int goal = -1, grad = 0;
            if (rsite) { goal = rsite_pos; grad = 0; }
            else if (!ffa) {
                if (main_site >= 0) {
                    const auto& s = o.sites[main_site];
                    if (in_site_radius(s, u.pos)) continue;
                    goal = site_anchor_for(s, u.pos); grad = 0;
                } else if (g_push) { goal = enemy_base; grad = 1; }
                else if (rally >= 0) { goal = rally; grad = 0; }
                else continue;
            } else if (main_site >= 0) {
                const auto& s = o.sites[main_site];
                if (in_site_radius(s, u.pos)) continue;
                goal = site_anchor_for(s, u.pos); grad = 0;
            } else { goal = enemy_base; grad = 1; }
            if (goal < 0) continue;
            BfsData* b = get_bfs(goal, grad);
            if (!b) continue;
            int p1 = path_next(walk, *b, u.pos);
            if (p1 >= 0 && p1 != u.pos) { a.p1 = p1; a.goal = goal; }
            continue;
        }

        int tid = pick_enemy_target(o, u, base, objective_pos, rsite, unit_threat, enemies);
        const arena::Unit* target = tid >= 0 ? enemy_by_id(tid) : nullptr;
        if (target) {
            int d = arena::distance(u.pos, target->pos);
            int reach = unit_reach(u.kind);
            if (d <= reach) {
                if (u.ready <= 0) a.attack = target->id;
                continue;
            }
            BfsData* b = get_bfs(target->pos, 0);
            if (!b) continue;
            int p1 = path_next(walk, *b, u.pos);
            if (p1 < 0 || p1 == u.pos) continue;
            bool mobile = false;
            if (u.kind == arena::Knight && u.ready <= 0) {
                if (arena::distance(p1, target->pos) <= 1) {
                    mobile = true; a.p1 = p1; a.p2 = -1; a.mobile_target = target->id;
                } else {
                    int p2 = path_next(walk, *b, p1);
                    if (p2 >= 0 && p2 != p1 && p2 != target->pos &&
                        arena::distance(p2, target->pos) <= 1) {
                        mobile = true; a.p1 = p1; a.p2 = p2; a.mobile_target = target->id;
                    }
                }
            } else if (u.kind == arena::Rider && u.ready <= 0) {
                if (arena::distance(p1, target->pos) <= reach) {
                    mobile = true; a.p1 = p1; a.p2 = -1; a.mobile_target = target->id;
                }
            }
            if (mobile) { a.goal = target->pos; continue; }
            a.p1 = p1; a.goal = target->pos;
            if (arena::fast(u.kind)) {
                int p2 = path_next(walk, *b, p1);
                if (p2 >= 0 && p2 != p1 && p2 != target->pos) a.p2 = p2;
            }
            continue;
        }

        // No relevant enemy unit: attack an enemy building already in reach.
        if (u.ready <= 0) {
            const arena::Building* eb = best_building_in_reach(u);
            if (eb) { a.attack = eb->id; continue; }
        }

        int goal = -1, grad = 0;
        if (rsite) {
            if (in_site_radius(*rsite, u.pos)) continue;
            goal = rsite_pos; grad = 0;
        } else {
            if (unit_threat) {
                goal = raider_pos; grad = 0;
            } else if (!ffa) {
                if (main_site >= 0) {
                    const auto& s = o.sites[main_site];
                    if (in_site_radius(s, u.pos)) continue;
                    goal = site_anchor_for(s, u.pos); grad = 0;
                } else if (g_push) { goal = enemy_base; grad = 1; }
                else if (rally >= 0) { goal = rally; grad = 0; }
                else continue;
            } else if (main_site >= 0) {
                const auto& s = o.sites[main_site];
                if (in_site_radius(s, u.pos)) continue;
                goal = site_anchor_for(s, u.pos); grad = 0;
            } else {
                goal = enemy_base; grad = 1;
            }
        }
        if (goal < 0) continue;
        BfsData* b = get_bfs(goal, grad);
        if (!b) continue;
        int p1 = path_next(walk, *b, u.pos);
        if (p1 < 0 || p1 == u.pos) continue;
        a.p1 = p1; a.goal = goal;
        if (arena::fast(u.kind)) {
            int p2 = path_next(walk, *b, p1);
            if (p2 >= 0 && p2 != p1) a.p2 = p2;
        }
    }

    // Resolve own-unit movement collisions (allow chains into vacated cells).
    int n = (int)my_units.size();
    std::array<int, N> occ;
    occ.fill(-1);
    std::array<uint8_t, N> enemy_cell{};
    for (int i = 0; i < n; ++i) occ[my_units[i]->pos] = i;
    for (const auto* e : enemies) if (arena::valid(e->pos)) enemy_cell[e->pos] = 1;
    std::vector<int> movers;
    for (int i = 0; i < n; ++i) if (acts[i].p1 >= 0) movers.push_back(i);
    std::sort(movers.begin(), movers.end(), [&](int x, int y) {
        int dx = acts[x].goal >= 0 ? arena::distance(my_units[x]->pos, acts[x].goal) : 0;
        int dy = acts[y].goal >= 0 ? arena::distance(my_units[y]->pos, acts[y].goal) : 0;
        if (dx != dy) return dx < dy;
        return x < y;
    });
    std::vector<uint8_t> will_move(n, 0);
    std::array<int, N> reserved;
    reserved.fill(-1);
    auto can_enter = [&](int cell, int idx) -> bool {
        if (!arena::valid(cell) || !walk[cell]) return false;
        if (enemy_cell[cell]) return false;
        if (reserved[cell] >= 0) return false;
        int oc = occ[cell];
        if (oc >= 0 && oc != idx && !will_move[oc]) return false;
        return true;
    };
    for (int idx : movers) {
        UAction& a = acts[idx];
        int p1 = a.p1, p2 = a.p2;
        bool ok = false;
        if (arena::distance(my_units[idx]->pos, p1) == 1 && can_enter(p1, idx)) {
            if (p2 < 0 || (p2 != p1 && arena::distance(p1, p2) == 1 && can_enter(p2, idx))) ok = true;
        }
        if (!ok) {
            int bestnb = -1, bestsc = 100000000;
            int gl = a.goal >= 0 ? a.goal : my_units[idx]->pos;
            for (int nb : arena::neighbors(my_units[idx]->pos)) {
                if (!can_enter(nb, idx)) continue;
                int sc = arena::distance(nb, gl) * 10 + (nb % 50) + (nb / 50);
                if (sc < bestsc) { bestsc = sc; bestnb = nb; }
            }
            if (bestnb >= 0) {
                p1 = bestnb; p2 = -1; ok = true;
                if (a.mobile_target >= 0) {
                    const arena::Unit* t = enemy_by_id(a.mobile_target);
                    int reach = unit_reach(a.kind);
                    if (!t || arena::distance(bestnb, t->pos) > reach) a.mobile_target = -1;
                }
            } else {
                a.p1 = -1; a.p2 = -1; a.mobile_target = -1; will_move[idx] = 0;
                if (a.fallback_attack >= 0) {
                    const arena::Unit* t = enemy_by_id(a.fallback_attack);
                    int reach = unit_reach(a.kind);
                    if (t && arena::distance(my_units[idx]->pos, t->pos) <= reach && my_units[idx]->ready <= 0) {
                        a.attack = t->id;
                    }
                }
                continue;
            }
        }
        a.p1 = p1; a.p2 = p2;
        will_move[idx] = 1;
        reserved[p1] = idx;
        if (p2 >= 0) reserved[p2] = idx;
    }

    // Emit unit commands.
    for (const auto& a : acts) {
        if (a.p1 >= 0) {
            if (a.mobile_target >= 0) c.step_attack(a.id, a.p1, a.mobile_target, a.p2);
            else c.step(a.id, a.p1, a.p2);
        } else if (a.attack >= 0) {
            c.attack(a.id, a.attack);
        }
    }

    // Completed defensive buildings focus their fire on the most dangerous nearby unit.
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.left != 0 || b.hp <= 0) continue;
        if (b.kind != arena::Castle && b.kind != arena::Tower && b.kind != arena::Cannon) continue;
        if (b.ready > 0) continue;
        int r = unit_range(b.kind, o.mask);
        int best = -1, bd = 100000000;
        for (const auto& e : o.units) {
            if (e.team == o.me || e.hp <= 0) continue;
            int d = arena::distance(b.pos, e.pos);
            if (d <= r && d < bd) { bd = d; best = e.id; }
        }
        if (best >= 0) c.attack(b.id, best);
    }
}
