#include "arena_sdk.hpp"
#include <algorithm>
#include <array>
#include <vector>

using namespace arena;

namespace {
constexpr int cells = 50 * 50;
using Field = std::array<int, cells>;
using Edges = std::array<std::vector<int>, cells>;

const Edges& graph() {
    static const Edges edges = [] {
        Edges links;
        for (int p = 0; p < cells; ++p) links[p] = neighbors(p);
        return links;
    }();
    return edges;
}

bool usesSevenHex(int k) {
    return k == Base || k == Barracks || k == Workshop || k == Castle || k == Academy;
}

// One reverse flood per objective. Units are reserved separately, not permanent obstacles.
Field routes(const Field& blocked, int target, int radius) {
    Field cost, fifo;
    cost.fill(cells);
    int head = 0, tail = 0;
    for (int p = 0; p < cells; ++p) {
        if (!blocked[p] && distance(p, target) <= radius) {
            fifo[tail++] = p;
            cost[p] = 0;
        }
    }
    while (head < tail) {
        int p = fifo[head++];
        for (int q : graph()[p]) {
            if (blocked[q] || cost[q] != cells) continue;
            cost[q] = cost[p] + 1;
            fifo[tail++] = q;
        }
    }
    return cost;
}

void economy(const Obs& o, Commands& c, int home, int enemy, bool danger) {
    std::array<int, 21> count{}, complete{};
    for (const auto& b : o.buildings) if (b.team == o.me) {
        ++count[b.kind];
        if (b.left == 0) ++complete[b.kind];
    }

    int money = o.money;
    bool built = false;
    // One construction per turn avoids spending on mutually conflicting footprints.
    auto build = [&](int kind, int price) {
        if (built || money < price) return;
        int best = -1, score = -100000, mine = -1;
        if (kind == Collector) {
            for (const auto& ore : o.ores) {
                if (ore.owner >= 0 || ore.left == 0) continue;
                for (int p : graph()[ore.pos]) {
                    if (!o.can_build(Collector, p, ore.pos)) continue;
                    int value = (o.tiles[ore.pos] == '*' ? 24 : 0) - 4 * distance(p, home)
                                - distance(p, enemy);
                    if (value > score) { best = p; score = value; mine = ore.pos; }
                }
            }
        } else {
            int radius = kind == Castle ? 12 : 8;
            for (int p = 0; p < cells; ++p) {
                int d = distance(p, home);
                if (d < 3 || d > radius) continue;
                int value = (o.tiles[p] == '^' ? 7 : 0) - 3 * distance(p, enemy) - d;
                if (kind == Academy) value = distance(p, enemy) - 3 * d;
                if (value <= score || !o.can_build(kind, p)) continue;
                best = p;
                score = value;
            }
        }
        if (best < 0) return;
        c.build(kind, best, mine);
        money -= price;
        built = true;
    };

    if (!count[Barracks]) build(Barracks, 65);
    if (count[Collector] < 3) build(Collector, 70);
    if (danger && !count[Tower]) build(Tower, 110);

    // Leave a defense budget even when saving for an age or a technology.
    int reserve = 0;
    if (!o.upgrade && o.age == 1 && o.round >= 46 && (o.pop >= 4 || o.round >= 85)) {
        if (money >= 280) { c.upgrade(); money -= 280; }
        else reserve = 280;
    } else if (o.age >= 2 && !count[Castle]) {
        if (money < 260) reserve = 260;
        else build(Castle, 260);
    } else if (o.age == 2 && complete[Castle] && !o.upgrade && o.round >= 138) {
        if (money >= 520) { c.upgrade(); money -= 520; }
        else reserve = 520;
    } else if (o.age == 3 && !count[Academy]) {
        if (money < 180) reserve = 180;
        else build(Academy, 180);
    } else if (o.age == 3 && complete[Academy] && o.research < 0) {
        constexpr int order[] = {Veterans, Mining, Powder};
        constexpr auto& cost = technologyCost;
        for (int k : order) if (!(o.mask & (1 << k))) {
            if (money >= cost[k]) { c.research(k); money -= cost[k]; }
            else reserve = cost[k];
            break;
        }
    }

    const bool powder = (o.mask & (1 << Powder)) != 0;
    if (!reserve) {
        if (o.round > 30 && count[Barracks] < 2) build(Barracks, 65);
        if (powder && !count[Cannon]) build(Cannon, 220);
        if (o.cap - o.pop < 5 && count[Barracks] < 6) build(Barracks, 65);
        if (count[Collector] < 6 && o.round % 7 == 0) build(Collector, 70);
        if (!count[Tower] && o.age >= 2) build(Tower, 110);
    }

    constexpr auto& price = prices;
    constexpr int early[] = {Archer, Spear, Archer, Shield, Spear, Sapper, Archer, Spear};
    constexpr int late[] = {Knight, Archer, Spear, Knight, Rider, Ballista, Shield, Archer};
    int room = o.cap - o.pop;
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.left || b.queue || (b.kind != Barracks && b.kind != Castle)) continue;
        const int slot = (o.round / 3 + b.id) % 8;
        int k = (o.age == 1 ? early : late)[slot];
        if (o.pop == 0 && o.round < 30) k = Scout;
        if (powder && (slot == 1 || slot == 7)) k = Gunner;
        if (o.age == 3 && slot == 5 && money >= 220 && room >= 2) k = Trebuchet;
        int available = money - (danger && o.pop < 10 ? 0 : reserve);
        if (room < 1 || available < price[Spear]) break;
        if (available < price[k]) k = available >= price[Archer] ? Archer : Spear;
        c.train(b.id, k);
        room -= k == Trebuchet ? 2 : 1;
        money -= price[k];
    }
}

bool attack(const Obs& o, Commands& c, const Unit& u) {
    constexpr int ranges[] = {1,1,3,1,0,1,1,6,3,4,9};
    const int k = u.kind, low = k == Trebuchet ? 4 : 1;
    int high = ranges[k];
    if ((o.mask & (1 << Powder)) && (k == Archer || k == Rider || k == Gunner)) ++high;
    int target = -1, score = -100000;
    for (const auto& v : o.units) if (v.team != o.me) {
        int d = distance(u.pos, v.pos);
        if (d < low || d > high) continue;
        int value = 500 - v.hp + (v.kind == Trebuchet || v.kind == Gunner ? 150 : 0);
        if (value > score) { target = v.id; score = value; }
    }
    for (const auto& b : o.buildings) if (b.team != o.me) {
        int d = distance(u.pos, b.pos) - int(usesSevenHex(b.kind));
        if (d < low || d > high) continue;
        bool siege = k == Sapper || k == Ballista || k == Trebuchet;
        int value = (b.kind == Base ? 450 : 0) + (siege ? 550 : 0) - b.hp / 20;
        if (value > score) { target = b.id; score = value; }
    }
    if (target < 0) return false;
    c.attack(u.id, target);
    return true;
}
} // namespace

void act(const Obs& o, Commands& c) {
    if (!o.alive[o.me]) return;
    const int home = o.bases[o.me];
    int enemy = -1;
    for (int t = 0; t < int(o.bases.size()); ++t) if (t != o.me && o.alive[t]) {
        if (enemy < 0 || distance(home, o.bases[t]) < distance(home, enemy)) enemy = o.bases[t];
    }
    if (enemy < 0) return;

    Field blocked{}, occupied{};
    for (int p = 0; p < cells; ++p) {
        char t = o.tiles[p];
        blocked[p] = t == '#' || t == 'W' || t == '$' || t == '*';
    }
    for (const auto& b : o.buildings) {
        // Route through hostile fortifications but never step onto them.
        // Once a column reaches a closed wall it can attack the blocking segment.
        if (b.kind == Wall && b.team == o.me) continue;
        auto& mask = b.team == o.me ? blocked : occupied;
        mask[b.pos] = 1;
        if (usesSevenHex(b.kind)) for (int q : graph()[b.pos]) mask[q] = 1;
    }
    int intruder = -1;
    for (const auto& u : o.units) {
        occupied[u.pos] = 1;
        if (u.team != o.me && distance(home,u.pos) <= 9 &&
            (intruder < 0 || distance(home,u.pos) < distance(home,intruder))) intruder = u.pos;
    }
    economy(o,c,home,enemy,intruder >= 0);

    // Pressure the nearest surviving rival while smaller groups secure two relics.
    const auto assault = routes(blocked, enemy, 2);
    Field defense{};
    if (intruder >= 0) defense = routes(blocked, intruder, 1);
    std::vector<int> goals;
    for (const auto& s : o.sites) if (s.owner != o.me || s.claim >= 0) goals.push_back(s.pos);
    std::sort(goals.begin(), goals.end(), [home](int a,int b){return distance(home,a) < distance(home,b);});
    const int groups = std::min(2,int(goals.size()));
    std::array<Field,2> relic{};
    for (int i = 0; i < groups; ++i) relic[i] = routes(blocked,goals[i],1);

    int ordinal = 0;
    for (const auto& u : o.units) if (u.team == o.me) {
        const int squad = ordinal++ % (o.round >= 530 ? 3 : 5);
        if (attack(o,c,u)) continue;
        const Field* flow = &assault;
        if (squad < groups) flow = &relic[squad];
        if (intruder >= 0 && distance(u.pos,home) < 15) flow = &defense;
        auto next = [&](int p) {
            int best = p, score = (*flow)[p] * 8;
            for (int q : graph()[p]) {
                if (occupied[q] || blocked[q] || !o.walk(q)) continue;
                if ((*flow)[q] >= (*flow)[p]) continue;
                int value = (*flow)[q] * 8 + (o.tiles[q]=='~' || o.tiles[q]=='T' ? 2 : 0)
                            - (o.tiles[q]=='^' ? 1 : 0);
                if (value < score) { best = q; score = value; }
            }
            return best;
        };
        if ((*flow)[u.pos] == 0 || (*flow)[u.pos] == cells) continue;
        int p = next(u.pos);
        if (p == u.pos) continue;
        occupied[p] = 1;
        int q = p;
        if ((u.kind == Scout || u.kind == Knight || u.kind == Rider) &&
            o.tiles[p] != 'T' && o.tiles[p] != '~' && (*flow)[p] > 0) q = next(p);
        occupied[q] = 1;
        c.step(u.id, p, q == p ? -1 : q);
    }
}
