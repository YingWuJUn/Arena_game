#include "arena_sdk.hpp"
using namespace arena;

void act(const Obs& o, Commands& c) {
    int money = o.money;
    int popRoom = o.cap - o.pop;

    int cntSpear = 0, cntShield = 0, cntArcher = 0;
    for (const auto& u : o.units) {
        if (u.team != o.me) continue;
        c.hold(u.id);
        if (u.kind == Spear) ++cntSpear;
        else if (u.kind == Shield) ++cntShield;
        else if (u.kind == Archer) ++cntArcher;
    }

    int barracks = 0, collectors = 0;
    for (const auto& b : o.buildings) {
        if (b.team != o.me) continue;
        if (b.kind == Barracks) ++barracks;
        else if (b.kind == Collector) ++collectors;
    }

    auto tryBarracks = [&]() -> bool {
        if (money < prices[Barracks]) return false;
        for (int p = 0; p < 2500; ++p) {
            if (o.can_build(Barracks, p)) {
                c.build(Barracks, p);
                money -= prices[Barracks];
                return true;
            }
        }
        return false;
    };

    auto tryCollector = [&]() -> bool {
        if (money < prices[Collector]) return false;
        for (const auto& m : o.ores) {
            if (m.owner != -1 || m.left <= 0) continue;
            for (int p : neighbors(m.pos)) {
                if (o.can_build(Collector, p, m.pos)) {
                    c.build(Collector, p, m.pos);
                    money -= prices[Collector];
                    return true;
                }
            }
        }
        return false;
    };

    bool built = false;
    if (!built && barracks < 1) built = tryBarracks();
    if (!built && collectors < 2) built = tryCollector();
    if (!built && barracks < 3) built = tryBarracks();
    if (!built && collectors < 5) built = tryCollector();
    if (!built && barracks < 6) built = tryBarracks();

    for (const auto& b : o.buildings) {
        if (b.team != o.me) continue;
        if (b.kind != Barracks && b.kind != Castle) continue;
        if (b.left > 0 || b.hp <= 0) continue;
        if (b.training >= 0) continue;
        if (popRoom <= 0 || money < prices[Spear]) break;

        int choices[3] = {Archer, Spear, Shield};
        int counts[3] = {cntArcher, cntSpear, cntShield};
        int best = -1, bestCnt = 1 << 30;
        for (int i = 0; i < 3; ++i) {
            int kd = choices[i];
            if (!o.unlocked(kd)) continue;
            int cost = prices[kd];
            if (money < cost || popRoom < 1) continue;
            if (counts[i] < bestCnt) {
                bestCnt = counts[i];
                best = kd;
            }
        }
        if (best >= 0) {
            c.train(b.id, best);
            money -= prices[best];
            --popRoom;
        }
    }

    c.think("hold+eco+army v2");
}
