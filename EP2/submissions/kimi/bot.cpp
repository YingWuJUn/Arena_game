#include "arena_sdk.hpp"
#include <queue>

using namespace arena;

namespace {

int unitRange(int k, int mask) {
    int r = ranges[k];
    if ((mask & (1 << Powder)) && (k == Archer || k == Rider || k == Gunner || k == Tower || k == Castle)) ++r;
    return r;
}

bool timeOut(const Obs& o) {
    return o.elapsed_us() > (o.round == 1 ? 120000 : 4000);
}

bool passable[2500];
int occupied[2500], reserved[2500];
bool vacated[2500];

struct QueueNode {
    int f, g, p;
    bool operator>(const QueueNode& other) const { return f > other.f; }
};

bool route(const Obs& o, int start, int goal, int stop, bool two, int& p1, int& p2) {
    p1 = p2 = -1;
    if (!valid(start) || !valid(goal) || distance(start, goal) <= stop) return false;
    static int cost[2500], parent[2500];
    std::fill(cost, cost + 2500, 1000000);
    std::fill(parent, parent + 2500, -1);
    std::priority_queue<QueueNode, std::vector<QueueNode>, std::greater<QueueNode>> open;
    cost[start] = 0;
    open.push({distance(start, goal), 0, start});
    int best = start, expansions = 0, found = -1;
    while (!open.empty() && expansions < 700) {
        auto cur = open.top();
        open.pop();
        if (cur.g != cost[cur.p]) continue;
        ++expansions;
        int h = distance(cur.p, goal);
        if (h < distance(best, goal) || (h == distance(best, goal) && cur.g < cost[best])) best = cur.p;
        if (h <= stop) { found = cur.p; break; }
        if ((expansions & 31) == 0 && timeOut(o)) break;
        for (int n : neighbors(cur.p)) {
            if (!passable[n] || (occupied[n] >= 0 && !vacated[n])) continue;
            int ng = cur.g + 1;
            if (ng >= cost[n]) continue;
            cost[n] = ng;
            parent[n] = cur.p;
            open.push({ng + distance(n, goal), ng, n});
        }
    }
    int end = found >= 0 ? found : best;
    if (end == start) return false;
    std::vector<int> path;
    for (int p = end; p != start && p >= 0; p = parent[p]) path.push_back(p);
    if (path.empty()) return false;
    std::reverse(path.begin(), path.end());
    p1 = path[0];
    if (two && path.size() > 1) p2 = path[1];
    return true;
}

struct BuildChoice {
    int kind = -1, pos = -1, ore = -1, score = -1000000;
};

BuildChoice collectorSite(const Obs& o, const std::vector<const Building*>& mine) {
    BuildChoice best;
    for (const auto& m : o.ores) {
        if (m.left <= 0 || m.owner != -1 || !valid(m.pos)) continue;
        for (int p : neighbors(m.pos)) {
            if (!o.can_build(Collector, p, m.pos)) continue;
            int d = 100;
            for (const Building* b : mine) d = std::min(d, distance(p, b->pos));
            int score = 30 - d * 3 + (o.tiles[m.pos] == '*' ? 5 : 0) + std::min(10, m.left / 100);
            if (score > best.score) best = {Collector, p, m.pos, score};
        }
    }
    return best;
}

BuildChoice buildingSite(const Obs& o, int kind, int home) {
    BuildChoice best;
    int wanted = kind == Wall ? 3 : ((kind == Tower || kind == Beacon || kind == Cannon) ? 4 : 5);
    int ownSame = 0;
    for (const auto& b : o.buildings) if (b.team == o.me && b.kind == kind) ++ownSame;
    if (kind == Castle || (kind == Barracks && ownSame > 0)) wanted = 9;
    int enemy = -1, enemyDistance = 10000;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) if (int(i) != o.me && o.alive[i] && distance(home, o.bases[i]) < enemyDistance) {
        enemyDistance = distance(home, o.bases[i]);
        enemy = o.bases[i];
    }
    for (int p = 0; p < 2500; ++p) {
        int dh = distance(home, p);
        if (dh < 3) continue;
        if (!o.can_build(kind, p)) continue;
        int score = 20 - std::abs(dh - wanted) * 3;
        if (enemy >= 0) {
            int direction = distance(p, enemy) - enemyDistance;
            if (kind == Wall) score += 40 - distance(p, enemy) * 3;
            else if (kind == Workshop || kind == Academy || (kind == Barracks && ownSame == 0)) score += direction * 3;
            else if (kind == Tower) score -= direction;
        }
        if (kind == Castle || (kind == Barracks && ownSame > 0)) {
            int siteDistance = 1000;
            for (const auto& s : o.sites) {
                siteDistance = std::min(siteDistance, distance(p, s.pos));
                if (s.second >= 0) siteDistance = std::min(siteDistance, distance(p, s.second));
            }
            score += 45 - siteDistance * 4;
        }
        if (o.tiles[p] == '^') score += 3;
        for (const auto& u : o.units) if (u.team != o.me) score -= std::max(0, 12 - distance(p, u.pos)) * 2;
        if (score > best.score) best = {kind, p, -1, score};
        if (timeOut(o)) break;
    }
    return best;
}

int closestSitePos(const Obs& o, const Site& s, int from) {
    return s.second >= 0 && distance(from, s.second) < distance(from, s.pos) ? s.second : s.pos;
}

int nearestEnemyBase(const Obs& o, int from) {
    int result = -1, best = 10000;
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) {
        if (int(i) == o.me || !o.alive[i]) continue;
        int d = distance(from, o.bases[i]);
        if (d < best) { best = d; result = o.bases[i]; }
    }
    return result;
}

}

void act(const Obs& o, Commands& c) {
    if (o.me < 0 || o.me >= int(o.bases.size())) return;
    const int home = o.bases[o.me];
    std::fill(passable, passable + 2500, false);
    for (int p = 0; p < 2500; ++p) passable[p] = walkableTerrain(o.tiles[p]);
    for (size_t i = 0; i < o.bases.size() && i < o.alive.size(); ++i) if (o.alive[i]) {
        passable[o.bases[i]] = false;
        for (int n : neighbors(o.bases[i])) passable[n] = false;
    }
    for (const auto& b : o.buildings) {
        passable[b.pos] = false;
        if (radius(b.kind)) for (int n : neighbors(b.pos)) passable[n] = false;
    }
    int money = o.money;
    std::vector<int> mine;
    std::vector<const Building*> myBuildings;
    int kinds[21] = {};
    int built[21] = {}, complete[21] = {};
    for (const auto& u : o.units) {
        if (u.team == o.me) {
            mine.push_back(u.id);
            ++kinds[u.kind];
        }
    }
    for (const auto& b : o.buildings) if (b.team == o.me && b.hp > 0) {
        myBuildings.push_back(&b);
        ++built[b.kind];
        if (!b.left) ++complete[b.kind];
    }
    int army = int(mine.size());
    int enemySiege = 0, enemyArchers = 0;
    for (const auto& u : o.units) if (u.team != o.me) {
        if (u.kind == Ballista || u.kind == Trebuchet) ++enemySiege;
        if (u.kind == Archer) ++enemyArchers;
    }
    for (const auto& m : o.last_seen) if (m.team != o.me && o.round - m.round < 80) {
        if (m.kind == Ballista || m.kind == Trebuchet) ++enemySiege;
        if (m.kind == Archer) ++enemyArchers;
    }
    bool threat = false;
    int homeFoes = 0;
    for (const auto& u : o.units) if (u.team != o.me && distance(u.pos, home) <= 11 && ((u.kind != Scout && u.kind != Medic) || distance(u.pos, home) <= 5)) {
        ++homeFoes;
        if (u.kind == Sapper || u.kind == Ballista || u.kind == Trebuchet || distance(u.pos, home) <= 5) threat = true;
    }
    if (homeFoes >= 2) threat = true;
    bool emergency = false;
    for (const auto& u : o.units) if (u.team != o.me && u.kind != Scout && u.kind != Medic) {
        int d = distance(u.pos, home);
        if (d <= 5 || ((u.kind == Sapper || u.kind == Ballista || u.kind == Trebuchet) && d <= 9)) emergency = true;
    }

    int save = 0;
    if ((!emergency || army >= 8) && o.age == 1 && !o.upgrade && complete[Barracks] && complete[Collector] && (army >= 4 || o.round >= 45) && o.round >= 18) save = 280;
    if ((!emergency || army >= 8) && o.age == 2 && !o.upgrade && complete[Castle] && (army >= 10 || o.round >= 240 || (emergency && army >= 8)) && (o.round >= 100 || o.pop >= o.cap - 2)) save = 520;
    if (save && money >= save) {
        c.upgrade();
        money -= save;
        save = 0;
    }

    if ((!emergency || army >= 8) && o.age >= 3 && o.research < 0 && complete[Academy]) {
        for (int tech : {Veterans, Powder, Mining}) if (!(o.mask & (1 << tech))) {
            if (o.can_research(tech) && money >= tech_price(tech)) {
                c.research(tech);
                money -= tech_price(tech);
            } else {
                save = std::max(save, tech_price(tech));
            }
            break;
        }
    }

    int collectors = 0;
    for (const Building* b : myBuildings) if (b->kind == Collector) {
        bool active = true;
        if (!b->left) for (const auto& m : o.ores) if (m.pos == b->ore && m.left == 0) active = false;
        if (active) ++collectors;
    }
    int requiredCollectors = 2;
    int wantedCollectors = o.age == 1 ? 2 : (o.age == 2 ? 5 : 7);
    bool extraProduction = o.age >= 3 && (o.cap - o.pop <= 6 || money >= 500 || o.round > 750);
    BuildChoice choice;
    std::vector<int> priorities;
    if (!built[Barracks]) priorities.push_back(Barracks);
    if (collectors < std::min(requiredCollectors, wantedCollectors)) priorities.push_back(Collector);
    if (o.age >= 2 && !built[Tower]) priorities.push_back(Tower);
    if (o.age >= 2 && !built[Castle]) priorities.push_back(Castle);
    if (o.age >= 3 && !built[Academy]) priorities.push_back(Academy);
    if (collectors < wantedCollectors) priorities.push_back(Collector);
    if (o.age >= 2 && !built[Workshop]) priorities.push_back(Workshop);
    if (built[Barracks] < 2) priorities.push_back(Barracks);
    if (o.age >= 3 && built[Castle] < 2 && (army >= 8 || o.round > 300)) priorities.push_back(Castle);
    if (o.age == 2 && built[Castle] < 2 && o.cap - o.pop <= 5) priorities.push_back(Castle);
    if (o.age >= 2 && !built[Beacon]) priorities.push_back(Beacon);
    if (extraProduction && built[Barracks] < 3) priorities.push_back(Barracks);
    if (extraProduction && built[Castle] < 4) priorities.push_back(Castle);
    if (o.age >= 3 && (o.mask & (1 << Powder)) && !built[Cannon]) priorities.push_back(Cannon);
    for (int kind : priorities) {
        choice = kind == Collector ? collectorSite(o, myBuildings) : buildingSite(o, kind, home);
        if (choice.kind >= 0) break;
        if (timeOut(o)) break;
    }

    int mustBuild = !built[Barracks] ? Barracks : (collectors < requiredCollectors ? Collector : (o.age >= 2 && !built[Castle] ? Castle : (o.age >= 3 && !built[Academy] ? Academy : -1)));
    if (mustBuild >= 0 && choice.kind != mustBuild && choice.kind != Tower && choice.kind != Wall) save = std::max(save, prices[mustBuild]);
    if (choice.kind >= 0) {
        int price = prices[choice.kind];
        bool essential = built[Barracks] == 0 || collectors == 0;
        bool critical = collectors < requiredCollectors || (o.age >= 2 && !built[Castle]) || (o.age >= 3 && !built[Academy]);
        if (money >= price && (essential || money - price >= save)) {
            c.build(choice.kind, choice.pos, choice.ore);
            money -= price;
        } else if (critical || choice.kind == Collector || choice.kind == Workshop || choice.kind == Castle || choice.kind == Barracks) {
            save = std::max(save, price);
        }
    }

    int planned[21];
    std::copy(kinds, kinds + 21, planned);
    int population = o.pop;
    for (const Building* bp : myBuildings) {
        const Building& b = *bp;
        if (b.left || b.queue >= 3 || (b.kind != Barracks && b.kind != Castle)) continue;
        if (population >= o.cap || timeOut(o)) continue;
        int total = 0;
        for (int k = Spear; k <= Trebuchet; ++k) total += planned[k];
        int kind = Spear;
        if (total >= 2 && planned[Scout] == 0) kind = Scout;
        else if (total >= 5 && planned[Medic] * 10 < total) kind = Medic;
        else if (o.age >= 2 && enemyArchers >= 3) {
            if (planned[Shield] * 4 < total) kind = Shield;
            else if (planned[Knight] * 20 < total * 7) kind = Knight;
            else if (planned[Archer] * 5 < total) kind = Archer;
            else if (built[Workshop] && planned[Ballista] * 10 < total && b.kind == Castle) kind = Ballista;
            else kind = Knight;
        }
        else if (o.age >= 2 && built[Workshop] && planned[Ballista] * 8 < total && b.kind == Castle) kind = Ballista;
        else if (o.age >= 3 && (o.mask & (1 << Powder)) && planned[Trebuchet] * (enemySiege >= 2 ? 4 : 6) < total && b.kind == Castle) kind = Trebuchet;
        else if (o.age >= 3 && (o.mask & (1 << Powder)) && planned[Gunner] * 3 < total) kind = Gunner;
        else if (o.age >= 2 && enemyArchers >= 3 && planned[Shield] * 2 < total) kind = Shield;
        else if (o.age >= 2 && planned[Knight] * ((o.age >= 3 && enemySiege >= 3) || enemyArchers >= 3 ? 3 : 2) < total) kind = Knight;
        else if (planned[Shield] * 3 < total) kind = Shield;
        else if (planned[Archer] * 3 < total) kind = Archer;
        else if (o.age >= 2 && planned[Rider] * 6 < total) kind = Rider;
        int price = prices[kind];
        int trainingSave = save;
        if (population + weight(kind) > o.cap || money < price || money - price < trainingSave) continue;
        c.train(b.id, kind);
        money -= price;
        population += weight(kind);
        ++planned[kind];
    }

    for (const Building* bp : myBuildings) {
        const Building& b = *bp;
        if (b.left || b.ready) continue;
        int range = 0;
        if (b.kind == Base && o.age >= 2) range = 4;
        else if (b.kind == Castle || b.kind == Tower || b.kind == Cannon) range = unitRange(b.kind, o.mask);
        else continue;
        const Unit* target = nullptr;
        int bestScore = -1000000;
        for (const auto& u : o.units) {
            if (u.team == o.me || u.hp <= 0 || distance(b.pos, u.pos) > range + radius(b.kind)) continue;
            int score = 200 - u.hp + (u.kind == Trebuchet || u.kind == Ballista || u.kind == Cannon || u.kind == Sapper ? 140 : 0) + (u.kind == Medic ? 40 : 0);
            if (u.hp <= combatPower(b.kind, o.mask)) score += 250;
            if (score > bestScore) { bestScore = score; target = &u; }
        }
        if (target) c.attack(b.id, target->id);
    }

    int strategic = -1, strategicSite = -1, bestSiteScore = -1000000;
    for (const auto& s : o.sites) {
        int p = closestSitePos(o, s, home);
        int nearbyFoes = 0, nearbyFriends = 0;
        for (const auto& u : o.units) {
            int d = std::min(distance(u.pos, s.pos), s.second >= 0 ? distance(u.pos, s.second) : 1000);
            if (d <= 4) {
                if (u.team == o.me) ++nearbyFriends;
                else ++nearbyFoes;
            }
        }
        if (s.owner == o.me && !nearbyFoes) continue;
        int score = (s.owner < 0 ? 250 : (s.owner == o.me ? 220 : 150)) - nearbyFoes * 20 - nearbyFriends - distance(home, p) * 3;
        if (nearbyFoes && s.owner == o.me) score += 90;
        if (score > bestSiteScore) { bestSiteScore = score; strategic = p; strategicSite = int(&s - o.sites.data()); }
    }
    static int lockedSite = -1, lockUntil = 0;
    if (strategicSite >= 0) {
        if (o.sites[strategicSite].owner == o.me) {
            lockedSite = strategicSite;
            lockUntil = 0;
        } else if (lockedSite >= 0 && lockedSite < int(o.sites.size()) && o.round < lockUntil && o.sites[lockedSite].owner != o.me) {
            strategicSite = lockedSite;
            strategic = closestSitePos(o, o.sites[strategicSite], home);
        } else {
            lockedSite = strategicSite;
            lockUntil = o.round + 45;
        }
    } else {
        lockedSite = -1;
    }
    bool allSitesSafe = strategic < 0;
    if (strategic < 0) strategic = nearestEnemyBase(o, home);
    if (strategic < 0) strategic = home;

    std::vector<std::pair<int, int>> guards;
    for (const auto& s : o.sites) if (s.owner == o.me) {
        int need = o.alive.size() > 2 ? 2 : 4;
        for (int n = 0; n < need; ++n) {
            const Unit* bestGuard = nullptr;
            int bestDistance = 10000;
            for (const auto& u : o.units) {
                if (u.team != o.me || u.kind == Medic || u.kind == Scout || u.kind == Trebuchet) continue;
                bool used = false;
                for (const auto& g : guards) if (g.first == u.id) used = true;
                if (used) continue;
                int p = closestSitePos(o, s, u.pos);
                int d = distance(u.pos, p);
                if (d < bestDistance) { bestDistance = d; bestGuard = &u; }
            }
            if (bestGuard) guards.push_back({bestGuard->id, closestSitePos(o, s, bestGuard->pos)});
        }
    }
    if (army >= 10) {
        for (int n = 0; n < 2; ++n) {
            const Unit* bestGuard = nullptr;
            int bestDistance = 10000;
            for (const auto& u : o.units) {
                if (u.team != o.me || u.kind == Medic || u.kind == Scout || u.kind == Trebuchet) continue;
                bool used = false;
                for (const auto& g : guards) if (g.first == u.id) used = true;
                if (used) continue;
                int d = distance(u.pos, home);
                if (d < bestDistance) { bestDistance = d; bestGuard = &u; }
            }
            if (bestGuard) guards.push_back({bestGuard->id, home});
        }
    }
    int ownedSites = 0;
    for (const auto& s : o.sites) if (s.owner == o.me) ++ownedSites;
    bool endgamePush = ownedSites >= 3 && ((o.round >= 500 && army >= 40) || (o.round >= 750 && army >= 20));
    std::fill(occupied, occupied + 2500, -1);
    std::fill(reserved, reserved + 2500, -1);
    std::fill(vacated, vacated + 2500, false);
    for (const auto& u : o.units) if (valid(u.pos)) occupied[u.pos] = u.id;

    auto targetScore = [&](const Unit& u, const Unit& v) {
        int power = counterDamage(u.kind, v.kind, combatPower(u.kind, o.mask));
        int score = 180 - v.hp + power * 2;
        if (v.hp <= power) score += 350;
        if (v.kind == Medic) score += 70;
        if (v.kind == Trebuchet || v.kind == Ballista || v.kind == Gunner) score += 100;
        if (v.kind == Sapper) score += 100;
        if (u.kind == Ballista || u.kind == Trebuchet) {
            int cluster = 0;
            for (const auto& w : o.units) if (w.team != o.me && distance(v.pos, w.pos) <= 1) ++cluster;
            score += cluster * 20;
        }
        return score;
    };

    for (const auto& u : o.units) {
        if (u.team != o.me || u.hp <= 0) continue;
        if (timeOut(o)) break;
        int guardGoal = -1;
        for (const auto& g : guards) if (g.first == u.id) guardGoal = g.second;
        if (threat) guardGoal = -1;
        int range = unitRange(u.kind, o.mask);
        const Unit* targetUnit = nullptr;
        const Building* targetBuilding = nullptr;
        int bestScore = -1000000;

        if (u.kind == Medic) {
            bool heal = false;
            const Unit* wounded = nullptr;
            int woundDistance = 100;
            for (const auto& v : o.units) if (v.team == o.me && v.kind != Ballista && v.kind != Trebuchet && v.hp < veteranStat(v.kind, health[v.kind], o.mask)) {
                int d = distance(u.pos, v.pos);
                if (d <= 2 && v.hp < veteranStat(v.kind, health[v.kind], o.mask)) heal = true;
                if (d < woundDistance) { woundDistance = d; wounded = &v; }
            }
            if (heal) { reserved[u.pos] = u.id; continue; }
            if (wounded && woundDistance <= 7) {
                int p1, p2;
                if (route(o, u.pos, wounded->pos, 2, false, p1, p2) && reserved[p1] < 0 && (occupied[p1] < 0 || vacated[p1])) {
                    c.step(u.id, p1);
                    reserved[p1] = u.id;
                    vacated[u.pos] = true;
                    continue;
                }
            }
        }

        if (u.kind == Archer || u.kind == Rider || u.kind == Trebuchet || (u.kind == Gunner && u.ready > 0)) {
            const Unit* danger = nullptr;
            int dangerDistance = 1000;
            for (const auto& v : o.units) {
                if (v.team == o.me || v.hp <= 0 || v.kind == Medic) continue;
                int d = distance(u.pos, v.pos);
                bool tooClose = u.kind == Trebuchet ? d < 4 : (ranges[v.kind] <= 1 && d <= (fast(v.kind) ? 2 : 1));
                if (tooClose && d < dangerDistance) { dangerDistance = d; danger = &v; }
            }
            if (danger) {
                int bestPos = u.pos;
                int bestRetreat = dangerDistance * 12 - distance(u.pos, home);
                for (int n : neighbors(u.pos)) {
                    if (!passable[n] || reserved[n] >= 0 || (occupied[n] >= 0 && !vacated[n])) continue;
                    int score = distance(n, danger->pos) * 12 - distance(n, home);
                    if (o.tiles[n] == '^') score += 2;
                    if (score > bestRetreat) { bestRetreat = score; bestPos = n; }
                }
                if (bestPos != u.pos) {
                    if (u.kind == Rider && distance(bestPos, danger->pos) <= range) c.step_attack(u.id, bestPos, danger->id);
                    else c.step(u.id, bestPos);
                    reserved[bestPos] = u.id;
                    vacated[u.pos] = true;
                    continue;
                }
            }
        }

        for (const auto& v : o.units) {
            if (v.team == o.me || v.hp <= 0) continue;
            int d = distance(u.pos, v.pos);
            bool inRange = d <= range && (u.kind != Trebuchet || d >= 4);
            if (!inRange || u.kind == Medic) continue;
            int score = targetScore(u, v);
            if (score > bestScore) { bestScore = score; targetUnit = &v; targetBuilding = nullptr; }
        }
        for (const auto& b : o.buildings) {
            if (b.team == o.me || b.hp <= 0 || u.kind == Medic) continue;
            int d = distance(u.pos, b.pos) - radius(b.kind);
            bool inRange = d <= range && (u.kind != Trebuchet || d >= 4);
            if (!inRange) continue;
            int score = 70 - b.hp / 12 + (b.kind == Tower || b.kind == Cannon ? 80 : 0) + (b.kind == Base ? 30 : 0);
            if (u.kind == Trebuchet || u.kind == Ballista || u.kind == Sapper) score += 220;
            if (score > bestScore) { bestScore = score; targetBuilding = &b; targetUnit = nullptr; }
        }
        if (targetUnit || targetBuilding) {
            c.attack(u.id, targetUnit ? targetUnit->id : targetBuilding->id);
            reserved[u.pos] = u.id;
            continue;
        }

        int aggro = threat ? 100 : 8 + range;
        bestScore = -1000000;
        for (const auto& v : o.units) {
            if (v.team == o.me || v.hp <= 0 || u.kind == Medic) continue;
            int d = distance(u.pos, v.pos);
            if (d > aggro) continue;
            int score = targetScore(u, v) - d * 12;
            if (u.kind == Spear && (v.kind == Knight || v.kind == Rider || v.kind == Scout)) score += 280;
            if (u.kind == Shield && (v.kind == Archer || v.kind == Rider)) score += 220;
            if ((u.kind == Archer || u.kind == Rider || u.kind == Gunner) && (v.kind == Spear || v.kind == Sapper)) score += 170;
            if (u.kind == Knight && (v.kind == Archer || v.kind == Gunner || v.kind == Medic || v.kind == Ballista || v.kind == Trebuchet)) score += 180;
            if (threat) score += std::max(0, 35 - distance(v.pos, home)) * 30;
            if (v.kind == Scout) score -= threat ? 400 : 150;
            if (u.kind == Scout) score -= 180;
            if (score > bestScore) { bestScore = score; targetUnit = &v; targetBuilding = nullptr; }
        }
        if (!targetUnit) for (const auto& b : o.buildings) {
            if (b.team == o.me || b.hp <= 0 || u.kind == Medic) continue;
            int d = distance(u.pos, b.pos);
            if (d > aggro + 3) continue;
            int score = 120 - d * 9 - b.hp / 30 + (b.kind == Base ? 20 : 0);
            if (score > bestScore) { bestScore = score; targetBuilding = &b; targetUnit = nullptr; }
        }

        bool defendingSite = !threat && strategicSite >= 0 && o.sites[strategicSite].owner == o.me;
        if (defendingSite && guardGoal < 0) { targetUnit = nullptr; targetBuilding = nullptr; }
        bool baseUnit = endgamePush && guardGoal < 0 && (o.round >= 750 || u.id % 4 != 0);
        if (baseUnit) { targetUnit = nullptr; targetBuilding = nullptr; }
        int unitSite = strategicSite;
        if (o.alive.size() > 2 && (u.kind == Scout || army >= 6) && strategicSite >= 0 && o.sites[strategicSite].owner != o.me && guardGoal < 0 && u.id % 3 != 0) {
            int wanted = u.id % 3 - 1, seen = 0;
            for (int i = 0; i < int(o.sites.size()); ++i) {
                if (i == strategicSite || o.sites[i].owner == o.me) continue;
                if (seen == wanted) { unitSite = i; break; }
                ++seen;
            }
        }
        int goal = strategic, stop = 1;
        if (unitSite != strategicSite) goal = closestSitePos(o, o.sites[unitSite], u.pos);
        if (guardGoal >= 0) {
            goal = guardGoal;
            stop = 1;
            if (distance(u.pos, goal) <= 2) { reserved[u.pos] = u.id; continue; }
        } else if (targetUnit || targetBuilding) {
            goal = targetUnit ? targetUnit->pos : targetBuilding->pos;
            stop = range + (targetBuilding ? radius(targetBuilding->kind) : 0);
            if (u.kind == Trebuchet) stop = 7;
            stop = std::max(1, stop);
        } else if (allSitesSafe || baseUnit) {
            goal = nearestEnemyBase(o, u.pos);
            if (goal < 0) goal = strategic;
            stop = u.kind == Trebuchet ? 7 : std::max(2, range + 1);
        } else if (unitSite >= 0) {
            const Site& s = o.sites[unitSite];
            goal = closestSitePos(o, s, u.pos);
            stop = u.kind == Medic ? 3 : (u.kind == Trebuchet ? 7 : (u.kind == Ballista ? 5 : (u.kind == Gunner ? 4 : 2)));
            if (army >= 18 && u.kind != Medic && u.kind != Trebuchet && u.kind != Ballista && u.kind != Gunner && u.id % 3 == 2) stop = 3;
            int dSite = distance(u.pos, goal);
            if (dSite <= stop && (u.kind != Trebuchet || dSite >= 4)) {
                reserved[u.pos] = u.id;
                continue;
            }
            if (u.kind == Trebuchet && dSite < 4) {
                int bestPos = u.pos, bestDistance = dSite;
                for (int n : neighbors(u.pos)) {
                    if (!passable[n] || reserved[n] >= 0 || (occupied[n] >= 0 && !vacated[n])) continue;
                    if (distance(n, goal) > bestDistance) { bestDistance = distance(n, goal); bestPos = n; }
                }
                if (bestPos != u.pos) {
                    c.step(u.id, bestPos);
                    reserved[bestPos] = u.id;
                    vacated[u.pos] = true;
                    continue;
                }
            }
        }
        if (u.kind == Scout) {
            const Unit* danger = nullptr;
            for (const auto& v : o.units) if (v.team != o.me && distance(u.pos, v.pos) <= 4) { danger = &v; break; }
            if (danger) { goal = home; stop = 5; }
        }
        if (u.kind == Medic && !targetUnit && !targetBuilding) stop = std::max(stop, 3);
        if (goal < 0 || distance(u.pos, goal) <= stop) { reserved[u.pos] = u.id; continue; }

        int p1, p2;
        bool two = fast(u.kind);
        if (!route(o, u.pos, goal, stop, two, p1, p2)) { reserved[u.pos] = u.id; continue; }
        auto enterable = [&](int p) {
            return valid(p) && reserved[p] < 0 && (occupied[p] < 0 || (occupied[p] >= 0 && vacated[p]));
        };
        if (p2 >= 0 && !enterable(p2)) p2 = -1;
        if (!enterable(p1)) { reserved[u.pos] = u.id; continue; }
        int after = p2 >= 0 ? p2 : p1;
        int targetPos = targetUnit ? targetUnit->pos : (targetBuilding ? targetBuilding->pos : -1);
        int targetId = targetUnit ? targetUnit->id : (targetBuilding ? targetBuilding->id : -1);
        int targetRadius = targetBuilding ? radius(targetBuilding->kind) : 0;
        if (targetId >= 0 && u.kind == Knight && distance(after, targetPos) <= 1 + targetRadius) {
            c.step_attack(u.id, p1, targetId, p2);
        } else if (targetId >= 0 && u.kind == Rider && distance(p1, targetPos) <= range + targetRadius) {
            c.step_attack(u.id, p1, targetId);
            p2 = -1;
        } else {
            c.step(u.id, p1, p2);
        }
        reserved[p1] = u.id;
        if (p2 >= 0) reserved[p2] = u.id;
        vacated[u.pos] = true;
    }
    c.think("r" + std::to_string(o.round) + " m" + std::to_string(o.money) + " a" + std::to_string(army) + " s" + std::to_string(strategicSite));
}
