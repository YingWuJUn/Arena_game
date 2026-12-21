// Minimal example. Build a barracks, train spearmen and move toward the centre.
#include "arena_sdk.hpp"
using namespace arena;

void act(const Obs& o, Commands& c) {
    int base = o.bases[o.me];
    bool built = false;
    for (const auto& b : o.buildings) {
        if (b.team != o.me || b.kind != Barracks) continue;
        built = true;
        if (!b.left && b.queue < 2 && o.money >= prices[Spear] && o.pop < o.cap)
            c.train(b.id, Spear);
    }
    if (!built) {
        for (int p = 0; p < 2500; ++p) {
            if (distance(base, p) == 4 && o.can_build(Barracks, p)) {
                c.build(Barracks, p);
                break;
            }
        }
    }
    for (const auto& u : o.units) {
        if (u.team != o.me) continue;
        bool engaged = false;
        for (const auto& e : o.units)
            if (e.team != o.me && distance(u.pos, e.pos) == 1) engaged = true;
        if (engaged || o.sites.empty()) continue; // Standing still enables auto-attack.
        const int target = o.sites[0].pos;
        for (int p : neighbors(u.pos)) {
            if (o.walk(p) && distance(p, target) < distance(u.pos, target)) {
                c.step(u.id, p);
                break;
            }
        }
    }
}
