#include "arena_sdk.hpp"
#include <cmath>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <numeric>

using namespace arena;

struct Bot {
    const Obs* o = nullptr;
    Commands* c = nullptr;
    std::vector<uint8_t> vis, block, claimed;
    std::vector<int> occ, danger;
    std::unordered_map<int, std::vector<int>> bfsCache;
    std::unordered_map<long long, int> badUntil;
    std::vector<Order> lastOrders;
    std::vector<Unit> myU, enU;
    std::vector<Building> myB, enB;
    std::vector<int> myBasePos, enBasePos;
    std::vector<uint8_t> enNearBuilding;
    int plannedPop = 0, reservedMoney = 0;
    std::vector<std::pair<int,int>> plannedSites; // pos, kind
    std::vector<int> plannedOres;
    bool advancing = true;
    int rallyStartRound = 0;
    int colPool = 70;
    int trainWaitTurns = 0;
    int saveMode = 0, saveTech = -1;
    int baseAlertUntil = 0;
    int lastBaseThreatPos = -1;
    int prevBaseHpSum = -1, lastBaseDamageRound = -100;
    int targetBasePos = -1;
    int mainSiteIdx = -1;
    int lastSiteSwitch = 0;
    std::unordered_map<int, int> persistGarrison; // unitId -> anchor pos

    static bool land(char t) { return t == '.' || t == '^'; }

    int footprintR(int kind) const { return radius(kind); }

    void init(const Obs& obs, Commands& cmds) {
        o = &obs; c = &cmds;
        vis.assign(2500, 0);
        for (int p : o->visible) if (valid(p)) vis[p] = 1;
        occ.assign(2500, -1);
        block.assign(2500, 0);
        danger.assign(2500, 0);
        claimed.assign(2500, 0);
        bfsCache.clear();
        myU.clear(); enU.clear(); myB.clear(); enB.clear();
        myBasePos.clear(); enBasePos.clear();
        for (int p = 0; p < 2500; ++p) if (!walkableTerrain(o->tiles[p])) block[p] = 1;
        for (size_t i = 0; i < o->bases.size(); ++i) {
            int bp = o->bases[i];
            bool al = i < o->alive.size() ? o->alive[i] != 0 : true;
            if (al) {
                block[bp] = 1;
                for (int nb : neighbors(bp)) block[nb] = 1;
            }
        }
        int stamp = 0;
        static std::vector<int> dq(2500, 0), qq(2500);
        for (auto& u : o->units) {
            if (!valid(u.pos)) continue;
            occ[u.pos] = u.id;
            if (u.team == o->me) myU.push_back(u);
            else {
                enU.push_back(u);
                int r = (u.kind == Knight || u.kind == Rider) ? 4 : (ranges[u.kind] + 2);
                stamp++;
                int qh = 0, qt = 0;
                qq[qt++] = u.pos; dq[u.pos] = stamp;
                std::vector<int> distq(1, 0);
                while (qh < qt) {
                    int p = qq[qh];
                    int pd = distq[qh++];
                    danger[p] += (u.kind == Gunner || u.kind == Ballista || u.kind == Trebuchet) ? 4 : 2;
                    if (pd >= r) continue;
                    for (int n : neighbors(p)) if (dq[n] != stamp && !block[n]) {
                        dq[n] = stamp; qq[qt] = n; distq.push_back(pd + 1); qt++;
                    }
                }
            }
        }
        for (auto& b : o->buildings) {
            if (b.hp <= 0) continue;
            if (b.team == o->me) {
                myB.push_back(b);
                if (b.kind == Base) myBasePos.push_back(b.pos);
            } else {
                enB.push_back(b);
                if (b.kind == Base) enBasePos.push_back(b.pos);
            }
            if (!(b.team == o->me && b.kind == Wall && b.left == 0)) {
                int r = radius(b.kind);
                for (int p = 0; p < 2500; ++p) if (distance(p, b.pos) <= r) block[p] = 1;
            }
        }
        // Re-mark base zones (buildings loop doesn't change them, only ensures consistency)
        enNearBuilding.assign(myU.size(), 0);

        if (!o->issues.empty() && !lastOrders.empty()) {
            for (auto& is : o->issues) {
                if (is.index >= 0 && is.index < (int)lastOrders.size()) {
                    Problem r = is.reason;
                    if (r == Problem::Superseded || r == Problem::Stopped) continue;
                    const Order& od = lastOrders[is.index];
                    if (od.op == 4) {
                        for (int p = 0; p < 2500; ++p)
                            if (valid(p) && distance(p, od.b) <= radius(od.a))
                                badUntil[(long long)od.a * 10000 + p] = o->round + 60;
                    }
                }
            }
        }
        plannedPop = 0; reservedMoney = 0; plannedSites.clear(); plannedOres.clear();
        lastOrders.clear();
    }

    bool isRangedKind(int k) const {
        return k == Archer || k == Rider || k == Gunner || k == Ballista || k == Trebuchet;
    }

    const std::vector<int>& bfs(int goal, int rad = 0) {
        int key = goal * 4 + std::min(3, rad);
        auto it = bfsCache.find(key);
        if (it != bfsCache.end()) return it->second;
        if (bfsCache.size() >= 60) bfsCache.clear();
        std::vector<int> d(2500, -1);
        std::queue<int> q;
        if (valid(goal)) {
            d[goal] = 0; q.push(goal);
            while (!q.empty()) {
                int p = q.front(); q.pop();
                for (int n : neighbors(p)) {
                    if (d[n] != -1) continue;
                    if (block[n] && distance(n, goal) > rad) continue;
                    d[n] = d[p] + 1;
                    q.push(n);
                }
            }
        }
        return bfsCache.emplace(key, std::move(d)).first->second;
    }

    bool lineClear(int a, int b) const {
        int d = distance(a, b);
        if (d <= 1) return true;
        int ax1 = axial(a), z1 = a / 50, ax2 = axial(b), z2 = b / 50;
        for (int i = 1; i < d; ++i) {
            double t = double(i) / d;
            int x = int(std::floor(ax1 + (ax2 - ax1) * t + 0.5));
            int z = int(std::floor(z1 + (z2 - z1) * t + 0.5));
            int col = x + z / 2;
            int p = z * 50 + col;
            if (!valid(p)) continue;
            char ch = o->tiles[p];
            if (ch == '#') return false;
            if (ch == 'T' && o->tiles[a] != '^' && o->tiles[b] != '^' && d > 3) return false;
        }
        return true;
    }

    int urange(const Unit& u) const {
        int r = ranges[u.kind];
        if ((u.kind == Archer || u.kind == Rider || u.kind == Gunner) && (o->mask & (1 << Powder))) r += 1;
        return r;
    }

    bool passStep(int p, int selfId = -1) const {
        if (!valid(p) || block[p]) return false;
        if (occ[p] != -1 && occ[p] != selfId) return false;
        return true;
    }

    bool canContinue(int first, int second) const {
        if (!passStep(first) || !passStep(second)) return false;
        if (distance(first, second) != 1) return false;
        char t = o->tiles[first];
        if (t == '~' || t == 'T') return false;
        for (auto& b : myB) if (b.kind == Wall && b.left == 0 && b.pos == first) return false;
        return true;
    }

    // Move unit u along BFS gradient toward goal. Returns true if step command issued.
    bool moveTo(const Unit& u, int goal, int stopD, int goalRad = 0, int fearPos = -1) {
        if (!valid(goal)) return false;
        const auto& dm = bfs(goal, goalRad);
        int cd = dm[u.pos] >= 0 ? dm[u.pos] : distance(u.pos, goal);
        if (cd <= stopD && fearPos < 0) return false;
        bool fastU = fast(u.kind);
        int bestN = -1, bestN2 = -1;
        double bestScore = 1e18;
        for (int n : neighbors(u.pos)) {
            if (!passStep(n, u.id) || claimed[n] > 0) continue;
            int nd = dm[n] >= 0 ? dm[n] : (distance(n, goal) + 40);
            if (fearPos < 0 && cd <= stopD && nd >= cd && u.stationary < 3) continue;
            double sc = nd * 12.0 + distance(n, goal) * 0.3;
            if (fearPos >= 0) {
                int fd = distance(n, fearPos);
                if (fd < 3) sc += (4 - fd) * 45.0;
            }
            char t = o->tiles[n];
            if (t == '~') sc += 5;
            sc += ((u.id * 131 + n * 17) % 13) * 0.35 + (u.stationary > 3 ? ((u.id + n + o->round) % 7) * 0.4 : 0);
            // Prefer immediate 2nd step when beneficial for fast units
            int n2 = -1;
            if (fastU) {
                double best2 = sc;
                for (int m : neighbors(n)) {
                    if (!canContinue(n, m) || m == u.pos || claimed[m] > 0) continue;
                    int md = dm[m] >= 0 ? dm[m] : (distance(m, goal) + 40);
                    double sc2 = md * 12.0 + distance(m, goal) * 0.3 + 1.5;
                    if (fearPos >= 0 && distance(m, fearPos) < 3) sc2 += 120;
                    if (sc2 < best2 - 4.0) { best2 = sc2; n2 = m; }
                }
                if (n2 >= 0) sc = best2 - 6.0; // small bonus for 2-step path efficiency
            }
            if (sc < bestScore) { bestScore = sc; bestN = n; bestN2 = n2; }
        }
        if (bestN < 0) return false;
        if (bestN2 >= 0) { c->step(u.id, bestN, bestN2); claimed[bestN]++; claimed[bestN2]++; }
        else { c->step(u.id, bestN); claimed[bestN]++; }
        return true;
    }

    int bdist(int p, const Building& b) const {
        return std::max(0, distance(p, b.pos) - radius(b.kind));
    }

    // Pick best attack target currently in range. Returns 0 none, 1 unit (outUnit), 2 building (outB index).
    int pickInRange(const Unit& u, int& outUnitId, int& outBIdx, bool preferBuildings) const {
        int r = urange(u);
        int minR = u.kind == Trebuchet ? 4 : 1;
        double bestU = -1e9, bestB = -1e9;
        int bu = -1, bb = -1;
        int power = combatPower(u.kind, o->mask);
        for (size_t i = 0; i < enU.size(); ++i) {
            const Unit& t = enU[i];
            int d = distance(u.pos, t.pos);
            if (d < minR || d > r) continue;
            if (!lineClear(u.pos, t.pos)) continue;
            double sc = 30.0;
            if (isRangedKind(u.kind)) {
                int dmg = counterDamage(u.kind, t.kind, power);
                sc += dmg * 2.0;
                if (dmg > power) sc += 25;
                sc += std::min(t.hp, dmg) * 0.6;
            } else {
                int dmg = counterDamage(u.kind, t.kind, power);
                sc += dmg * 2.0 + std::min(t.hp, dmg) * 0.5;
            }
            if (t.kind == Trebuchet || t.kind == Ballista) sc += 45;
            if (t.kind == Gunner || t.kind == Medic) sc += 30;
            if (t.kind == Archer || t.kind == Rider) sc += 12;
            if (t.hp < 40) sc += 25;
            if (sc > bestU) { bestU = sc; bu = t.id; }
        }
        for (size_t i = 0; i < enB.size(); ++i) {
            const Building& b = enB[i];
            if (b.hp <= 0) continue;
            int d = bdist(u.pos, b);
            if (d < minR || d > r) continue;
            if (!lineClear(u.pos, b.pos)) continue;
            double sc = 20.0;
            int dmg = power;
            if (u.kind == Archer || u.kind == Rider) dmg /= 2;
            if (u.kind == Gunner) dmg = power * 3 / 4;
            if (u.kind == Sapper) dmg = 54;
            if (u.kind == Ballista) dmg = 84 * ((o->mask & (1 << Powder)) ? 12 : 10) / 10;
            if (u.kind == Trebuchet) dmg = 210 * ((o->mask & (1 << Powder)) ? 12 : 10) / 10;
            sc += dmg * 0.9;
            if (b.kind == Tower || b.kind == Castle || b.kind == Cannon) sc += 30;
            if (b.kind == Collector) sc += 25;
            if (b.kind == Base) sc += 15;
            if (preferBuildings) sc += 70;
            if (sc > bestB) { bestB = sc; bb = (int)i; }
        }
        bool useU = bu >= 0;
        if (bb >= 0 && (bu < 0 || (preferBuildings && bestB >= bestU * 0.75) || bestB > bestU * 1.25)) useU = false;
        if (useU) { outUnitId = bu; outBIdx = -1; return 1; }
        if (bb >= 0) { outUnitId = -1; outBIdx = bb; return 2; }
        return 0;
    }

    // Find nearest enemy unit threatening our buildings or near given pos
    int nearestEnemyUnit(int p, int maxD) const {
        int best = -1, bd = maxD + 1;
        for (const auto& e : enU) {
            int d = distance(p, e.pos);
            if (d < bd) { bd = d; best = e.pos; }
        }
        return best >= 0 ? bd : -1;
    }

    const Unit* findEnemyById(int id) const {
        for (const auto& e : enU) if (e.id == id) return &e;
        return nullptr;
    }

    // Defensive threat: enemy unit near own buildings. Returns enemy pos or -1, sets severity.
    int defenseThreat(int& sev) const {
        sev = 0;
        long long sx = 0, sz = 0, wsum = 0;
        int nearBaseCount = 0;
        for (const auto& e : enU) {
            int localScore = 0;
            for (const auto& b : myB) {
                if (b.hp <= 0) continue;
                int d = bdist(e.pos, b);
                if (d <= 10) {
                    int w = b.kind == Base ? 6 : (b.kind == Collector ? 2 : 2);
                    if (b.kind == Base && d <= 11) nearBaseCount++;
                    localScore += w * (11 - std::max(0, d)) / 5;
                }
            }
            if (localScore > 0) {
                sev++;
                int w = localScore * (2 + attackPower[e.kind] / 10);
                sx += (long long)axial(e.pos) * w; sz += (long long)(e.pos / 50) * w; wsum += w;
            }
        }
        if (!wsum || (!nearBaseCount && sev < 2)) return -1;
        int ax = (int)(sx / wsum), z = (int)(sz / wsum);
        int p = z * 50 + ax + z / 2;
        return valid(p) ? p : -1;
    }

    void runCombatUnit(const Unit& u, int goalPos, bool isGarrison, int shrineAnchor, int defPos) {
        if (u.kind == Medic) {
            // Heal passively when wounded allies nearby; else move to wounded / army
            const Unit* bestW = nullptr;
            int bestMissing = 0;
            for (const auto& a : myU) {
                if (a.id == u.id || a.kind == Medic) continue;
                int mx = veteranStat(a.kind, health[a.kind], o->mask);
                if (a.kind == Base) continue;
                int miss = mx - a.hp;
                if (miss <= 0) continue;
                int d = distance(u.pos, a.pos);
                if (d <= 2 && miss > bestMissing) { bestMissing = miss; bestW = &a; }
            }
            if (bestW) { c->hold(u.id); return; }
            int targetPos = -1, bd = 999;
            for (const auto& a : myU) {
                if (a.id == u.id || a.kind == Medic) continue;
                int mx = veteranStat(a.kind, health[a.kind], o->mask);
                int miss = mx - a.hp;
                int d = distance(u.pos, a.pos);
                if (miss > 15 && d < bd && d < 20) { bd = d; targetPos = a.pos; }
            }
            if (targetPos >= 0) { moveTo(u, targetPos, 2); return; }
            if (goalPos >= 0) moveTo(u, goalPos, 3);
            return;
        }

        // Local defense override: fight threat if close enough
        int engageGoal = -1, engageStop = 1, engageRad = 0;
        if (defPos >= 0 && distance(u.pos, defPos) <= 24) {
            engageGoal = defPos;
        }

        // Check targets currently in range (focus fire)
        int tUid = -1, tBIdx = -1;
        bool siegePref = (u.kind == Ballista || u.kind == Trebuchet || u.kind == Sapper);
        int got = pickInRange(u, tUid, tBIdx, siegePref);

        int rng = urange(u);
        if (u.kind == Knight) {
            // Charge after movement if enemy reachable
            int targetPos = -1;
            int bestScore = -1;
            for (const auto& e : enU) {
                int d = distance(u.pos, e.pos);
                if (d > 4 || d < 1) continue;
                int sc = 100 - d * 15 + (e.kind == Archer || e.kind == Gunner || e.kind == Ballista || e.kind == Trebuchet || e.kind == Medic ? 30 : 0);
                if (sc > bestScore) { bestScore = sc; targetPos = e.pos; }
            }
            if (targetPos >= 0 && got == 0) {
                // Try step 1 or 2 to adjacent then mobile attack
                int n1 = -1, n2 = -1;
                for (int a : neighbors(u.pos)) {
                    if (!passStep(a, u.id)) continue;
                    if (distance(a, targetPos) == 1) { n1 = a; break; }
                    for (int b : neighbors(a)) if (canContinue(a, b) && distance(b, targetPos) == 1) { n1 = a; n2 = b; }
                    if (n1 >= 0) break;
                }
                if (n1 >= 0) {
                    if (n2 >= 0) c->step_attack(u.id, n1, targetPos, n2);
                    else c->step_attack(u.id, n1, targetPos);
                    claimed[n1]++; if (n2 >= 0) claimed[n2]++;
                    return;
                }
            }
        }

        // Rider mobile shot after 1 step
        if (u.kind == Rider && got == 0) {
            int targetPos = -1, bd = 99;
            for (const auto& e : enU) {
                int d = distance(u.pos, e.pos);
                if (d < bd && d <= rng + 2) { bd = d; targetPos = e.pos; }
            }
            if (targetPos < 0 && !enB.empty()) {
                for (const auto& b : enB) { int d = bdist(u.pos, b); if (d < bd) { bd = d; targetPos = b.pos; } }
            }
            if (targetPos >= 0) {
                int bn = -1, bdAfter = 99;
                for (int n : neighbors(u.pos)) {
                    if (!passStep(n, u.id) || claimed[n] > 0) continue;
                    int da = distance(n, targetPos);
                    if (da <= rng && da >= 1 && da < bdAfter && danger[n] < danger[u.pos] + 3) { bdAfter = da; bn = n; }
                }
                if (bn >= 0) {
                    c->step_attack(u.id, bn, findNearestEnemyIdNear(targetPos));
                    claimed[bn]++;
                    return;
                }
            }
        }

        if (got == 1) {
            c->attack(u.id, tUid);
            // Ranged kiting: if enemy melee adjacent and we are not holding a shrine, step back sometimes? Keep firing instead.
            return;
        }
        if (got == 2) {
            c->attack(u.id, enB[tBIdx].id);
            return;
        }

        // Shrine objective discipline: stand inside radius 2 to tick capture; don't chase far off anchor
        int shrObj = -1;
        if (shrineAnchor >= 0) shrObj = shrineAnchor;
        else for (const auto& s : o->sites) if (goalPos == s.pos || (s.second >= 0 && goalPos == s.second)) shrObj = goalPos;
        if (shrObj >= 0) {
            int ad = distance(u.pos, shrObj);
            int chasePos = -1, bestSc = 1e9;
            for (const auto& e : enU) {
                int dSelf = distance(u.pos, e.pos);
                int dAnc = distance(e.pos, shrObj);
                if (ad <= 2) {
                    // In zone: melee only swats very close nearby enemies; ranged stays put
                    if (isRangedKind(u.kind)) continue;
                    if (dSelf <= 4 && dAnc <= 4) {
                        int sc = dSelf * 10 + dAnc * 3;
                        if (sc < bestSc) { bestSc = sc; chasePos = e.pos; }
                    }
                } else {
                    // Approaching: clear close blockers only
                    if (dSelf <= 4 || dAnc <= 3) {
                        int sc = dSelf * 10 + (u.kind == Knight ? 0 : 0);
                        if (sc < bestSc) { bestSc = sc; chasePos = e.pos; }
                    }
                }
            }
            if (chasePos >= 0) {
                moveTo(u, chasePos, 1, 0);
                return;
            }
            if (ad <= 2) return; // remain in capture radius, auto-attack handles targets in range
            moveTo(u, shrObj, 2, 0);
            return;
        }

        // No target currently in range: actively hunt nearby visible enemies rather than standing under fire
        int acq = isRangedKind(u.kind) ? std::max(rng + 4, 9) : 9;
        if (u.kind == Ballista || u.kind == Trebuchet) acq = 13;
        if (defPos >= 0) acq = std::max(acq, 9);
        int bestEnemyPos = -1, bestUnitScore = 1e9;
        for (const auto& e : enU) {
            int dSelf = distance(u.pos, e.pos);
            if (dSelf > acq) continue;
            if (isGarrison && shrineAnchor >= 0) {
                if (distance(e.pos, shrineAnchor) > 6 || distance(u.pos, shrineAnchor) > 4) continue;
            }
            double sc = dSelf * 10.0;
            if (u.kind == Spear && (e.kind == Knight || e.kind == Rider || e.kind == Scout)) sc -= 35;
            if (u.kind == Shield && (e.kind == Archer || e.kind == Rider)) sc -= 30;
            if (u.kind == Knight && (e.kind == Archer || e.kind == Gunner || e.kind == Ballista || e.kind == Trebuchet || e.kind == Medic)) sc -= 30;
            if (e.kind == Archer || e.kind == Gunner) sc -= 8;
            if (e.hp < 35) sc -= 15;
            if (sc < bestUnitScore) { bestUnitScore = sc; bestEnemyPos = e.pos; }
        }
        if (bestEnemyPos >= 0) {
            int minR = u.kind == Trebuchet ? 5 : (isRangedKind(u.kind) ? std::max(1, rng - 1) : 1);
            moveTo(u, bestEnemyPos, minR, 0);
            return;
        }

        if (isGarrison && shrineAnchor >= 0) {
            int ad = distance(u.pos, shrineAnchor);
            if (ad <= 2) return;
            moveTo(u, shrineAnchor, 1, 0);
            return;
        }

        if (engageGoal >= 0) {
            int stopD = isRangedKind(u.kind) ? std::max(1, rng - 1) : 1;
            moveTo(u, engageGoal, stopD, 0);
            return;
        }

        // Follow strategic goal. Distinguish enemy building target vs shrine vs point
        if (goalPos < 0) { c->hold(u.id); return; }
        for (const auto& s : o->sites) if (s.pos == goalPos || s.second == goalPos) {
            if (distance(u.pos, goalPos) <= 2) return; // stand inside capture radius
            moveTo(u, goalPos, 2, 0);
            return;
        }
        int stopD = isRangedKind(u.kind) ? std::max(1, rng - 1) : 1;
        int goalRad = 0;
        bool isBld = false;
        for (const auto& b : enB) if (b.pos == goalPos) { isBld = true; goalRad = radius(b.kind); break; }
        for (int bp : o->bases) if (bp == goalPos) { isBld = true; goalRad = 1; }
        if (isBld) stopD = isRangedKind(u.kind) ? (rng + goalRad - 1) : (rng + goalRad);
        moveTo(u, goalPos, stopD, goalRad);
    }

    int findNearestEnemyIdNear(int pos) const {
        int best = -1, bd = 999;
        for (const auto& e : enU) {
            int d = distance(pos, e.pos);
            if (d < bd) { bd = d; best = e.id; }
        }
        if (best >= 0) return best;
        for (const auto& b : enB) {
            int d = bdist(pos, b);
            if (d < bd) { bd = d; best = b.id; }
        }
        return best >= 0 ? best : -1;
    }

    bool canPlace(int k, int p, int ore = -1) const {
        if (k <= Base || !o->unlocked(k) || !valid(p)) return false;
        auto itBad = badUntil.find((long long)k * 10000 + p);
        if (itBad != badUntil.end() && itBad->second > o->round) return false;
        int r = radius(k);
        auto landF = [&](int i) { return o->tiles[i] == '.' || o->tiles[i] == '^'; };
        if (!landF(p)) return false;
        if (r && (neighbors(p).size() != 6 || !std::all_of(neighbors(p).begin(), neighbors(p).end(), landF))) return false;
        for (auto& s : o->sites) if (distance(p, s.pos) <= 1 + r || (s.second >= 0 && distance(p, s.second) <= 1 + r)) return false;
        if (k == Collector) {
            if (!valid(ore) || distance(p, ore) != 1) return false;
            bool okOre = false;
            for (auto& m : o->ores) if (m.pos == ore && m.left != 0 && m.owner < 0) okOre = true;
            if (!okOre) return false;
            for (int po : plannedOres) if (po == ore) return false;
        } else if (ore != -1) return false;
        for (auto& u : o->units) if (distance(p, u.pos) <= r) return false;
        for (auto& ps : plannedSites) {
            int gap = distance(p, ps.first) - r - radius(ps.second);
            if (gap <= int(r || radius(ps.second))) return false;
        }
        bool inRange = false;
        for (auto& b : o->buildings) {
            if (b.hp <= 0) continue;
            int gap = distance(p, b.pos) - r - radius(b.kind);
            if (gap <= int(r || radius(b.kind)) || (k == Collector && ore == b.ore)) return false;
            if (b.team != o->me) { if (gap <= (b.kind == Wall ? 3 : 9)) return false; }
            else if (!b.left && extends(b.kind) && gap <= 5) inRange = true;
        }
        return inRange;
    }

    void reserveBuild(int k, int p, int ore) {
        c->build(k, p, ore);
        reservedMoney += prices[k];
        plannedSites.push_back({p, k});
        if (k == Collector) plannedOres.push_back(ore);
    }

    int findBuildingSite(int k, int anchor, bool preferNearAnchor = true, int minEnemyDist = 0) const {
        int best = -1;
        double bestSc = 1e18;
        int r = radius(k);
        for (int p = 0; p < 2500; ++p) {
            char t = o->tiles[p];
            if (t != '.' && t != '^') continue;
            if (r && (neighbors(p).size() != 6)) continue;
            if (!canPlace(k, p)) continue;
            double sc = preferNearAnchor ? distance(p, anchor) * 3.0 : -distance(p, anchor) * 1.0;
            int minED = 999;
            for (const auto& e : enB) minED = std::min(minED, distance(p, e.pos) - radius(e.kind));
            for (const auto& e : enU) minED = std::min(minED, distance(p, e.pos));
            if (minED < minEnemyDist) sc += (minEnemyDist - minED) * 15.0;
            if (t == '^') sc -= 2;
            sc += (p % 7) * 0.2;
            if (sc < bestSc) { bestSc = sc; best = p; }
        }
        return best;
    }

    int findCollectorSite(int& bestOre, int targetMaxDistFromBase) const {
        int basePos = myBasePos.empty() ? (o->bases.empty() ? 1250 : o->bases[o->me]) : myBasePos[0];
        double bestSc = 1e18;
        bestOre = -1;
        for (const auto& m : o->ores) {
            if (!valid(m.pos) || m.left == 0 || m.owner >= 0) continue;
            if (m.left >= 0 && m.left < 60) continue;
            bool dup = false;
            for (int po : plannedOres) if (po == m.pos) dup = true;
            if (dup) continue;
            int bd = distance(m.pos, basePos);
            if (bd > targetMaxDistFromBase) continue;
            int minEnemyBase = 999;
            for (int eb : enBasePos) minEnemyBase = std::min(minEnemyBase, distance(m.pos, eb));
            if (minEnemyBase < 10) continue;
            int nearDanger = danger[m.pos];
            bool rich = o->tiles[m.pos] == '*';
            for (int p : neighbors(m.pos)) {
                if (!canPlace(Collector, p, m.pos)) continue;
                double sc = distance(p, basePos) * 4.0 - (rich ? 70.0 : 0.0) + nearDanger * 4.0;
                if (minEnemyBase < 18) sc += (18 - minEnemyBase) * 8.0;
                if (sc < bestSc) { bestSc = sc; bestOre = m.pos; }
            }
        }
        if (bestOre < 0) return -1;
        for (int p : neighbors(bestOre)) if (canPlace(Collector, p, bestOre)) {
            // Return the best tile consistent with score
        }
        int bestP = -1; double bs = 1e18;
        for (int p : neighbors(bestOre)) if (canPlace(Collector, p, bestOre)) {
            double sc = distance(p, basePos) * 4.0 + danger[p] * 4.0 + (p % 5) * 0.1;
            if (sc < bs) { bs = sc; bestP = p; }
        }
        return bestP;
    }

    int chooseTrainKind(int age, int kindCounts[21], int budget = 99999) const {
        // Enemy composition estimates
        int eCav = 0, eSpear = 0, eShield = 0, eArch = 0, eMech = 0;
        std::unordered_set<int> seenE;
        std::vector<Unit> ePool = enU;
        for (const auto& e : enU) seenE.insert(e.pos);
        for (const auto& m : o->last_seen) {
            if (m.round < o->round - 35 || !seenE.insert(m.pos).second) continue;
            ePool.push_back({m.id, m.team, m.pos, m.kind, m.hp, 0, 0});
        }
        for (const auto& e : ePool) {
            if (e.kind == Knight || e.kind == Rider || e.kind == Scout) eCav++;
            if (e.kind == Spear) eSpear++;
            if (e.kind == Shield) eShield++;
            if (e.kind == Archer) eArch++;
            if (e.kind == Ballista || e.kind == Trebuchet || e.kind == Gunner) eMech++;
        }
        struct Cand { int k; double w; };
        std::vector<Cand> list;
        if (age == 1) {
            double wS = 0.25 + std::min(0.15, eCav * 0.015), wSh = 0.42 + std::min(0.15, eArch * 0.015), wA = 0.30;
            double sum = wS + wSh + wA; wS /= sum; wSh /= sum; wA /= sum;
            int total = std::max(1, kindCounts[Spear] + kindCounts[Shield] + kindCounts[Archer]);
            list.push_back({Spear, 100.0 * (wS - (double)kindCounts[Spear] / total)});
            list.push_back({Shield, 100.0 * (wSh - (double)kindCounts[Shield] / total)});
            list.push_back({Archer, 100.0 * (wA - (double)kindCounts[Archer] / total) + 3.0});
            if (kindCounts[Scout] < 1 && o->round < 100) list.push_back({Scout, 14.0});
            if (o->round > 120 && kindCounts[Medic] < 1 && total > 18) list.push_back({Medic, 10.0});
        } else if (age == 2) {
            double wK = 0.30 + std::min(0.10, eArch * 0.012) - std::min(0.12, eSpear * 0.012);
            double wSp = 0.16 + std::min(0.20, eCav * 0.025);
            double wR = 0.08, wA = 0.26 + std::min(0.14, eSpear * 0.015), wSh = 0.20 + std::min(0.08, eArch * 0.01);
            wK = std::max(0.12, wK);
            double sum = wK + wR + wA + wSp + wSh;
            wK /= sum; wR /= sum; wA /= sum; wSp /= sum; wSh /= sum;
            int total = std::max(1, kindCounts[Knight] + kindCounts[Rider] + kindCounts[Archer] + kindCounts[Spear] + kindCounts[Shield]);
            list.push_back({Knight, 100.0 * (wK - (double)kindCounts[Knight] / total) + 4.0});
            list.push_back({Rider, 100.0 * (wR - (double)kindCounts[Rider] / total)});
            list.push_back({Archer, 100.0 * (wA - (double)kindCounts[Archer] / total)});
            list.push_back({Spear, 100.0 * (wSp - (double)kindCounts[Spear] / total)});
            list.push_back({Shield, 100.0 * (wSh - (double)kindCounts[Shield] / total)});
            if (kindCounts[Ballista] < 5) list.push_back({Ballista, 100.0 * (0.08 - (double)kindCounts[Ballista] / std::max(1, total / 4 + kindCounts[Ballista] * 4))});
            if (kindCounts[Medic] < 4) list.push_back({Medic, 100.0 * (0.08 - (double)kindCounts[Medic] / std::max(1, total)) + 3.0});
        } else {
            bool gun = o->unlocked(Gunner);
            int total = std::max(1, kindCounts[Gunner] + kindCounts[Knight] + kindCounts[Rider] + kindCounts[Archer] + kindCounts[Spear] + kindCounts[Shield]);
            if (gun) {
                double wg = 0.28, wk = 0.28, wa = 0.28, ws = 0.16;
                list.push_back({Gunner, 100.0 * (wg - (double)kindCounts[Gunner] / total)});
                list.push_back({Knight, 100.0 * (wk - (double)kindCounts[Knight] / total)});
                list.push_back({Archer, 100.0 * (wa - (double)kindCounts[Archer] / total)});
                list.push_back({Spear, 100.0 * (ws - (double)kindCounts[Spear] / total)});
            } else {
                double wk = 0.38, wr = 0.24, wa = 0.22, ws = 0.16;
                list.push_back({Knight, 100.0 * (wk - (double)kindCounts[Knight] / total)});
                list.push_back({Rider, 100.0 * (wr - (double)kindCounts[Rider] / total)});
                list.push_back({Archer, 100.0 * (wa - (double)kindCounts[Archer] / total)});
                list.push_back({Spear, 100.0 * (ws - (double)kindCounts[Spear] / total)});
            }
            int fullTotal = std::max(1, total + kindCounts[Ballista] + kindCounts[Trebuchet]);
            if (kindCounts[Trebuchet] < 3) list.push_back({Trebuchet, 100.0 * (0.09 - (double)kindCounts[Trebuchet] / fullTotal) + 6.0});
            if (kindCounts[Ballista] < 6) list.push_back({Ballista, 100.0 * (0.08 - (double)kindCounts[Ballista] / fullTotal)});
            if (kindCounts[Medic] < 5) list.push_back({Medic, 100.0 * (0.10 - (double)kindCounts[Medic] / fullTotal) + 4.0});
        }
        int bestK = -1; double bestW = -1e9;
        for (auto& cd : list) {
            int k = cd.k;
            if (!o->unlocked(k) || prices[k] > budget) continue;
            if (k == Gunner && !(o->mask & (1 << Powder))) continue;
            double w = cd.w;
            if (w > bestW) { bestW = w; bestK = k; }
        }
        return bestK;
    }

    void runEconomy(int defSev) {
        int basePos = myBasePos.empty() ? (o->bases.empty() ? 1250 : o->bases[o->me]) : myBasePos[0];
        int barTotal = 0, barDone = 0, colTotal = 0, colActive = 0, casTotal = 0, casDone = 0, acadTotal = 0, acadDone = 0, towTotal = 0;
        for (const auto& b : myB) {
            if (b.kind == Barracks) { barTotal++; if (!b.left) barDone++; }
            if (b.kind == Collector) {
                colTotal++;
                bool active = true;
                for (const auto& m : o->ores) if (m.pos == b.ore) { if (m.left == 0) active = false; break; }
                if (b.left == 0 && active) colActive++;
            }
            if (b.kind == Castle) { casTotal++; if (!b.left) casDone++; }
            if (b.kind == Academy) { acadTotal++; if (!b.left) acadDone++; }
            if (b.kind == Tower) towTotal++;
        }
        auto moneyAvail = [&]() { return o->money - reservedMoney; };

        int nextTech = -1;
        for (int t : {Powder, Veterans, Mining}) if (!(o->mask & (1 << t))) { nextTech = t; break; }

        // Clear completed / invalidated latched saving modes
        if (saveMode == 1 && (o->age != 1 || o->upgrade != 0)) saveMode = 0;
        if (saveMode == 2 && casTotal > 0) saveMode = 0;
        if (saveMode == 3 && (o->age != 2 || o->upgrade != 0 || casDone == 0)) saveMode = 0;
        if (saveMode == 4 && (o->age < 3 || acadTotal > 0)) saveMode = 0;
        if (saveMode == 5 && (o->research >= 0 || nextTech < 0 || saveTech < 0 || (o->mask & (1 << saveTech)) || acadDone == 0)) saveMode = 0;

        // Latch a new saving goal (army thresholds checked only at latch start -> no sawtooth spending)
        if (saveMode == 0) {
            if (o->age == 1 && o->upgrade == 0 && barDone >= 1 && ((int)myU.size() >= 4 || o->round >= 22 || moneyAvail() >= 280)) saveMode = 1;
            else if (o->age >= 2 && casTotal == 0 && ((int)myU.size() >= 15 || moneyAvail() >= 260)) saveMode = 2;
            else if (o->age == 2 && o->upgrade == 0 && casDone >= 1 && ((int)myU.size() >= 18 || o->round >= 165 || moneyAvail() >= 520)) saveMode = 3;
            else if (o->age >= 3 && acadTotal == 0) saveMode = 4;
            else if (o->age >= 3 && acadDone > 0 && o->research < 0 && nextTech >= 0) { saveMode = 5; saveTech = nextTech; }
        }

        int saveFloor = 0;
        if (saveMode == 1) {
            if (moneyAvail() >= 280 && defSev < 6) { c->upgrade(); reservedMoney += 280; saveMode = 0; }
            else saveFloor = 280;
        }

        int maxBar = o->age == 1 ? 3 : (o->age == 2 ? 6 : 7);
        int barTarget = o->age == 1 ? (o->upgrade > 0 ? 2 : 1) : (o->age == 2 ? 3 : 5);
        if (o->age == 1 && o->upgrade > 0 && (int)myU.size() >= 18) barTarget = 3;
        if (o->cap - o->pop <= 6 || (o->age >= 2 && (int)myU.size() >= 26)) barTarget = std::min(maxBar, std::max(barTarget, barTotal + 1));
        if (barTarget > maxBar) barTarget = maxBar;
        while (barTotal < barTarget && moneyAvail() >= 65 + (barTotal >= 2 ? saveFloor : 0)) {
            int p = findBuildingSite(Barracks, basePos, true, 16);
            if (p < 0) break;
            reserveBuild(Barracks, p, -1);
            barTotal++;
        }

        if (saveMode == 2) {
            if (moneyAvail() >= 260 + (defSev >= 5 ? 40 : 0)) {
                int p = findBuildingSite(Castle, basePos, true, 18);
                if (p >= 0) { reserveBuild(Castle, p, -1); casTotal++; saveMode = 0; saveFloor = 0; }
            } else saveFloor = std::max(saveFloor, 260);
        }

        if (saveMode == 3) {
            if (moneyAvail() >= 520 && defSev < 6) { c->upgrade(); reservedMoney += 520; saveMode = 0; saveFloor = 0; }
            else saveFloor = std::max(saveFloor, 520);
        }

        if (saveMode == 4) {
            if (moneyAvail() >= 180 + (defSev >= 5 ? 30 : 0)) {
                int p = findBuildingSite(Academy, basePos, true, 18);
                if (p >= 0) { reserveBuild(Academy, p, -1); acadTotal++; saveMode = 0; saveFloor = 0; }
            } else saveFloor = std::max(saveFloor, 180);
        }

        if (saveMode == 5 && saveTech >= 0 && !(o->mask & (1 << saveTech))) {
            int pr = tech_price(saveTech);
            if (moneyAvail() >= pr && defSev < 8 && o->can_research(saveTech)) {
                c->research(saveTech); reservedMoney += pr; saveMode = 0; saveFloor = 0;
            } else if (defSev < 8) saveFloor = std::max(saveFloor, pr);
        }

        // Active collector economy quota: replace depleted mines with fresh rich mines
        int colTarget = o->age == 1 ? 3 : (o->age == 2 ? 6 : 9);
        while (colActive < colTarget && colTotal < 16) {
            int floorNow = saveFloor;
            if (moneyAvail() < 70 + floorNow) break;
            int orePos = -1;
            int p = findCollectorSite(orePos, 20);
            if (p < 0) p = findCollectorSite(orePos, 30);
            if (p < 0 || orePos < 0) break;
            reserveBuild(Collector, p, orePos);
            colActive++; colTotal++;
        }

        // Extra Castle for defense and double-speed production once core tech path is done
        if (o->age >= 2 && casTotal >= 1 && casTotal < (o->round > 220 ? 3 : 2) && saveMode == 0) {
            if (moneyAvail() >= 340 && defSev < 5) {
                int p = findBuildingSite(Castle, basePos, true, 18);
                if (p >= 0) { reserveBuild(Castle, p, -1); casTotal++; }
            }
        }

        // Military training from remaining funds with budget-aware composition
        int kindCounts[21] = {0};
        for (const auto& u : myU) if (u.kind >= 0 && u.kind <= 20) kindCounts[u.kind]++;
        int currentPop = o->pop + plannedPop;
        int capNow = o->cap;

        int totalQueued = 0;
        for (const auto& b : myB) if (b.kind == Barracks || b.kind == Castle) totalQueued += b.queue;
        int maxQueuedTotal = std::min(12, 4 + (int)myU.size() / 4);

        bool trainedAny = false;
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 1 && (saveFloor > 0 || moneyAvail() < 200)) continue;
            for (const auto& b : myB) {
                if ((b.kind != Barracks && b.kind != Castle) || b.left != 0 || b.hp <= 0) continue;
                int qmax = (pass == 0 ? 2 : 3) + (b.kind == Castle && saveFloor == 0 ? 1 : 0);
                int queued = b.queue;
                int guard = 0;
                while (queued < qmax && guard < 4 && totalQueued < maxQueuedTotal) {
                    guard++;
                    int fl = saveFloor;
                    int budget = moneyAvail() - fl;
                    if (budget < 25) break;
                    // Pure composition pick (without budget) so elite units are saved for, not starved
                    int k = chooseTrainKind(o->age, kindCounts, 99999);
                    if (k < 0) break;
                    if (prices[k] > budget) {
                        // Save a few turns for elite units; if waited long enough buy affordable best
                        if (trainWaitTurns < 5) break;
                        k = chooseTrainKind(o->age, kindCounts, budget);
                        if (k < 0) break;
                    }
                    if (currentPop + weight(k) > capNow) break;
                    c->train(b.id, k);
                    reservedMoney += prices[k];
                    plannedPop += weight(k);
                    currentPop += weight(k);
                    kindCounts[k]++;
                    queued++; totalQueued++; trainedAny = true;
                }
            }
        }
        trainWaitTurns = trainedAny ? 0 : trainWaitTurns + 1;



        if ((defSev >= 2 || o->round > 120 || baseAlertUntil > o->round) && towTotal < 3) {
            if (moneyAvail() >= 110 + saveFloor + (saveFloor > 0 ? 0 : 20)) {
                int p = findBuildingSite(Tower, basePos, true, 0);
                if (p >= 0) { reserveBuild(Tower, p, -1); towTotal++; }
            }
        }
    }

    void runStrategy(int defPos, int defSev) {
        (void)defSev;
        int nSites = (int)o->sites.size();
        std::vector<int> assignedSite(nSites, 0);
        std::unordered_map<int, int> holdAnchor; // unit id -> shrine anchor to hold
        std::unordered_map<int, int> goalOverride; // unit id -> goal pos
        std::unordered_set<int> explorerIds;
        std::unordered_set<int> usedUnit;

        // Choose one explorer scout early
        int explorerId = -1;
        for (const auto& u : myU) if (u.kind == Scout) { explorerId = u.id; break; }
        if (explorerId >= 0) {
            explorerIds.insert(explorerId);
            usedUnit.insert(explorerId);
            int phase = (o->round / 22) % 5;
            int dest = -1;
            if (phase < 3 && nSites > 0) {
                int si = (phase + o->me) % nSites;
                dest = o->sites[si].pos;
            } else if (!o->bases.empty()) {
                int bi = (o->round / 22) % (int)o->bases.size();
                dest = o->bases[bi];
            }
            goalOverride[explorerId] = dest;
        }

        // Persistent garrisons on owned shrines: clean dead ids, keep stable membership (no churn)
        std::unordered_set<int> aliveIds;
        for (const auto& u : myU) aliveIds.insert(u.id);
        for (auto it = persistGarrison.begin(); it != persistGarrison.end();) {
            if (!aliveIds.count(it->first)) it = persistGarrison.erase(it);
            else ++it;
        }
        for (int si = 0; si < nSites; ++si) {
            const auto& s = o->sites[si];
            if (s.owner != o->me) continue;
            int want = (o->bases.size() > 2) ? (o->round < 120 ? 2 : 3) : (o->round < 120 ? 1 : (o->round < 450 ? 2 : 3));
            auto nearAnchor = [&](int pos) { return distance(pos, s.pos) <= 2 || (s.second >= 0 && distance(pos, s.second) <= 2); };
            (void)nearAnchor;
            auto belongsSite = [&](int pos) { return distance(pos, s.pos) <= 8 || (s.second >= 0 && distance(pos, s.second) <= 8); };
            int have = 0;
            for (auto& kv : persistGarrison) if (belongsSite(kv.second)) have++;
            for (int need = have; need < want; ++need) {
                int bestId = -1, bestD = 28; int bestA = s.pos;
                for (const auto& u : myU) {
                    if (persistGarrison.count(u.id) || usedUnit.count(u.id)) continue;
                    if (u.kind == Trebuchet || u.kind == Ballista || u.kind == Medic || u.kind == Scout) continue;
                    int a = s.pos, d = distance(u.pos, s.pos);
                    if (s.second >= 0 && distance(u.pos, s.second) < d) { d = distance(u.pos, s.second); a = s.second; }
                    if (d < bestD) { bestD = d; bestId = u.id; bestA = a; }
                }
                if (bestId >= 0) { persistGarrison[bestId] = bestA; have++; }
            }
        }
        // Prune persistent garrisons on sites no longer owned by us
        for (auto it = persistGarrison.begin(); it != persistGarrison.end();) {
            bool stillOurs = false;
            for (const auto& s : o->sites) if (s.owner == o->me && (distance(it->second, s.pos) <= 6 || (s.second >= 0 && distance(it->second, s.second) <= 6))) stillOurs = true;
            if (!stillOurs) it = persistGarrison.erase(it); else ++it;
        }
        for (const auto& u : myU) if (persistGarrison.count(u.id)) {
            holdAnchor[u.id] = persistGarrison[u.id];
            usedUnit.insert(u.id);
        }

        // Determine main army centroid from unused combat units
        long long sx = 0, sz = 0; int cnt = 0;
        for (const auto& u : myU) {
            if (usedUnit.count(u.id) || u.kind == Medic) continue;
            sx += axial(u.pos); sz += u.pos / 50; cnt++;
        }
        int centroid = -1;
        if (cnt > 0) {
            int ax = (int)(sx / cnt), z = (int)(sz / cnt);
            int col = ax + z / 2;
            int p = z * 50 + col;
            if (valid(p)) centroid = p;
        }
        if (centroid < 0) centroid = !myBasePos.empty() ? myBasePos[0] : 1250;

        int ownedShrines = 0, maxEnemyOwned = 0, leadTeam = -1, bestLeadCnt = -1;
        std::unordered_map<int, int> teamSiteCnt;
        for (const auto& s : o->sites) {
            if (s.owner == o->me) ownedShrines++;
            else if (s.owner >= 0) teamSiteCnt[s.owner]++;
        }
        for (auto& kv : teamSiteCnt) if (kv.second > bestLeadCnt) { bestLeadCnt = kv.second; leadTeam = kv.first; }
        maxEnemyOwned = std::max(0, bestLeadCnt);

        // Enemy base centers from global bases + alive flags (not our own bases)
        std::vector<int> foeBases;
        for (size_t bi = 0; bi < o->bases.size(); ++bi) {
            bool al = bi < o->alive.size() ? o->alive[bi] != 0 : true;
            if (!al) continue;
            int bp = o->bases[bi];
            bool ours = false;
            for (int mb : myBasePos) if (distance(bp, mb) <= 2) ours = true;
            if (!ours && myBasePos.size() < o->bases.size()) foeBases.push_back(bp);
        }
        bool ffaGame = o->bases.size() > 2;
        int strikeBase = -1;
        auto baseStillAlive = [&](int bp) {
            for (int fb : foeBases) if (distance(fb, bp) <= 2) return true;
            return false;
        };
        if (!targetBasePos || !baseStillAlive(targetBasePos)) targetBasePos = -1;
        if (!targetBasePos && !foeBases.empty()) {
            if ((ownedShrines == nSites && nSites > 0) || ((int)myU.size() >= 26 && ownedShrines >= 2 && o->round > 110) || (int)myU.size() >= 45) {
                double bestSc = 1e18;
                for (int bp : foeBases) {
                    int defCount = 0;
                    for (const auto& e : enU) if (distance(e.pos, bp) <= 12) defCount++;
                    double sc = distance(centroid, bp) * 1.5 + defCount * 10.0;
                    if (sc < bestSc) { bestSc = sc; targetBasePos = bp; }
                }
            }
        }
        // Drop siege target only if mobile force collapses and we're not near the target
        if (targetBasePos > 0 && ((o->round >= baseAlertUntil && (int)myU.size() < 8) || (ffaGame && ownedShrines < maxEnemyOwned && maxEnemyOwned >= 2))) targetBasePos = -1;
        if (targetBasePos > 0) strikeBase = targetBasePos;

        int homeBase = !myBasePos.empty() ? myBasePos[0] : (o->bases.empty() ? 1250 : o->bases[o->me]);
        // Check direct threat to our Base building(s)
        int directBaseThreat = -1, directCount = 0, closeCount = 0;
        for (const auto& e : enU) {
            int minD = 999;
            for (int bp : myBasePos) minD = std::min(minD, distance(e.pos, bp));
            if (minD <= 16) directCount++;
            if (minD <= 11) { closeCount++; if (directBaseThreat < 0) directBaseThreat = e.pos; }
        }
        int baseHpNow = 0;
        for (const auto& b : myB) if (b.kind == Base) baseHpNow += b.hp;
        if (prevBaseHpSum >= 0 && baseHpNow < prevBaseHpSum) lastBaseDamageRound = o->round;
        prevBaseHpSum = baseHpNow;
        bool enemyNearBase = false;
        for (const auto& e : enU) for (int bp : myBasePos) if (distance(e.pos, bp) <= 24) enemyNearBase = true;
        bool baseBeingHit = o->round - lastBaseDamageRound <= 3 && enemyNearBase;
        if (baseBeingHit || closeCount >= 3 || directCount >= 5) {
            lastBaseThreatPos = directBaseThreat >= 0 ? directBaseThreat : defPos;
            baseAlertUntil = o->round + (baseBeingHit ? 18 : 12);
        }
        bool baseAlert = o->round < baseAlertUntil && lastBaseThreatPos >= 0;
        bool homeThreat = baseAlert || (defPos >= 0 && distance(defPos, homeBase) <= 15);
        if (baseAlert) defPos = lastBaseThreatPos;

        // Sticky primary shrine target with meatgrinder avoidance and owned-shrine defense priority
        int mainShrineAnchor = -1;
        if (nSites > 0) {
            std::vector<double> sSc(nSites, 1e18);
            std::vector<int> sAnchor(nSites, -1);
            for (int si = 0; si < nSites; ++si) {
                const auto& s = o->sites[si];
                int a = s.pos;
                if (s.second >= 0 && distance(centroid, s.second) < distance(centroid, s.pos)) a = s.second;
                sAnchor[si] = a;
                int eNear = 0, mNear = 0, lsNear = 0;
                for (const auto& e : enU) if (distance(e.pos, s.pos) <= 7 || (s.second >= 0 && distance(e.pos, s.second) <= 7)) eNear++;
                for (const auto& m : myU) if (distance(m.pos, s.pos) <= 7 || (s.second >= 0 && distance(m.pos, s.second) <= 7)) mNear++;
                for (const auto& ms : o->last_seen) if (ms.round >= o->round - 40 && (distance(ms.pos, s.pos) <= 7 || (s.second >= 0 && distance(ms.pos, s.second) <= 7))) lsNear++;
                lsNear = std::min(lsNear, 12);
                double sc = distance(centroid, a) * 0.9 + distance(homeBase, a) * 0.3 + eNear * 5.0 + lsNear * 1.2 - mNear * 1.2;
                if (s.owner == o->me) {
                    sc += (eNear >= 2 ? -20 : (eNear == 1 ? 0 : 45));
                    if (o->bases.size() > 2 && eNear >= 1) sc -= 35; // FFA: reinforce our own contested shrines
                }
                else {
                    sc -= 18;
                    // Shrine parity against wrath: steal from the shrine leader or grab neutral shrines
                    if (ownedShrines < maxEnemyOwned) {
                        if (s.owner == leadTeam) sc -= 35;
                        else if (s.owner < 0) sc -= 25;
                    }
                    if (ffaGame && s.owner >= 0 && s.owner != o->me) sc -= 8; // FFA prefers taking owned-by-other shrines near leader? keep modest
                }
                sSc[si] = sc;
            }
            bool curValid = mainSiteIdx >= 0 && mainSiteIdx < nSites;
            if (curValid && o->sites[mainSiteIdx].owner == o->me) {
                int eCnt = 0;
                for (const auto& e : enU) if (distance(e.pos, o->sites[mainSiteIdx].pos) <= 7) eCnt++;
                if (eCnt == 0 || sSc[mainSiteIdx] > 30) curValid = false;
            }
            int bestSi = 0; for (int si = 1; si < nSites; ++si) if (sSc[si] < sSc[bestSi]) bestSi = si;
            if (!curValid) {
                mainSiteIdx = bestSi; lastSiteSwitch = o->round;
            } else if (bestSi != mainSiteIdx && ((sSc[bestSi] < sSc[mainSiteIdx] - 25) || (o->round - lastSiteSwitch > 38 && sSc[bestSi] < sSc[mainSiteIdx] - 6))) {
                mainSiteIdx = bestSi; lastSiteSwitch = o->round;
            }
            if (strikeBase < 0) mainShrineAnchor = sAnchor[mainSiteIdx];
        }

        int objPos = strikeBase >= 0 ? strikeBase : (mainShrineAnchor >= 0 ? mainShrineAnchor : centroid);
        // Rally point ~6 tiles from home toward objective, on passable terrain
        int rallyPos = homeBase;
        {
            int cur = homeBase;
            for (int s = 0; s < 7; ++s) {
                int bn = -1, bd = distance(cur, objPos);
                for (int nb : neighbors(cur)) {
                    if (block[nb]) continue;
                    int d = distance(nb, objPos);
                    if (d < bd) { bd = d; bn = nb; }
                }
                if (bn < 0) break;
                cur = bn;
            }
            rallyPos = cur;
        }

        // Identify mobile combat units (excluding garrisons/explorers and immediate local defenders)
        std::vector<int> mob;
        for (const auto& u : myU) {
            if (u.kind == Medic || explorerIds.count(u.id) || holdAnchor.count(u.id)) continue;
            if (defPos >= 0 && (distance(u.pos, defPos) <= 13 || (homeThreat && distance(u.pos, homeBase) <= 26))) continue;
            mob.push_back(u.id);
        }
        int atRally = 0, sx2 = 0, sz2 = 0, mc = 0;
        for (int id : mob) for (const auto& u : myU) if (u.id == id) {
            if (distance(u.pos, rallyPos) <= 10) atRally++;
            sx2 += axial(u.pos); sz2 += u.pos / 50; mc++;
        }
        int mobCenter = rallyPos;
        if (mc > 0) { int ax = sx2 / mc, z = sz2 / mc; int p = z * 50 + ax + z / 2; if (valid(p)) mobCenter = p; }

        int foeNearObj = 0;
        for (const auto& e : enU) if (distance(e.pos, objPos) <= 9) foeNearObj++;
        if (o->bases.size() > 2) {
            advancing = true; // in FFA never retreat mobile defenders to home rally
        } else if (!advancing) {
            if (ownedShrines == 0 || o->round < 120 || mob.size() >= 16 || o->round - rallyStartRound >= 25) advancing = true;
        } else {
            if (ownedShrines > 0 && mob.size() < 9 && o->round >= 120) { advancing = false; rallyStartRound = o->round; }
        }

        for (int i = 0; i < (int)myU.size(); ++i) {
            const Unit& u = myU[i];
            if (u.kind == Medic) {
                runCombatUnit(u, mobCenter, false, -1, defPos);
                continue;
            }
            if (baseAlert && u.kind != Scout && distance(u.pos, homeBase) <= 46) {
                // Keep 1-2 shrine garrisons on owned shrines unless base itself is taking damage
                bool isGar = holdAnchor.count(u.id);
                bool baseHit = o->round - lastBaseDamageRound <= 3;
                if (isGar && !baseHit) { /* let garrison stay */ }
                else {
                    int tgt = -1, bestD = 999;
                    for (const auto& e : enU) if (distance(e.pos, homeBase) <= 26) {
                        int d = distance(u.pos, e.pos) + (e.kind == Trebuchet || e.kind == Ballista || e.kind == Sapper ? -15 : 0);
                        if (d < bestD) { bestD = d; tgt = e.pos; }
                    }
                    runCombatUnit(u, tgt >= 0 ? tgt : homeBase, false, -1, tgt >= 0 ? defPos : -1);
                    continue;
                }
            }
            if (defPos >= 0 && (distance(u.pos, defPos) <= 13 || (homeThreat && distance(u.pos, homeBase) <= 26))) {
                runCombatUnit(u, defPos, false, -1, defPos);
                continue;
            }
            if (explorerIds.count(u.id)) {
                int g = goalOverride.count(u.id) ? goalOverride[u.id] : u.pos;
                runCombatUnit(u, g, false, -1, -1);
                continue;
            }
            if (holdAnchor.count(u.id)) {
                int a = holdAnchor[u.id];
                runCombatUnit(u, a, true, a, defPos);
                continue;
            }
            if (!advancing && o->round >= 120) {
                runCombatUnit(u, rallyPos, false, -1, -1);
            } else if (mc >= 8 && distance(u.pos, mobCenter) > 14 && distance(u.pos, objPos) > 16) {
                runCombatUnit(u, mobCenter, false, -1, defPos);
            } else if (strikeBase >= 0) {
                runCombatUnit(u, strikeBase, false, -1, defPos);
            } else if (mainShrineAnchor >= 0) {
                runCombatUnit(u, mainShrineAnchor, false, -1, defPos);
            } else {
                runCombatUnit(u, mobCenter, false, -1, defPos);
            }
        }
    }

    void run(const Obs& obs, Commands& cmds) {
        init(obs, cmds);
        int sev = 0;
        int defPos = defenseThreat(sev);
        runEconomy(sev);
        runStrategy(defPos, sev);
        lastOrders = c->orders;
        c->think("a" + std::to_string(o->age) + " m" + std::to_string(o->money) + " u" + std::to_string(myU.size()) + " b" + std::to_string(myB.size()));
    }
};

static Bot g_bot;

void act(const arena::Obs& o, arena::Commands& c) {
    g_bot.run(o, c);
}
