#include "arena_sdk.hpp"
#include <vector>

using namespace arena;

namespace {
bool large(int kind) {
    return kind == Base || kind == Barracks || kind == Castle ||
           kind == Workshop || kind == Academy;
}

// One training line, two mines and no technology investments.
void produce(const Obs& o, Commands& c) {
    const int home = o.bases[o.me];
    const Building* producer = nullptr;
    bool barracks = false;
    int mines = 0;
    for (const auto& b : o.buildings) {
        if (b.team != o.me) continue;
        if (b.kind == Barracks) barracks = true;
        if (b.kind == Collector) ++mines;
        if ((b.kind == Barracks || b.kind == Castle) && !b.left && !b.queue && !producer)
            producer = &b;
    }

    if (!barracks && o.money >= 65) {
        for (int p = 0; p < int(o.tiles.size()); ++p) {
            if (distance(home, p) <= 6 && o.can_build(Barracks, p)) {
                c.build(Barracks, p);
                return;
            }
        }
    }
    if (mines < 2 && o.money >= 70) {
        for (const auto& ore : o.ores) {
            if (ore.left == 0 || ore.owner >= 0 || distance(home, ore.pos) > 7) continue;
            for (int p : neighbors(ore.pos)) {
                if (o.can_build(Collector, p, ore.pos)) {
                    c.build(Collector, p, ore.pos);
                    return;
                }
            }
        }
    }
    if (producer && o.pop < o.cap) {
        int spears = 0, archers = 0;
        for (const auto& u : o.units) if (u.team == o.me) {
            spears += u.kind == Spear;
            archers += u.kind == Archer;
        }
        if (spears > archers && o.money >= 35) c.train(producer->id, Archer);
        else if (o.money >= 25) c.train(producer->id, Spear);
    }
}

// Use a single unweighted route field for the entire army. Leave enemy
// structures in the field so a blocked column can attack its way through.
void advance(const Obs& o, Commands& c, int goal) {
    const int n = int(o.tiles.size());
    std::vector<int> steps(n, n), queue;
    std::vector<bool> taken(n);
    queue.reserve(n);
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.kind == Wall) continue;
        steps[b.pos] = -1;
        if (large(b.kind)) for (int p : neighbors(b.pos)) steps[p] = -1;
    }
    for (const auto& u : o.units) taken[u.pos] = true;
    steps[goal] = 0;
    queue.push_back(goal);
    for (int i = 0; i < int(queue.size()); ++i) {
        const int from = queue[i];
        for (int p : neighbors(from)) {
            if (steps[p] != n) continue;
            char tile = o.tiles[p];
            if (tile == '#' || tile == 'W' || tile == '$' || tile == '*') continue;
            steps[p] = steps[from] + 1;
            queue.push_back(p);
        }
    }

    for (const auto& u : o.units) {
        if (u.team != o.me) continue;
        const int reach = u.kind == Archer || u.kind == Rider ? 3 : u.kind == Ballista ? 6 : 1;
        bool engage = false;
        for (const auto& v : o.units)
            if (v.team != o.me && distance(u.pos, v.pos) <= reach) engage = true;
        for (const auto& b : o.buildings)
            if (b.team != o.me && distance(u.pos, b.pos) <= reach + large(b.kind)) engage = true;
        if (engage || distance(u.pos, goal) <= 2) continue; // automatic fire or healing

        int best = u.pos;
        for (int p : neighbors(u.pos)) {
            if (steps[p] >= 0 && steps[p] < steps[best] && !taken[p] && o.walk(p))
                best = p;
        }
        if (best != u.pos) {
            c.step(u.id, best);
            taken[best] = true;
        }
    }
}
} // namespace

void act(const Obs& o, Commands& c) {
    if (!o.alive[o.me]) return;
    produce(o, c);
    int target = -1;
    for (int i = 0; i < int(o.bases.size()); ++i) {
        if (i == o.me || !o.alive[i]) continue;
        if (target < 0 || distance(o.bases[o.me], o.bases[i]) < distance(o.bases[o.me], target))
            target = o.bases[i];
    }
    if (target >= 0) advance(o, c, target);
}
