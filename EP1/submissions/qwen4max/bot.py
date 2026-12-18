from arena_sdk import *
from collections import deque, Counter

SIEGE = {'sapper', 'ballista'}
FIGHT = {'spear', 'shield', 'archer', 'knight'}
VALUE = {'spear': 25, 'shield': 30, 'archer': 35, 'knight': 80, 'ballista': 130,
         'scout': 35, 'medic': 55, 'sapper': 65}
FW = {'shield': 3, 'archer': 3, 'spear': 2}


class Bot:
    def setup(self, game):
        self.g = game
        self.me = game.me
        self.enemy = game.enemy
        self.cellset = game.cellset
        self.nb = {c: [n for n in neighbors(c) if n in game.cellset] for c in game.cells}
        self.walk = {c for c in game.cells if game.walkable(c)}
        self.swamp = game.swamps
        self.my_base = game.my_base
        self.enemy_base = game.enemy_base
        self.enemy_base_cells = list(game.enemy_base_cells)
        self.my_base_cells = list(game.my_base_cells)
        self.holy_sites = game.holy_sites
        self.ore_cells = game.ore_cells
        self._fcache = {}
        self.theme = game.theme
        self.opening = game.opening

    def field(self, key, sources, bcells):
        ck = (key, bcells)
        f = self._fcache.get(ck)
        if f is not None:
            return f
        dist = {}
        dq = deque()
        for s in sources:
            if s in self.cellset and s not in dist:
                dist[s] = 0
                dq.append(s)
        walk = self.walk
        nb = self.nb
        while dq:
            c = dq.popleft()
            dc = dist[c] + 1
            for n in nb[c]:
                if n not in dist and n in walk and n not in bcells:
                    dist[n] = dc
                    dq.append(n)
        if len(self._fcache) > 60:
            self._fcache.clear()
        self._fcache[ck] = dist
        return dist

    # ---------------- economy ----------------
    def do_economy(self, obs, c, army_value):
        g = self.g
        crystal = obs.crystal
        rnd = obs.round
        collectors = obs.my_buildings('collector')
        barracks = obs.my_buildings('barracks')
        castles = obs.my_buildings('castle')
        towers = obs.my_buildings('tower')
        home_ores = [o for o in obs.ores if dist(o.pos, self.my_base) <= 4]
        home_collected = sum(1 for o in home_ores if o.collector_owner == self.me)
        reserve = 50 if rnd > 15 else 0
        cspots = obs.collector_spots()

        def try_build(kind, cell, ore=None, res=None):
            nonlocal crystal
            cost = g.BUILDINGS[kind]['cost']
            rv = reserve if res is None else res
            if crystal - cost < rv:
                return False
            ok, why = obs.can_build(kind, cell)
            if not ok:
                return False
            c.build(kind, cell, ore)
            crystal -= cost
            return True

        # 1. home collectors
        if home_collected < len(home_ores):
            spots = [s for s in cspots if dist(s[0], self.my_base) <= 5]
            spots.sort(key=lambda s: dist(s[0], self.my_base))
            for cell, ore in spots:
                if home_collected >= len(home_ores):
                    break
                if try_build('collector', cell, ore):
                    home_collected += 1

        # 2. barracks
        want_tr = 2 if rnd < 90 else 3
        if len(barracks) + len(castles) < want_tr and len(barracks) < 3:
            for cell in obs.build_spots('barracks', near=self.my_base, limit=3):
                if try_build('barracks', cell):
                    break

        # 2b. early defense tower
        if rnd >= 14 and len(towers) < 2 and crystal >= 110 + 20:
            for cell in obs.build_spots('tower', near=self.my_base, limit=3):
                if try_build('tower', cell, res=20):
                    break

        # 3. any available collector spot (nearest ore in range)
        if len(collectors) < 5:
            spots = sorted(cspots, key=lambda s: dist(s[0], self.my_base))
            for cell, ore in spots:
                if try_build('collector', cell, ore, res=10):
                    break

        # 4. expansion toward nearest uncollected ore (beacon chain, one at a time)
        if len(collectors) < 5 and home_collected >= len(home_ores) and army_value >= 30:
            unc = [o for o in obs.ores if o.collector_owner is None and (o.left is None or o.left > 0)]
            unc.sort(key=lambda o: dist(o.pos, self.my_base))
            if unc:
                tgt = unc[0]
                cspot = [s for s in cspots if dist(s[0], tgt.pos) <= 1]
                if cspot:
                    try_build('collector', cspot[0][0], cspot[0][1], res=10)
                elif not any(b.kind == 'beacon' and b.build_left > 0 for b in obs.buildings):
                    spots = obs.build_spots('beacon', near=tgt.pos, limit=1)
                    if spots:
                        try_build('beacon', spots[0], res=10)

        # 5. workshop (accelerate training)
        workshops = obs.my_buildings('workshop')
        if len(workshops) < 1 and len(barracks) >= 1 and crystal >= 115 + 20:
            wn = barracks[0].pos if barracks else self.my_base
            for cell in obs.build_spots('workshop', near=wn, limit=3):
                if try_build('workshop', cell, res=20):
                    break

        # 6. upgrade
        if (not obs.upgraded and obs.upgrade_left is None and rnd >= 22
                and army_value >= 40 and crystal >= 320 + 20):
            c.upgrade()
            crystal -= 320

        # 7. castle
        if obs.upgraded and len(castles) < 1 and crystal >= 240 + 20:
            for cell in obs.build_spots('castle', near=self.my_base, limit=3):
                if try_build('castle', cell, res=20):
                    break

        # 8. defense tower
        if rnd >= 20 and len(towers) < 2 and crystal >= 110 + reserve:
            for cell in obs.build_spots('tower', near=self.my_base, limit=3):
                if try_build('tower', cell):
                    break
        return crystal

    # ---------------- training ----------------
    def choose_train(self, obs, tot):
        up = obs.upgraded
        rnd = obs.round
        army = sum(tot[k] for k in FIGHT | SIEGE)
        if tot['scout'] < 1 and rnd < 40:
            return 'scout'
        if tot['medic'] < 2 and army >= 8:
            return 'medic'
        if up:
            if tot['ballista'] < 2 and army >= 12:
                return 'ballista'
            if tot['knight'] < 5:
                return 'knight'
            if tot['shield'] < 4:
                return 'shield'
            if army >= 14 and tot['sapper'] < 2:
                return 'sapper'
            kinds = ['knight', 'shield', 'archer', 'ballista']
            w = {'knight': 6, 'shield': 3, 'archer': 2, 'ballista': 2}
            return min(kinds, key=lambda k: tot[k] / w[k])
        else:
            if army >= 10 and tot['sapper'] < 2:
                return 'sapper'
            w = {'archer': 4, 'shield': 4, 'spear': 1}
            return min(['archer', 'shield', 'spear'], key=lambda k: tot[k] / w[k])

    def do_training(self, obs, c, crystal):
        trainers = obs.trainers(done=True)
        if not trainers:
            return
        counts = {k: len(obs.my_units(k)) for k in UNIT_KINDS}
        queued = {k: 0 for k in UNIT_KINDS}
        for b in obs.my_buildings():
            if b.kind in ('barracks', 'castle'):
                for kind, _ in b.queue:
                    queued[kind] += 1
        tot = {k: counts[k] + queued[k] for k in UNIT_KINDS}
        ncol = len(obs.my_buildings('collector'))
        buffer = 45 if ncol < 4 else 0
        for b in trainers:
            if obs.pop >= obs.pop_cap:
                break
            if len(b.queue) >= 4:
                continue
            kind = self.choose_train(obs, tot)
            if kind and obs.can_train(b, kind)[0] and crystal >= self.g.UNITS[kind]['cost'] + buffer:
                c.train(b, kind)
                crystal -= self.g.UNITS[kind]['cost']
                tot[kind] += 1

    # ---------------- main ----------------
    def act(self, obs):
        c = Commands()
        g = self.g
        my_units = obs.units
        my_buildings = obs.buildings
        enemies = obs.enemies
        enemy_units = [e for e in enemies if not e.building]
        enemy_bld = [e for e in enemies if e.building]
        enemy_base = next((e for e in enemy_bld if e.kind == 'base'), None)
        eb_id = enemy_base.id if enemy_base else None

        bcells = set()
        for b in my_buildings:
            bcells.update(b.cells)
        for e in enemy_bld:
            bcells.update(e.cells)
        for e in obs.last_seen:
            if e.building:
                bcells.update(e.cells)
        bcells = frozenset(bcells)

        army_value = sum(VALUE[u.kind] for u in my_units if u.kind in FIGHT or u.kind in SIEGE)
        remaining = self.do_economy(obs, c, army_value)
        self.do_training(obs, c, remaining)

        f_enemy = self.field('eb', self.enemy_base_cells, bcells)
        f_my = self.field('mb', self.my_base_cells, bcells)
        holy_fields = [self.field(('h', i), s, bcells) for i, s in enumerate(self.holy_sites)]
        f_ene = self.field('eu', [e.pos for e in enemy_units], bcells) if enemy_units else None
        n_owned = sum(1 for h in obs.holy if h.holder == self.me)

        attack_mode = army_value >= 200 or self.theme == 'bastion'
        threat_near = any(dist(e.pos, self.my_base) <= 8 for e in enemy_units)

        # holy: scouts capture neutral sites (pick sites we reach before enemy scout)
        holy_goal = {}
        scouts = [u for u in my_units if u.kind == 'scout']
        fighters = [u for u in my_units if u.kind in FIGHT]
        enemy_scouts = [e.pos for e in enemy_units if e.kind == 'scout']
        uncaptured = [i for i, h in enumerate(obs.holy) if h.holder is None]
        used = set()
        for u in scouts:
            if not uncaptured:
                break
            def score(i):
                d_my = holy_fields[i].get(u.pos, 999)
                d_en = min((dist(c, es) for c in obs.holy[i].cells for es in enemy_scouts), default=99)
                return d_my - d_en
            i = min(uncaptured, key=score)
            holy_goal[u.id] = i
            uncaptured.remove(i)
        # fighters hold owned sites, capture neutral sites, drain enemy sites
        site_hold = {}
        site_drain = {}
        site_cap = {}
        used_f = set()
        captured = [i for i, h in enumerate(obs.holy) if h.holder == self.me]
        for i in captured:
            for _ in range(2):
                free = [u for u in fighters if u.id not in used_f]
                if not free:
                    break
                best = min(free, key=lambda u: (u.kind != 'shield', holy_fields[i].get(u.pos, 999)))
                site_hold[best.id] = i
                used_f.add(best.id)
        if len(fighters) >= 3:
            neutral_sites = [i for i, h in enumerate(obs.holy) if h.holder is None]
            neutral_sites.sort(key=lambda i: min(dist(c, self.my_base) for c in obs.holy[i].cells))
            for idx, i in enumerate(neutral_sites):
                for _ in range(2 if idx == 0 else 1):
                    free = [u for u in fighters if u.id not in used_f]
                    if not free:
                        break
                    best = min(free, key=lambda u: (u.kind != 'shield', holy_fields[i].get(u.pos, 999)))
                    site_cap[best.id] = i
                    used_f.add(best.id)
        enemy_sites = [i for i, h in enumerate(obs.holy) if h.holder == self.enemy]
        if len(fighters) >= 4:
            for i in enemy_sites[:3]:
                free = [u for u in fighters if u.id not in used_f]
                if not free:
                    break
                best = min(free, key=lambda u: (u.kind != 'shield', holy_fields[i].get(u.pos, 999)))
                site_drain[best.id] = i
                used_f.add(best.id)

        # rally: escort capture sites, else contest uncaptured, else hold owned
        cap_sites = set(site_cap.values())
        if cap_sites:
            rally_src = [c for i in cap_sites for c in self.holy_sites[i]]
        else:
            unc_cells = [c for i, s in enumerate(self.holy_sites) if obs.holy[i].holder != self.me for c in s]
            owned_cells = [c for i, s in enumerate(self.holy_sites) if obs.holy[i].holder == self.me for c in s]
            rally_src = unc_cells if unc_cells else (owned_cells or [c for s in self.holy_sites for c in s])
        f_rally = self.field(('rally', tuple(sorted(rally_src))), rally_src, bcells)

        # focus fire target for fighters
        atk_count = Counter()
        for u in fighters:
            for eid in u.in_range:
                e = obs.by_id.get(eid)
                if e is not None and not e.building:
                    atk_count[eid] += 1
        focus = None
        if atk_count:
            focus = min(atk_count, key=lambda eid: (-atk_count[eid], obs.by_id[eid].hp))

        # site defense: reinforce threatened owned sites with extra fighters
        site_def = {}
        if not threat_near:
            for i, h in enumerate(obs.holy):
                if h.holder != self.me:
                    continue
                if not any(dist(e.pos, c) <= 5 for e in enemy_units for c in h.cells):
                    continue
                cands = [u for u in fighters if u.id not in site_def and u.id not in site_hold]
                cands.sort(key=lambda u: holy_fields[i].get(u.pos, 999))
                for u in cands[:1]:
                    site_def[u.id] = i

        combat_pos = [u.pos for u in my_units if u.kind in FIGHT or u.kind in SIEGE]
        fighting = set()
        goal_field = {}
        stop_dist = {}
        two_cell = set()
        medic_move = {}

        for u in my_units:
            kind = u.kind
            pos = u.pos
            if kind == 'medic':
                wounded_near = any(0 < (g.UNITS[a.kind]['hp'] - a.hp) and dist(a.pos, pos) <= 2
                                   for a in my_units if a.kind not in ('medic', 'ballista'))
                if wounded_near:
                    fighting.add(u.id)
                    continue
                if combat_pos:
                    tgt = min(combat_pos, key=lambda p: dist(p, pos))
                    if dist(tgt, pos) > 1:
                        nx = self._step_toward(pos, tgt, bcells)
                        if nx:
                            medic_move[u.id] = nx
                continue

            inr = [obs.by_id[i] for i in u.in_range if i in obs.by_id]
            inr_units = [e for e in inr if not e.building]
            inr_bld = [e for e in inr if e.building]
            target = None
            if kind == 'scout':
                target = None
            elif kind == 'sapper':
                if eb_id is not None and any(e.id == eb_id for e in inr_bld):
                    target = enemy_base
                elif inr_bld:
                    target = min(inr_bld, key=lambda e: e.hp)
                elif inr_units:
                    target = min(inr_units, key=lambda e: e.hp)
            elif kind == 'ballista':
                if inr_units:
                    target = min(inr_units, key=lambda e: e.hp)
                elif eb_id is not None and any(e.id == eb_id for e in inr_bld):
                    target = enemy_base
                elif inr_bld:
                    target = min(inr_bld, key=lambda e: e.hp)
            else:
                if focus is not None and focus in u.in_range:
                    target = obs.by_id[focus]
                elif inr_units:
                    target = min(inr_units, key=lambda e: e.hp)
                elif inr_bld:
                    target = min(inr_bld, key=lambda e: e.hp)

            if target is not None:
                if kind == 'ballista' and not u.can_fire:
                    fighting.add(u.id)
                    c.attack(u, target)
                    continue
                c.attack(u, target)
                fighting.add(u.id)
                continue

            if kind == 'scout':
                # retreat only from adjacent enemy military
                ne = min((dist(e.pos, pos) for e in enemy_units if e.kind != 'scout'), default=99)
                if ne <= 2:
                    goal_field[u.id] = f_my
                    stop_dist[u.id] = 4
                elif u.id in holy_goal:
                    goal_field[u.id] = holy_fields[holy_goal[u.id]]
                    stop_dist[u.id] = 1
                else:
                    goal_field[u.id] = f_enemy
                    stop_dist[u.id] = 6
                two_cell.add(u.id)
            elif kind in SIEGE:
                if threat_near and dist(pos, self.my_base) <= 9:
                    goal_field[u.id] = f_ene or f_my
                    stop_dist[u.id] = 1
                elif attack_mode:
                    goal_field[u.id] = f_enemy
                    stop_dist[u.id] = (6 if kind == 'ballista' else 1)
                else:
                    goal_field[u.id] = f_rally
                    stop_dist[u.id] = 3
            else:
                if u.id in site_hold:
                    goal_field[u.id] = holy_fields[site_hold[u.id]]
                    stop_dist[u.id] = 2
                elif u.id in site_cap:
                    goal_field[u.id] = holy_fields[site_cap[u.id]]
                    stop_dist[u.id] = 1
                elif u.id in site_drain:
                    ne = min((dist(e.pos, pos) for e in enemy_units if e.kind != 'scout'), default=99)
                    if ne <= 3:
                        goal_field[u.id] = f_my
                        stop_dist[u.id] = 5
                    else:
                        goal_field[u.id] = holy_fields[site_drain[u.id]]
                        stop_dist[u.id] = 1
                elif threat_near:
                    goal_field[u.id] = f_ene or f_my
                    stop_dist[u.id] = 1
                elif u.id in site_def:
                    goal_field[u.id] = holy_fields[site_def[u.id]]
                    stop_dist[u.id] = 1
                elif attack_mode:
                    goal_field[u.id] = f_enemy
                    stop_dist[u.id] = 1
                    if kind == 'knight':
                        two_cell.add(u.id)
                else:
                    goal_field[u.id] = f_rally
                    stop_dist[u.id] = 3

        # ---- movement ----
        moving = [u for u in my_units if u.id in goal_field and u.id not in fighting]
        desired = {}
        for u in moving:
            f = goal_field[u.id]
            sd = stop_dist[u.id]
            d = f.get(u.pos)
            if d is None or d <= sd:
                continue
            best = None
            for n in self.nb[u.pos]:
                if n in bcells or n not in self.walk:
                    continue
                nd = f.get(n)
                if nd is None:
                    continue
                if best is None or nd < best[0]:
                    best = (nd, n)
            if best and best[0] < d:
                desired[u.id] = best[1]
        order = sorted([u for u in moving if u.id in desired],
                       key=lambda u: goal_field[u.id].get(u.pos, 999))
        unit_at = {}
        for u in my_units:
            unit_at[u.pos] = ('me', u.id)
        for e in enemy_units:
            unit_at[e.pos] = ('enemy', e.id)
        claimed = set()
        vacated = set()
        for u in order:
            f = goal_field[u.id]
            opts = sorted(self.nb[u.pos], key=lambda n: f.get(n, 999))
            chosen = None
            for opt in opts:
                if opt in bcells or opt not in self.walk or opt in claimed:
                    continue
                occ = unit_at.get(opt)
                if occ is not None:
                    if occ[0] == 'enemy':
                        continue
                    if occ[1] != u.id and opt not in vacated:
                        continue
                if f.get(opt, 999) >= f.get(u.pos, 999):
                    continue
                chosen = opt
                break
            if chosen is None:
                continue
            path = [chosen]
            if u.id in two_cell and u.kind in ('knight', 'scout'):
                d2 = f.get(chosen, 999)
                if d2 > stop_dist[u.id]:
                    best2 = None
                    for n2 in self.nb[chosen]:
                        if n2 in bcells or n2 not in self.walk or n2 in claimed or n2 == u.pos:
                            continue
                        occ = unit_at.get(n2)
                        if occ is not None and occ[0] == 'enemy':
                            continue
                        if occ is not None and occ[1] != u.id and n2 not in vacated:
                            continue
                        nd = f.get(n2, 999)
                        if nd < d2 and (best2 is None or nd < best2[0]):
                            best2 = (nd, n2)
                    if best2:
                        path.append(best2[1])
                        claimed.add(best2[1])
            c.step(u, path)
            claimed.add(chosen)
            vacated.add(u.pos)

        for u in my_units:
            if u.kind == 'medic' and u.id in medic_move and u.id not in fighting:
                nx = medic_move[u.id]
                if nx and nx not in bcells and nx in self.walk:
                    occ = unit_at.get(nx)
                    if occ is None or (occ[0] == 'me' and occ[1] in vacated):
                        c.step(u, [nx])

        return c

    def _step_toward(self, pos, tgt, bcells):
        best = None
        for n in self.nb[pos]:
            if n in bcells or n not in self.walk:
                continue
            d = dist(n, tgt)
            if best is None or d < best[0]:
                best = (d, n)
        return best[1] if best else None