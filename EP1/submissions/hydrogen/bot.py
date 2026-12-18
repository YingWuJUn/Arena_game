from collections import defaultdict, deque
from arena_sdk import *


class Bot:
    def setup(self, game):
        self.game = game
        self.me = game.me
        self.enemy = game.enemy
        self.my_base = game.my_base
        self.enemy_base = game.enemy_base
        self.cellset = game.cellset
        self.swamps = game.swamps
        self.ore_set = game.ore_set
        self.holy_cells = game.holy_cells

        self.nb_walk = {
            c: tuple(n for n in neighbors(c) if game.walkable(n))
            for c in game.cells if game.walkable(c)
        }

        self.rel_disks = {}
        for r in range(1, 10):
            self.rel_disks[r] = tuple(
                (dq, dr)
                for dq in range(-r, r + 1)
                for dr in range(max(-r, -dq - r), min(r, -dq + r) + 1)
            )

        self.known_enemy_blds = {}
        self.opening_enemy_blds = []
        self.enemy_upgraded = False
        self.enemy_upgrading = False
        self.enemy_unit_hist = defaultdict(int)

        if game.opening:
            eo = game.opening[self.enemy]
            self.enemy_upgraded = bool(eo.get('upgraded', False))
            for kind, pos in eo.get('pieces', []):
                c = tuple(pos)
                if kind in BUILDING_KINDS:
                    self.opening_enemy_blds.append({
                        'kind': kind,
                        'pos': c,
                        'cells': tuple(game.build_cells(kind, c)),
                    })

        self.failed_builds = {}
        self.hidden_enemy_bld_zones = []
        self.scout_visit = {}
        self.rally_round_push = False
        self.last_panic_tower_round = -99
        self.total_cols_built = 0

    # ------------------------------------------------------------------
    # Vision & Enemy Memory
    # ------------------------------------------------------------------
    def _vision_set(self, obs):
        vis = set()
        u_cfg = self.game.UNITS
        b_cfg = self.game.BUILDINGS
        disks = self.rel_disks
        add = vis.add
        for u in obs.units:
            q0, r0 = u.pos
            for dq, dr in disks[u_cfg[u.kind]['vision']]:
                add((q0 + dq, r0 + dr))
        for b in obs.buildings:
            if b.build_left > 0 and b.kind in ('beacon', 'castle'):
                continue
            off = disks[b_cfg[b.kind]['vision']]
            for q0, r0 in b.cells:
                for dq, dr in off:
                    add((q0 + dq, r0 + dr))
        return vis

    def _update_enemy_memory(self, obs, vis):
        for r in obs.failed():
            cmd = r.get('cmd', {})
            reason = r.get('reason', '')
            if cmd.get('op') == 'build':
                k = cmd.get('kind')
                at = tuple(cmd.get('at', ()))
                if len(at) == 2:
                    if reason == 'too_close_to_enemy_building':
                        self.failed_builds[(k, at)] = obs.round + 20
                        rad = 1 if k in ('barracks', 'castle', 'workshop') else 0
                        self.hidden_enemy_bld_zones.append((at, rad, obs.round + 20))
                    elif reason == 'conflict_with_enemy_placement':
                        self.failed_builds[(k, at)] = obs.round + 3
                    elif reason == 'cell_has_unit':
                        self.failed_builds[(k, at)] = obs.round + 4
                    else:
                        self.failed_builds[(k, at)] = obs.round + 8

        self.hidden_enemy_bld_zones = [z for z in self.hidden_enemy_bld_zones if z[2] > obs.round]
        for k in list(self.failed_builds):
            if self.failed_builds[k] <= obs.round:
                del self.failed_builds[k]

        for u in obs.units:
            if u.kind == 'scout':
                self.scout_visit[u.pos] = obs.round

        vis_bld_ids = set()
        for e in obs.enemies:
            if e.building:
                vis_bld_ids.add(e.id)
                self.known_enemy_blds[e.id] = {
                    'id': e.id,
                    'kind': e.kind,
                    'pos': e.pos,
                    'cells': tuple(e.cells),
                    'build_left': getattr(e, 'build_left', 0),
                    'hp': e.hp,
                }
                if e.kind == 'base':
                    if getattr(e, 'upgraded', False):
                        self.enemy_upgraded = True
                    if getattr(e, 'upgrading', False):
                        self.enemy_upgrading = True
                if e.kind == 'castle':
                    self.enemy_upgraded = True
                self.opening_enemy_blds = [
                    ob for ob in self.opening_enemy_blds
                    if not (ob['pos'] == e.pos and ob['kind'] == e.kind)
                ]
            else:
                if e.kind in ('knight', 'ballista'):
                    self.enemy_upgraded = True

        for eid in list(self.known_enemy_blds):
            if eid in vis_bld_ids:
                continue
            kb = self.known_enemy_blds[eid]
            if any(c in vis for c in kb['cells']):
                del self.known_enemy_blds[eid]

        self.opening_enemy_blds = [
            ob for ob in self.opening_enemy_blds
            if not any(c in vis for c in ob['cells'])
        ]

        for e in obs.last_seen:
            if e.building and e.id not in self.known_enemy_blds:
                self.known_enemy_blds[e.id] = {
                    'id': e.id,
                    'kind': e.kind,
                    'pos': e.pos,
                    'cells': tuple(e.cells),
                    'build_left': 0,
                    'hp': e.hp,
                }
                if e.kind == 'castle':
                    self.enemy_upgraded = True

        self.enemy_unit_hist.clear()
        for e in obs.enemies:
            if not e.building:
                self.enemy_unit_hist[e.kind] += 1
        for e in obs.last_seen:
            if not e.building and obs.round - e.round <= 22:
                self.enemy_unit_hist[e.kind] += 1

    # ------------------------------------------------------------------
    # Fast BFS & Flow Fields
    # ------------------------------------------------------------------
    def _bfs(self, sources, blocked):
        d = {}
        dq = deque()
        nb = self.nb_walk
        for s in sources:
            if s in nb and s not in blocked and s not in d:
                d[s] = 0
                dq.append(s)
        while dq:
            c = dq.popleft()
            dc = d[c] + 1
            for n in nb[c]:
                if n not in d and n not in blocked:
                    d[n] = dc
                    dq.append(n)
        return d

    def _bfs_from_adj(self, target_cells, blocked):
        sources = []
        nb = self.nb_walk
        for tc in target_cells:
            if tc in nb and tc not in blocked:
                sources.append(tc)
            else:
                for n in neighbors(tc):
                    if n in nb and n not in blocked:
                        sources.append(n)
        return self._bfs(sources, blocked)

    def _bfs_fast(self, target_cells, blocked):
        sources = []
        nb = self.nb_walk
        for tc in target_cells:
            if tc in nb and tc not in blocked:
                sources.append(tc)
            else:
                for n in neighbors(tc):
                    if n in nb and n not in blocked:
                        sources.append(n)
        d = {}
        buckets = defaultdict(deque)
        swamps = self.swamps
        for s in sources:
            if s not in d:
                d[s] = 0
                buckets[0].append(s)
        cur = 0
        max_cost = 0
        while cur <= max_cost:
            q = buckets.get(cur)
            if not q:
                cur += 1
                continue
            while q:
                c = q.popleft()
                if d[c] < cur:
                    continue
                for n in nb[c]:
                    if n in blocked:
                        continue
                    nd = cur + (2 if n in swamps else 1)
                    if n not in d or nd < d[n]:
                        d[n] = nd
                        buckets[nd].append(n)
                        if nd > max_cost:
                            max_cost = nd
            cur += 1
        return d

    # ------------------------------------------------------------------
    # Cached Threat Maps
    # ------------------------------------------------------------------
    def _build_threat_helpers(self, obs):
        enemy_units = [e for e in obs.enemies if not e.building]
        combat_enemies = [e for e in enemy_units if e.kind != 'medic']
        enemy_defenses = []
        for kb in self.known_enemy_blds.values():
            if kb['kind'] in ('tower', 'castle') and kb['build_left'] == 0:
                enemy_defenses.append((kb['kind'], kb['cells']))
        for ob in self.opening_enemy_blds:
            if ob['kind'] in ('tower', 'castle'):
                enemy_defenses.append((ob['kind'], ob['cells']))

        u_cfg = self.game.UNITS
        g_dmg = self.game.damage
        thr_cache = {}
        imm_cache = {}

        def_danger_cells = set()
        disks5 = self.rel_disks[5]
        for _, bcells in enemy_defenses:
            for q0, r0 in bcells:
                for dq, dr in disks5:
                    def_danger_cells.add((q0 + dq, r0 + dr))

        def unit_threat_at(cell, my_kind):
            key = (cell, my_kind)
            res = thr_cache.get(key)
            if res is not None:
                return res
            dmg = 0
            for e in combat_enemies:
                s = u_cfg[e.kind]
                if dist(e.pos, cell) <= s['range'] + s['move']:
                    dmg += g_dmg(e.kind, my_kind)
            if cell in def_danger_cells:
                for bkind, bcells in enemy_defenses:
                    if min(dist(cell, bc) for bc in bcells) <= 5:
                        dmg += g_dmg(bkind, my_kind)
            thr_cache[key] = dmg
            return dmg

        def immediate_threat_at(cell, my_kind):
            key = (cell, my_kind)
            res = imm_cache.get(key)
            if res is not None:
                return res
            dmg = 0
            for e in combat_enemies:
                d = dist(e.pos, cell)
                if e.kind == 'knight':
                    if d <= 3:
                        dmg += g_dmg('knight', my_kind)
                elif d <= u_cfg[e.kind]['range']:
                    dmg += g_dmg(e.kind, my_kind)
            if cell in def_danger_cells:
                for bkind, bcells in enemy_defenses:
                    if min(dist(cell, bc) for bc in bcells) <= 5:
                        dmg += g_dmg(bkind, my_kind)
            imm_cache[key] = dmg
            return dmg

        return enemy_units, enemy_defenses, unit_threat_at, immediate_threat_at, def_danger_cells

    # ------------------------------------------------------------------
    # Economy, Expansion & Production
    # ------------------------------------------------------------------
    def _spot_blocked_by_hidden(self, kind, cell):
        if (kind, cell) in self.failed_builds:
            return True
        r = 1 if kind in ('barracks', 'castle', 'workshop') else 0
        for hc, hr, _ in self.hidden_enemy_bld_zones:
            if kind == 'collector' and dist(cell, hc) == 0:
                return True
            if dist(cell, hc) <= r + hr:
                return True
        return False

    def _safe_spot(self, cell, enemy_units, enemy_defenses):
        u_cfg = self.game.UNITS
        for e in enemy_units:
            if e.kind != 'medic':
                s = u_cfg[e.kind]
                if dist(e.pos, cell) <= s['range'] + s['move'] + 2:
                    return False
        for _, bcells in enemy_defenses:
            if min(dist(cell, bc) for bc in bcells) <= 6:
                return False
        return True

    def _fast_build_spots(self, obs, kind, near, limit=90):
        g = self.game
        if g.BUILDINGS[kind].get('tier2') and not obs.upgraded:
            return []
        if not obs.can_afford(kind):
            return []
        finished = [b for b in obs.buildings if b.build_left == 0]
        if not finished:
            return []
        cand = set()
        disks = self.rel_disks[g.rules['BUILD_RADIUS']]
        for b in finished:
            for q0, r0 in b.cells:
                for dq, dr in disks:
                    c = (q0 + dq, r0 + dr)
                    if c in self.nb_walk:
                        cand.add(c)
        cand = sorted(cand, key=lambda c: (dist(c, near), dist(c, self.enemy_base), g.norm(c)))
        occ = obs.occupied()
        known_en = list(g.enemy_base_cells) + [c for e in obs.enemy_buildings() for c in e.cells] + \
                   [c for e in obs.last_seen if e.building and e.kind != 'base' for c in e.cells]
        excl = g.rules['ENEMY_BUILDING_EXCLUSION']
        is_large = bool(g.BUILDINGS[kind].get('footprint_radius'))
        rad = 1 if is_large else 0
        out = []
        for cell in cand:
            cells = g.build_cells(kind, cell)
            bad = False
            for c in cells:
                if g.terrain(c) != 'open' or c in self.holy_cells or c in occ:
                    bad = True
                    break
            if bad:
                continue
            if any((rad or len(b.cells) > 1) and edist(cell, b) <= rad + 1 for b in obs.buildings):
                continue
            if any(dist(cell, p) - rad <= excl for p in known_en):
                continue
            out.append(cell)
            if len(out) >= limit:
                break
        return out

    def _pick_beacon_for_barracks(self, obs, enemy_units, enemy_defenses, avoid_cells=None):
        spots = self._fast_build_spots(obs, 'beacon', near=self.enemy_base, limit=80)
        if not spots:
            return None
        avoid_cells = avoid_cells or set()
        occ = obs.occupied() | avoid_cells
        g = self.game
        best = None
        for bspot in spots:
            if bspot in occ or self._spot_blocked_by_hidden('beacon', bspot):
                continue
            if not self._safe_spot(bspot, enemy_units, enemy_defenses):
                continue
            unlock_rax = 0
            for dq, dr in self.rel_disks[4]:
                rc = (bspot[0] + dq, bspot[1] + dr)
                if rc not in self.nb_walk:
                    continue
                if any(edist(rc, b) <= 2 for b in obs.buildings) or dist(rc, bspot) <= 2:
                    continue
                cells = g.build_cells('barracks', rc)
                if all(g.terrain(c) == 'open' and c not in self.holy_cells and c not in occ for c in cells):
                    unlock_rax += 1
                    if unlock_rax >= 6:
                        break
            if unlock_rax == 0:
                continue
            score = -unlock_rax * 10 + dist(bspot, self.enemy_base) * 0.5 - dist(bspot, self.my_base)
            key = (score, g.norm(bspot))
            if best is None or key < best[0]:
                best = (key, bspot)
        if best:
            return best[1]
        for bspot in spots:
            if bspot not in occ and not self._spot_blocked_by_hidden('beacon', bspot):
                return bspot
        return None

    def _pick_building_spot(self, obs, kind, enemy_units, enemy_defenses,
                            extra_occ=None, extra_large=None, avoid_cells=None, prefer_near=None, spot_limit=45):
        near = prefer_near or self.my_base
        spots = self._fast_build_spots(obs, kind, near=near, limit=spot_limit)
        if not spots:
            return None

        extra_occ = extra_occ or set()
        extra_large = extra_large or []
        avoid_cells = avoid_cells or set()

        unclaimed_ores = [
            o for o in obs.ores
            if o.collector_owner is None and (o.left is None or o.left > 0)
        ]
        ore_adj = {}
        already_reach = set()
        for o in unclaimed_ores:
            adj = [n for n in neighbors(o.pos) if self.game.terrain(n) == 'open' and n not in self.holy_cells]
            ore_adj[o.id] = adj
            if any(min(dist(n, bc) for bc in b.cells) <= 4 for b in obs.buildings for n in adj):
                already_reach.add(o.id)

        workshops = obs.my_buildings('workshop')
        trainers = obs.trainers()
        radius_b = 1 if kind in ('barracks', 'castle', 'workshop') else 0
        occ = obs.occupied() | extra_occ

        best = None
        for cell in spots:
            if self._spot_blocked_by_hidden(kind, cell):
                continue
            cells = self.game.build_cells(kind, cell)
            if any(c in avoid_cells or c in occ for c in cells):
                continue
            if any((radius_b or lr) and dist(cell, lc) - (radius_b + lr) <= 1 for lc, lr in extra_large):
                continue
            if any(dist(cell, lc) - (radius_b + lr) <= 0 for lc, lr in extra_large):
                continue

            if not self._safe_spot(cell, enemy_units, enemy_defenses):
                if kind not in ('tower', 'castle'):
                    continue

            choke_penalty = 0
            for o in unclaimed_ores:
                adj = ore_adj[o.id]
                if not adj:
                    continue
                rem = [n for n in adj if n not in cells and (not radius_b or dist(n, cell) > 1)]
                if not rem:
                    choke_penalty += 500
                elif any(n in cells for n in adj):
                    choke_penalty += 12

            if kind in ('barracks', 'castle'):
                ext = set()
                for c in cells:
                    for n in neighbors(c):
                        if n not in cells and self.game.walkable(n) and n not in occ:
                            ext.add(n)
                if len(ext) < 2:
                    choke_penalty += 220

            unlock_ores = 0
            for o in unclaimed_ores:
                if o.id in already_reach:
                    continue
                if any(min(dist(n, c) for c in cells) <= 4 for n in ore_adj[o.id]):
                    unlock_ores += 1

            ws_bonus = 0
            if kind in ('barracks', 'castle'):
                for w in workshops:
                    if min(dist(c, wc) for c in cells for wc in w.cells) <= 3:
                        ws_bonus += 26
            elif kind == 'workshop':
                for t in trainers:
                    if min(dist(c, tc) for c in cells for tc in t.cells) <= 3:
                        ws_bonus += 28 if t.kind == 'castle' else 20

            d_en = dist(cell, self.enemy_base)
            d_my = dist(cell, self.my_base)
            d_pref = dist(cell, prefer_near) if prefer_near else d_my

            if kind == 'tower':
                score = choke_penalty + d_pref * 2.2 - unlock_ores * 8 + (0 if d_my >= 3 else 10)
            elif kind == 'castle':
                score = choke_penalty - ws_bonus + d_pref * 1.3 - unlock_ores * 12 + d_en * 0.4
            elif kind == 'barracks':
                score = choke_penalty - ws_bonus - unlock_ores * 18 + d_en * 0.5 + (14 if d_my <= 2 else 0)
                if prefer_near:
                    score += d_pref * 1.1
            elif kind == 'beacon':
                score = choke_penalty - unlock_ores * 25 + d_pref * 1.5 + d_en * 0.3
            elif kind == 'workshop':
                score = choke_penalty - ws_bonus + d_my * 0.7
            else:
                score = choke_penalty + d_my

            key = (score, self.game.norm(cell))
            if best is None or key < best[0]:
                best = (key, cell)
        return best[1] if best else None

    def _reachable_collector_spots(self, obs):
        g = self.game
        finished = [b for b in obs.buildings if b.build_left == 0]
        if not finished:
            return []
        occ = obs.occupied()
        known_en = list(g.enemy_base_cells) + [c for e in obs.enemy_buildings() for c in e.cells] + \
                   [c for e in obs.last_seen if e.building and e.kind != 'base' for c in e.cells]
        excl = g.rules['ENEMY_BUILDING_EXCLUSION']
        build_r = g.rules['BUILD_RADIUS']
        out = []
        for o in obs.ores:
            if o.collector_owner is not None or (o.left is not None and o.left <= 0):
                continue
            for n in neighbors(o.pos):
                if g.terrain(n) != 'open' or n in self.holy_cells or n in occ:
                    continue
                if any(len(b.cells) > 1 and edist(n, b) <= 1 for b in obs.buildings):
                    continue
                if not any(edist(n, b) <= build_r for b in finished):
                    continue
                if any(dist(n, p) <= excl for p in known_en):
                    continue
                out.append((n, o))
        return out

    def _plan_economy(self, obs, c, enemy_units, enemy_defenses, under_threat, base_threat_pos,
                      my_power, known_en_power):
        crystal = obs.crystal
        rnd = obs.round
        theme = self.game.theme

        trainers_done = obs.trainers(done=True)
        trainers_wip = obs.trainers(done=False)
        collectors = obs.my_buildings('collector')
        workshops = obs.my_buildings('workshop')
        towers = obs.my_buildings('tower')
        castles = obs.my_buildings('castle')
        beacons = obs.my_buildings('beacon')
        beacons_wip = [b for b in beacons if b.build_left > 0]

        eff_cap = min(60, 10 + 10 * (len(trainers_done) + len(trainers_wip)))
        n_col = len(collectors)
        total_trainers = len(trainers_done) + len(trainers_wip)

        my_counts = defaultdict(int)
        for u in obs.units:
            my_counts[u.kind] += 1
        for b in obs.trainers():
            for k, _ in b.queue:
                my_counts[k] += 1
        combat_cnt = sum(v for k, v in my_counts.items() if k != 'scout')

        unclaimed_ores = [
            o for o in obs.ores
            if o.collector_owner is None and (o.left is None or o.left > 0)
        ]

        extra_occ = set()
        extra_large = []
        used_ores = set()

        def place_building(kind, cell, ore=None):
            nonlocal crystal, n_col, total_trainers, eff_cap
            c.build(kind, cell, ore=ore)
            cost = self.game.BUILDINGS[kind]['cost']
            crystal -= cost
            cells = self.game.build_cells(kind, cell)
            extra_occ.update(cells)
            rad = 1 if len(cells) > 1 else 0
            extra_large.append((cell, rad))
            if kind == 'collector':
                n_col += 1
                self.total_cols_built += 1
                if ore is not None:
                    used_ores.add(ore.id)
            elif kind in ('barracks', 'castle'):
                total_trainers += 1
                eff_cap = min(60, eff_cap + 10)

        # ---- 1. Round 1 Opening for plain / swamp
        if rnd == 1 and theme in ('plain', 'swamp') and not obs.my_buildings('barracks'):
            home_spots = obs.collector_spots()
            avoid = {cell for cell, _ in home_spots}
            neutral = [o.pos for o in obs.ores if dist(o.pos, self.my_base) >= 6]
            mid_target = min(neutral, key=lambda p: dist(p, self.my_base), default=self.enemy_base)
            b_cell = self._pick_building_spot(
                obs, 'barracks', enemy_units, enemy_defenses,
                avoid_cells=avoid, prefer_near=mid_target, spot_limit=90
            )
            if b_cell is not None and crystal >= 60:
                place_building('barracks', b_cell)
            elif b_cell is None:
                bc_cell = self._pick_beacon_for_barracks(obs, enemy_units, enemy_defenses, avoid_cells=avoid)
                if bc_cell is not None and crystal >= 55:
                    place_building('beacon', bc_cell)
            for _ in range(2):
                if crystal < 65:
                    break
                best_col = None
                for cell, ore in home_spots:
                    if ore.id in used_ores or cell in extra_occ:
                        continue
                    if any(dist(cell, lc) - lr <= 1 for lc, lr in extra_large if lr > 0):
                        continue
                    key = (dist(cell, self.my_base), -dist(cell, self.enemy_base), self.game.norm(cell))
                    if best_col is None or key < best_col[0]:
                        best_col = (key, cell, ore)
                if best_col:
                    _, cell, ore = best_col
                    place_building('collector', cell, ore=ore)
            return

        # ---- 1b. Anti-softlock: guarantee 1 barracks if R1 was blocked on tight swamp
        if total_trainers == 0 and crystal >= 55 and not under_threat:
            b_cell = self._pick_building_spot(
                obs, 'barracks', enemy_units, enemy_defenses,
                extra_occ=extra_occ, extra_large=extra_large, prefer_near=self.my_base, spot_limit=90
            )
            if b_cell is not None and crystal >= 60:
                place_building('barracks', b_cell)
            elif b_cell is None and not beacons_wip and len(beacons) < 2 and rnd <= 30 and crystal >= 55:
                bc_cell = self._pick_beacon_for_barracks(obs, enemy_units, enemy_defenses)
                if bc_cell is not None:
                    place_building('beacon', bc_cell)

        # ---- 2. Emergency Defense Tower (at most 1 total, cooldown 50 rds, never spam when base overrun!)
        alive_combat = sum(1 for u in obs.units if u.kind != 'scout')
        alive_front = sum(1 for u in obs.units if u.kind in ('shield', 'spear', 'knight'))
        if under_threat and base_threat_pos is not None and crystal >= 110 and rnd - self.last_panic_tower_round >= 50:
            if min(dist(base_threat_pos, bc) for bc in self.game.my_base_cells) <= 10 and alive_combat >= 2:
                has_def = any(dist(b.pos, self.my_base) <= 12 for b in towers + castles)
                if not has_def and len(towers) < 1 and len(castles) == 0:
                    t_cell = self._pick_building_spot(
                        obs, 'tower', enemy_units, enemy_defenses,
                        extra_occ=extra_occ, extra_large=extra_large, prefer_near=base_threat_pos
                    )
                    if t_cell is not None:
                        place_building('tower', t_cell)
                        self.last_panic_tower_round = rnd

        # ---- 3. Safe Collectors (reserve for 3rd/4th on bastion; keep early T1/guild barracks continuously pumping!)
        target_collectors = 7 if rnd < 320 else 5
        if theme == 'bastion':
            col_spots = self._reachable_collector_spots(obs)
        else:
            col_spots = obs.collector_spots()
            if not col_spots and theme in ('plain', 'swamp') and rnd >= 75 and n_col == 2 and alive_combat >= 6:
                col_spots = self._reachable_collector_spots(obs)
        safe_col_spots = [
            (cell, ore) for cell, ore in col_spots
            if not self._spot_blocked_by_hidden('collector', cell)
            and self._safe_spot(cell, enemy_units, enemy_defenses)
        ]

        allow_build_col_now = (
            rnd < 490 and n_col < target_collectors and crystal >= 65 and safe_col_spots
            and (not under_threat or n_col < 2)
        )
        if not obs.upgraded and theme in ('plain', 'swamp'):
            if n_col >= 4:
                allow_build_col_now = False
            elif n_col == 2 and alive_combat < 6 and crystal < 105:
                allow_build_col_now = False
            elif n_col == 3 and alive_combat < 8 and crystal < 115:
                allow_build_col_now = False
        if theme in ('plain', 'swamp') and total_trainers < 2 and n_col >= 2 and rnd < 20:
            allow_build_col_now = False
        if theme == 'bastion' and rnd <= 4 and n_col >= 1:
            allow_build_col_now = False
        if theme == 'guild' and rnd <= 7 and n_col >= 2:
            allow_build_col_now = False

        if allow_build_col_now:
            max_cols_this_turn = 1 if (theme == 'bastion' and rnd <= 12) else 2
            built_this_turn = 0
            safe_col_spots.sort(key=lambda x: (
                dist(x[0], self.my_base) * 2.5 - dist(x[0], self.enemy_base),
                self.game.norm(x[0])
            ))
            for cell, ore in safe_col_spots:
                if n_col >= target_collectors or crystal < 65 or built_this_turn >= max_cols_this_turn:
                    break
                if ore.id in used_ores or cell in extra_occ:
                    continue
                if any(dist(cell, lc) - lr <= 1 for lc, lr in extra_large if lr > 0):
                    continue
                place_building('collector', cell, ore=ore)
                built_this_turn += 1

        more_safe_cols = [
            (cell, ore) for cell, ore in safe_col_spots
            if ore.id not in used_ores and cell not in extra_occ
        ]
        reserve_crystal = 0
        if rnd < 480 and n_col < (4 if (obs.upgraded or theme == 'guild') else 3) and more_safe_cols and not under_threat:
            if not (theme in ('plain', 'swamp') and total_trainers < 2 and n_col >= 2):
                if not (theme == 'bastion' and rnd <= 8) and not (theme == 'guild' and rnd <= 7):
                    if n_col < 2 or (theme == 'bastion' and n_col in (2, 3)) or (theme == 'guild') or (rnd >= 75 and n_col == 2 and alive_combat >= 6):
                        reserve_crystal = max(reserve_crystal, 65)

        # ---- 4. Tech Upgrade Decision (breaks any T1 stalemate without starving frontline!)
        want_upgrade = (not obs.upgraded and obs.upgrade_left is None)
        if want_upgrade:
            if crystal >= 320 and not under_threat and (combat_cnt >= 5 or n_col >= 3):
                c.upgrade()
                crystal -= 320
                want_upgrade = False
            else:
                en_t2 = self.enemy_upgraded or self.enemy_upgrading
                if theme == 'guild':
                    army_ok = (combat_cnt >= 8 and alive_front >= 2 and my_power >= known_en_power * 1.0) or (combat_cnt >= 12 and alive_front >= 3)
                    eco_ok = (obs.income >= 13)
                    if army_ok and eco_ok and not under_threat and (crystal >= 165 or (obs.income >= 15 and combat_cnt >= 12)):
                        reserve_crystal = max(reserve_crystal, 320)
                else:
                    army_strong = (combat_cnt >= 9 and alive_front >= 3 and my_power >= known_en_power * 1.05) or (combat_cnt >= 13 and alive_front >= 3)
                    eco_ready = (obs.income >= 13) or (en_t2 and obs.income >= 11 and combat_cnt >= 8 and alive_front >= 2)
                    break_stalemate = (
                        (combat_cnt >= 13 and alive_front >= 3 and obs.income >= 13 and my_power >= known_en_power * 0.9)
                        or (rnd >= 120 and combat_cnt >= 10 and alive_front >= 2 and obs.income >= 13 and my_power >= known_en_power * 0.9)
                        or (rnd >= 105 and combat_cnt >= 9 and alive_front >= 2 and obs.income >= 11 and my_power >= known_en_power * 0.95 and crystal >= 180)
                    )
                    high_bank = (crystal >= 235 and combat_cnt >= 7 and alive_front >= 2 and obs.income >= 11 and my_power >= known_en_power * 0.9)
                    if ((army_strong and eco_ready and crystal >= 145) or break_stalemate or high_bank) and not under_threat:
                        reserve_crystal = max(reserve_crystal, 320)

        # ---- 5. Ore reachability & Bridge
        all_reach_ores = set()
        for o in unclaimed_ores:
            adj = [n for n in neighbors(o.pos) if self.game.terrain(n) == 'open' and n not in self.holy_cells]
            if any(min(dist(n, bc) for bc in b.cells) <= 4 for b in obs.buildings for n in adj):
                all_reach_ores.add(o.id)

        unbridged_ores = [o for o in unclaimed_ores if o.id not in all_reach_ores]
        nearest_unbridged = min(unbridged_ores, key=lambda o: dist(o.pos, self.my_base), default=None)
        nearest_unclaimed = min(unclaimed_ores, key=lambda o: dist(o.pos, self.my_base), default=None)

        max_bridge_cols = 5 if obs.upgraded else 3
        need_ore_bridge = (
            rnd >= 46 and rnd < 360 and n_col < max_bridge_cols and not safe_col_spots
            and nearest_unbridged is not None and dist(nearest_unbridged.pos, self.my_base) <= 17
            and not beacons_wip and not trainers_wip
            and (combat_cnt >= 4 or n_col <= 2) and not under_threat and reserve_crystal < 320
        )
        if need_ore_bridge and len(beacons) < 2 and theme in ('plain', 'swamp') and n_col == 2 and rnd >= 60 and alive_combat >= 6 and my_power >= known_en_power * 0.95:
            reserve_crystal = max(reserve_crystal, 60)

        # Emergency replacement barracks if under attack with <= 1 trainer and surplus crystal
        if under_threat and total_trainers <= 1 and crystal >= 120 and eff_cap < 60:
            b_cell = self._pick_building_spot(
                obs, 'barracks', enemy_units, enemy_defenses,
                extra_occ=extra_occ, extra_large=extra_large, prefer_near=self.my_base
            )
            if b_cell is not None:
                place_building('barracks', b_cell)

        if not under_threat and reserve_crystal < 320:
            if total_trainers < 2 and n_col >= 2 and (rnd >= 15 or theme == 'guild'):
                if crystal >= 60 + reserve_crystal:
                    prefer = workshops[0].pos if workshops else (nearest_unclaimed.pos if nearest_unclaimed else self.enemy_base)
                    b_cell = self._pick_building_spot(
                        obs, 'barracks', enemy_units, enemy_defenses,
                        extra_occ=extra_occ, extra_large=extra_large, prefer_near=prefer
                    )
                    if b_cell is not None:
                        place_building('barracks', b_cell)

            elif need_ore_bridge and len(beacons) < 2:
                use_barracks = (total_trainers < 3 and obs.income >= 13 and eff_cap < 50)
                ext_kind = 'barracks' if use_barracks else 'beacon'
                ext_cost = 60 if use_barracks else 55
                need_buf = 10 if (n_col == 2 and rnd >= 60) else 30
                if crystal >= ext_cost + need_buf and (reserve_crystal <= 65 or crystal >= ext_cost + reserve_crystal):
                    ext_cell = self._pick_building_spot(
                        obs, ext_kind, enemy_units, enemy_defenses,
                        extra_occ=extra_occ, extra_large=extra_large, prefer_near=nearest_unbridged.pos
                    )
                    if ext_cell is not None:
                        place_building(ext_kind, ext_cell)

            if obs.upgraded and len(castles) < (2 if obs.income >= 17 else 1) and eff_cap < 60:
                if crystal >= 240 + reserve_crystal:
                    prefer = workshops[0].pos if workshops else min(
                        (b.pos for b in obs.buildings), key=lambda p: dist(p, self.enemy_base), default=self.my_base
                    )
                    c_cell = self._pick_building_spot(
                        obs, 'castle', enemy_units, enemy_defenses,
                        extra_occ=extra_occ, extra_large=extra_large, prefer_near=prefer
                    )
                    if c_cell is not None:
                        place_building('castle', c_cell)
                elif obs.income >= 13 and combat_cnt >= 6 and crystal >= 165 and not (theme == 'bastion' and rnd < 25):
                    reserve_crystal = max(reserve_crystal, 240)

            if not workshops and total_trainers >= 2 and n_col >= 3 and obs.upgraded and (obs.income >= 15 or rnd >= 30) and reserve_crystal < 240:
                if crystal >= 115 + reserve_crystal + (80 if theme == 'bastion' else 0):
                    w_cell = self._pick_building_spot(
                        obs, 'workshop', enemy_units, enemy_defenses,
                        extra_occ=extra_occ, extra_large=extra_large
                    )
                    if w_cell is not None:
                        place_building('workshop', w_cell)

            can_extra_rax = obs.upgraded or (obs.income >= 15 and obs.pop >= eff_cap - 3)
            if can_extra_rax and eff_cap < 60 and (obs.pop >= eff_cap - 4 or (crystal >= 200 and total_trainers < 4)) and reserve_crystal < 240:
                if not (obs.upgraded and len(castles) == 0 and crystal >= 180):
                    if crystal >= 60 + reserve_crystal:
                        prefer = workshops[0].pos if workshops else (nearest_unclaimed.pos if nearest_unclaimed else self.my_base)
                        b_cell = self._pick_building_spot(
                            obs, 'barracks', enemy_units, enemy_defenses,
                            extra_occ=extra_occ, extra_large=extra_large, prefer_near=prefer
                        )
                        if b_cell is not None:
                            place_building('barracks', b_cell)

            if obs.upgraded and my_counts['ballista'] >= 1 and len(beacons) < 2 and not beacons_wip and rnd >= 35:
                if crystal >= 55 + reserve_crystal + 80:
                    front_bld = min(obs.buildings, key=lambda b: dist(b.pos, self.enemy_base))
                    b_cell = self._pick_building_spot(
                        obs, 'beacon', enemy_units, enemy_defenses,
                        extra_occ=extra_occ, extra_large=extra_large, prefer_near=self.enemy_base
                    )
                    if b_cell is not None and dist(b_cell, self.enemy_base) < dist(front_bld.pos, self.enemy_base):
                        place_building('beacon', b_cell)

        # ---- 6. Unit Training
        sorted_trainers = sorted(
            trainers_done,
            key=lambda b: (
                0 if b.kind == 'castle' else 1,
                0 if getattr(b, 'accelerated', False) else 1,
                len(b.queue),
                b.id
            )
        )

        en_knights = self.enemy_unit_hist.get('knight', 0)
        en_archers = self.enemy_unit_hist.get('archer', 0)
        en_spears = self.enemy_unit_hist.get('spear', 0) + self.enemy_unit_hist.get('sapper', 0)
        en_towers = sum(1 for kb in self.known_enemy_blds.values() if kb['kind'] in ('tower', 'castle')) + \
                    sum(1 for ob in self.opening_enemy_blds if ob['kind'] in ('tower', 'castle'))

        pop_used = obs.pop
        pop_cap = obs.pop_cap

        spendable = crystal if under_threat else max(0, crystal - reserve_crystal)

        for b in sorted_trainers:
            if pop_used >= pop_cap:
                break
            if len(b.queue) >= 1:
                if not (b.kind == 'castle' and len(b.queue) == 1 and b.pending_work % 2 == 1 and spendable >= 160):
                    continue

            desired = self._desired_unit_kind(
                obs, b, my_counts, combat_cnt,
                en_knights, en_archers, en_spears, en_towers,
                under_threat, theme, rnd
            )
            if desired is None:
                continue

            cost = self.game.UNITS[desired]['cost']
            if spendable >= cost and obs.can_train(b, desired)[0]:
                c.train(b, desired)
                spendable -= cost
                crystal -= cost
                pop_used += 1
                my_counts[desired] += 1
                if desired != 'scout':
                    combat_cnt += 1
            else:
                if not under_threat:
                    if b.kind == 'castle':
                        urgent_rax = (en_knights > my_counts['spear']) or (
                            my_counts['medic'] == 0 and (my_counts['knight'] >= 1 or my_counts['shield'] >= 3)
                        )
                        if len(b.queue) == 0 and spendable >= 40 and not urgent_rax:
                            spendable = max(0, spendable - cost)
                    else:
                        spendable = max(0, spendable - cost)

    def _desired_unit_kind(self, obs, trainer, my_counts, combat_cnt,
                           en_knights, en_archers, en_spears, en_towers,
                           under_threat, theme, rnd):
        if theme in ('plain', 'swamp') and my_counts['scout'] == 0 and rnd < 70 and not under_threat:
            return 'scout'

        if obs.upgraded and my_counts['scout'] == 0 and obs.income >= 11 and combat_cnt >= 6 and rnd < 450 and trainer.kind == 'barracks':
            return 'scout'

        n_knight = my_counts['knight']
        n_ball = my_counts['ballista']
        n_shield = my_counts['shield']
        n_spear = my_counts['spear']
        n_archer = my_counts['archer']
        n_medic = my_counts['medic']
        n_front = n_knight + n_shield + n_spear

        if under_threat:
            if obs.upgraded and trainer.kind == 'castle':
                if n_ball < 2 and n_front >= 3 and obs.crystal >= 130:
                    return 'ballista'
                if obs.income >= 9 or obs.crystal >= 80:
                    return 'knight'
            max_thr_spears = min(3, en_knights) if en_archers >= 4 else max(2, en_knights * 2)
            if en_knights >= 1 and n_spear < max_thr_spears:
                return 'spear'
            if n_archer < max(2, (n_shield + n_spear) * 2) and n_front >= 1:
                return 'archer'
            return 'shield'

        # ---- Tier 2 Army Composition (Castle prints Ballistas & Knights; Barracks prints support/Spears/Knights!)
        if obs.upgraded:
            want_ball = 3 if (en_towers >= 1 or theme in ('bastion', 'swamp')) else 2
            if combat_cnt >= 14:
                want_ball = 4
            if en_knights >= 3 and en_towers == 0:
                want_ball = 1 if (n_spear + n_knight < 6) else 2
            req_front_ball = 4 if en_knights >= 2 else 3
            if n_ball < want_ball and n_front >= req_front_ball and (trainer.kind == 'castle' or obs.income >= 13):
                return 'ballista'

            if trainer.kind == 'castle':
                return 'knight'

            want_medics = min(3, max(1, (n_knight + n_shield) // 4))
            if n_medic < want_medics and (n_knight >= 1 or n_shield >= 3):
                return 'medic'

            want_spears = min(3, en_knights) if en_archers >= 5 else (min(5, en_knights + 1) if en_knights >= 3 else (en_knights if en_knights >= 1 else 0))
            if n_spear < want_spears:
                return 'spear'

            want_shields = min(4, max(2, n_knight // 2 + 1)) if (en_towers >= 1 or en_archers >= 3) else 2
            if n_shield < want_shields:
                return 'shield'

            if theme != 'bastion':
                want_t2_archers = max(3, n_knight) if theme == 'swamp' else max(2, n_knight // 2)
                if en_spears >= 4:
                    want_t2_archers = max(want_t2_archers, min(6, en_spears // 2 + 2))
                min_k = 2 if theme == 'swamp' else 3
                if n_knight >= min_k and n_archer < want_t2_archers:
                    return 'archer'
            elif en_spears >= 4 and n_archer < min(5, en_spears // 2 + 2):
                return 'archer'

            if obs.income >= 9 or obs.crystal >= 80:
                return 'knight'
            return 'shield' if n_shield <= n_spear else 'spear'

        # ---- Tier 1 Army Composition: proportional Shields + Archers + early Medic
        want_medics_t1 = 2 if combat_cnt >= 11 else (1 if combat_cnt >= 5 and n_front >= 2 and n_archer >= 1 else 0)
        if n_medic < want_medics_t1:
            return 'medic'

        max_t1_spears = min(2, en_knights) if en_archers >= 4 else min(4, en_knights + 1)
        if en_knights >= 2 and n_spear < max_t1_spears:
            return 'spear'
        if en_knights == 1 and n_spear == 0 and n_archer >= 3:
            return 'spear'

        want_archer = max(1, int((combat_cnt + 1) * 0.56))
        want_shield = max(1, int((combat_cnt + 1) * 0.34))

        if n_front == 0:
            return 'shield'
        if n_shield < want_shield and n_shield <= n_archer:
            return 'shield'
        if n_archer < want_archer:
            return 'archer'
        if n_shield < want_shield + 1:
            return 'shield'
        return 'archer'

    # ------------------------------------------------------------------
    # Strategic Task Assignment
    # ------------------------------------------------------------------
    def _assign_tasks(self, obs, blocked, enemy_units, enemy_defenses, def_danger_cells):
        units = obs.units
        if not units:
            return {}, False, None, self.my_base, 0.0, 0.0

        core_blds = [b for b in obs.buildings if b.kind in ('base', 'collector', 'barracks', 'castle', 'workshop')]
        core_cells = [c for b in core_blds for c in b.cells] or list(self.game.my_base_cells)
        near_home_enemies = []
        for e in enemy_units:
            d_base = min(dist(e.pos, bc) for bc in self.game.my_base_cells)
            d_core = min(dist(e.pos, c) for c in core_cells)
            if self.game.theme == 'bastion':
                if d_base <= 11:
                    near_home_enemies.append((d_base, e))
            else:
                if d_base <= 12 or d_core <= 8:
                    near_home_enemies.append((d_core, e))
        near_home_enemies.sort(key=lambda x: x[0])

        enemy_threat_val = sum(
            self.game.UNITS[e.kind]['cost'] * (0.4 + 0.6 * e.hp / self.game.UNITS[e.kind]['hp'])
            for _, e in near_home_enemies if e.kind != 'medic'
        )
        base_threat_pos = near_home_enemies[0][1].pos if near_home_enemies else None
        near_defenders = [
            u for u in units
            if u.kind not in ('scout', 'medic', 'ballista') and min(dist(u.pos, c) for c in core_cells) <= 12
        ]
        def_val = sum(self.game.UNITS[u.kind]['cost'] for u in near_defenders)
        for b in obs.buildings:
            if b.build_left == 0 and b.kind in ('tower', 'castle'):
                if near_home_enemies and min(dist(b.pos, e.pos) for _, e in near_home_enemies) <= 6:
                    def_val += 110 if b.kind == 'tower' else 200
        under_threat = bool(enemy_threat_val >= 40 and enemy_threat_val > def_val * 0.75)

        my_combat = [u for u in units if u.kind != 'scout']
        my_power = sum(
            self.game.UNITS[u.kind]['cost'] * (0.5 + 0.5 * u.hp / self.game.UNITS[u.kind]['hp'])
            for u in my_combat
        )
        known_en_power = sum(self.game.UNITS[k]['cost'] * cnt for k, cnt in self.enemy_unit_hist.items())
        en_def_power = sum(
            140 if kb['kind'] == 'castle' else 85
            for kb in list(self.known_enemy_blds.values()) + self.opening_enemy_blds
            if kb['kind'] in ('tower', 'castle') and kb.get('build_left', 0) == 0
        )

        has_siege = any(u.kind == 'ballista' for u in my_combat)
        n_tanks = sum(1 for u in my_combat if u.kind in ('shield', 'knight', 'spear'))

        if self.game.theme == 'bastion':
            if (has_siege and n_tanks >= 4 and my_power >= known_en_power * 0.95) or obs.pop >= 40 or en_def_power == 0:
                self.rally_round_push = True
            elif my_power < max(150, known_en_power * 0.75) or n_tanks < 2:
                self.rally_round_push = False
        else:
            if obs.pop >= 44 or my_power >= max(160, (known_en_power + en_def_power) * 1.08) or (has_siege and n_tanks >= 3 and my_power >= known_en_power + 80):
                self.rally_round_push = True
            elif my_power < max(100, (known_en_power + en_def_power) * 0.72):
                self.rally_round_push = False
            if en_def_power == 0 and len(my_combat) >= 4 and my_power >= known_en_power * 0.85:
                self.rally_round_push = True

        d_from_my = self._bfs_from_adj(self.game.my_base_cells, blocked)
        d_to_en = self._bfs_from_adj(self.game.enemy_base_cells, blocked)

        enemy_army_danger = set(def_danger_cells)
        disks6 = self.rel_disks[6]
        for e in enemy_units:
            if e.kind not in ('medic', 'scout'):
                q0, r0 = e.pos
                for dq, dr in disks6:
                    enemy_army_danger.add((q0 + dq, r0 + dr))

        rally_cell = self.my_base
        total_d = min((d_from_my[n] for n in neighbors(self.enemy_base) if n in d_from_my), default=30)
        want_d = max(5, min(total_d - 8, int(total_d * (0.42 if self.game.theme == 'bastion' else 0.45))))
        safe_holy = [hc for h in obs.holy for hc in h.cells if hc not in enemy_army_danger]

        cand_rally = [
            c for c, dv in d_from_my.items()
            if c in d_to_en and 5 <= dv <= want_d + 2 and c not in enemy_army_danger and c not in self.swamps
        ]
        if cand_rally:
            rally_cell = min(cand_rally, key=lambda c: (
                abs(d_from_my[c] - want_d) * 2.5 + (min(dist(c, hc) for hc in safe_holy) * 0.25 if safe_holy else 0),
                d_from_my[c] + d_to_en[c],
                self.game.norm(c)
            ))
        else:
            cand_rally2 = [
                c for c, dv in d_from_my.items()
                if c in d_to_en and 4 <= dv <= want_d and c not in def_danger_cells and c not in self.swamps
            ]
            if cand_rally2:
                rally_cell = min(cand_rally2, key=lambda c: (abs(d_from_my[c] - want_d), d_from_my[c] + d_to_en[c], self.game.norm(c)))

        tasks = {}
        assigned = set()

        # 1. Proportionate Home Defense (never let ballista/medic satisfy defense quota!)
        if near_home_enemies and enemy_threat_val >= 15:
            covered_by_tower = any(
                b.build_left == 0 and b.kind in ('tower', 'castle') and min(dist(b.pos, e.pos) for _, e in near_home_enemies) <= 5
                for b in obs.buildings
            )
            if not (covered_by_tower and enemy_threat_val <= 55):
                cands = sorted(
                    [u for u in my_combat if u.kind not in ('ballista', 'medic') and dist(u.pos, base_threat_pos) <= 22],
                    key=lambda u: (
                        0 if dist(u.pos, base_threat_pos) <= 13 else 1,
                        dist(u.pos, base_threat_pos) // (2 if u.kind == 'knight' else 1),
                        dist(u.pos, base_threat_pos)
                    )
                )
                acc_def = 0.0
                for u in cands:
                    d_bt = dist(u.pos, base_threat_pos)
                    if d_bt > 14 and acc_def >= enemy_threat_val * 0.9:
                        break
                    tasks[u.id] = ('DEFEND', [base_threat_pos])
                    assigned.add(u.id)
                    acc_def += self.game.UNITS[u.kind]['cost']
                    if acc_def >= max(50, enemy_threat_val * 1.55):
                        break

        # 2. Scouts
        scouts = [u for u in units if u.kind == 'scout' and u.id not in assigned]
        for s in scouts:
            best_site = None
            for h in obs.holy:
                if h.holder == self.me and h.progress >= 10:
                    continue
                for hc in h.cells:
                    if any(dist(hc, e.pos) <= 5 for e in enemy_units if e.kind != 'medic'):
                        continue
                    if hc in def_danger_cells:
                        continue
                    score = dist(s.pos, hc) - (10 if h.holder == self.enemy else 0)
                    if best_site is None or score < best_site[0]:
                        best_site = (score, hc)
            if best_site is not None:
                tasks[s.id] = ('HOLY', [best_site[1]])
                assigned.add(s.id)
                continue

            my_balls = [u for u in units if u.kind == 'ballista']
            if my_balls:
                lead_ball = min(my_balls, key=lambda b: dist(b.pos, self.enemy_base))
                if dist(s.pos, lead_ball.pos) > 5:
                    tasks[s.id] = ('SCOUT', [lead_ball.pos])
                    assigned.add(s.id)
                    continue

            patrol_spots = [o.pos for o in obs.ores if dist(o.pos, self.my_base) >= 6] + [hc for h in obs.holy for hc in h.cells]
            for rc in ring(self.enemy_base, 8):
                if rc in self.cellset and self.game.walkable(rc) and rc not in blocked and rc not in def_danger_cells:
                    patrol_spots.append(rc)
                    break
            best_patrol = min(
                (p for p in patrol_spots if p not in def_danger_cells and not any(dist(p, e.pos) <= 4 for e in enemy_units)),
                key=lambda p: (self.scout_visit.get(p, -50) * 2 + dist(s.pos, p), self.game.norm(p)),
                default=rally_cell
            )
            tasks[s.id] = ('SCOUT', [best_patrol])
            assigned.add(s.id)

        # 3. Holy Site Capture (supports twin 2-cell central sites!)
        holy_cands = []
        for h in obs.holy:
            if h.holder == self.me and h.progress >= 10:
                continue
            valid_cells = [
                hc for hc in h.cells
                if hc not in def_danger_cells
                and (self.rally_round_push or obs.round >= 280 or not any(e.kind != 'medic' and dist(e.pos, hc) <= 5 for e in enemy_units))
            ]
            if not valid_cells:
                continue
            if any(u.id in assigned and min(dist(u.pos, hc) for hc in h.cells) <= 2 for u in units):
                continue
            holy_cands.append((h, valid_cells))

        holy_cands.sort(key=lambda item: (
            0 if (obs.round >= 270 or item[0].holder == self.enemy or min(dist(hc, self.my_base) for hc in item[1]) <= 13) else 1,
            min(dist(hc, self.my_base) for hc in item[1])
        ))

        max_holy_assign = len(holy_cands) if obs.round >= 270 else min(1, len(holy_cands))
        for h, valid_cells in holy_cands[:max_holy_assign]:
            best_pair = None
            for u in units:
                if u.id in assigned or u.kind not in ('knight', 'spear', 'shield', 'sapper'):
                    continue
                if self.game.theme == 'bastion' and obs.round <= 15 and u.kind == 'knight':
                    continue
                hc = min(valid_cells, key=lambda c: dist(u.pos, c))
                if dist(u.pos, hc) <= 5 or dist(hc, rally_cell) <= 4 or obs.round >= 270:
                    key = (dist(u.pos, hc) // (2 if u.kind == 'knight' else 1), u.id)
                    if best_pair is None or key < best_pair[0]:
                        best_pair = (key, u, hc)
            if best_pair is not None:
                _, u, hc = best_pair
                tasks[u.id] = ('HOLY', [hc])
                assigned.add(u.id)

        # 4. Macro Push Target
        push_targets = self.game.enemy_base_cells[:]
        en_blds_list = list(self.known_enemy_blds.values()) + self.opening_enemy_blds
        en_def_or_prod = [
            kb for kb in en_blds_list
            if kb['kind'] in ('tower', 'castle', 'barracks', 'collector', 'base')
        ]
        if my_combat and en_def_or_prod:
            avg_q = sum(u.pos[0] for u in my_combat) / len(my_combat)
            avg_r = sum(u.pos[1] for u in my_combat) / len(my_combat)
            best_bld = min(
                en_def_or_prod,
                key=lambda kb: (
                    0 if kb['kind'] in ('tower', 'castle') else (1 if kb['kind'] == 'base' else 2),
                    min(abs(c[0] - avg_q) + abs(c[1] - avg_r) for c in kb['cells'])
                )
            )
            if min(dist(u.pos, bc) for u in my_combat for bc in best_bld['cells']) <= 11:
                push_targets = list(best_bld['cells'])

        for u in units:
            if u.id in assigned:
                continue
            if self.rally_round_push:
                tasks[u.id] = ('PUSH', push_targets)
            else:
                tasks[u.id] = ('RALLY', [rally_cell])

        return tasks, under_threat, base_threat_pos, rally_cell, my_power, known_en_power

    # ------------------------------------------------------------------
    # Combat Targeting & Movement Resolution
    # ------------------------------------------------------------------
    def _assign_fire_orders(self, obs, c, staying_units):
        enemies_by_id = {e.id: e for e in obs.enemies}
        rem_hp = {e.id: e.hp for e in obs.enemies}

        for b in obs.buildings:
            if b.build_left > 0 or b.kind not in ('tower', 'castle'):
                continue
            rng = self.game.BUILDINGS[b.kind]['range']
            max_t = self.game.BUILDINGS[b.kind].get('targets', 1)
            cands = [e for e in obs.enemies if not e.building and any(dist(bc, e.pos) <= rng for bc in b.cells)]
            for _ in range(min(len(cands), max_t)):
                tgt = min(cands, key=lambda e: (e.hp, edist(b.pos, e), self.game.norm(e.pos)))
                rem_hp[tgt.id] -= self.game.damage(b.kind, tgt.kind)
                cands.remove(tgt)

        by_pos_enemy_unit = {e.pos: e for e in obs.enemies if not e.building}
        g_dmg = self.game.damage

        def target_value(kind):
            if kind == 'ballista': return 16
            if kind == 'medic': return 14
            if kind == 'knight': return 13
            if kind == 'archer': return 12
            if kind == 'tower': return 12
            if kind == 'castle': return 15
            if kind == 'base': return 14
            if kind == 'sapper': return 10
            if kind == 'spear': return 9
            if kind == 'shield': return 8
            return 6

        balls = [u for u in staying_units if u.kind == 'ballista' and u.can_fire and u.in_range]
        for u in balls:
            best = None
            for eid in u.in_range:
                e = enemies_by_id.get(eid)
                if e is None:
                    continue
                d_dmg = g_dmg('ballista', e.kind)
                eff_d = min(max(0, rem_hp[eid]), d_dmg)
                kill_b = 45 * target_value(e.kind) if 0 < rem_hp[eid] <= d_dmg else 0
                bld_b = 38 if e.building else 0
                hit_cell = min(e.cells, key=lambda ec: (dist(u.pos, ec), self.game.norm(ec)))
                splash_d = 0
                splash_kill = 0
                splash_hits = []
                for n in neighbors(hit_cell):
                    se = by_pos_enemy_unit.get(n)
                    if se is not None and se.id != eid:
                        sd = min(max(0, rem_hp[se.id]), 11)
                        splash_d += sd
                        if 0 < rem_hp[se.id] <= 11:
                            splash_kill += 30 * target_value(se.kind)
                        splash_hits.append(se.id)
                score = eff_d * 2.5 + splash_d * 2.5 + kill_b + splash_kill + bld_b + target_value(e.kind)
                if rem_hp[eid] <= 0 and splash_d == 0:
                    score -= 500
                key = (score, -e.hp, self.game.norm(e.pos))
                if best is None or key > best[0]:
                    best = (key, e, splash_hits)
            if best is not None:
                _, e, splash_hits = best
                c.attack(u, e)
                rem_hp[e.id] -= d_dmg
                for sid in splash_hits:
                    rem_hp[sid] -= 11

        others = [u for u in staying_units if u.kind not in ('medic', 'ballista') and u.can_fire and u.in_range]
        others.sort(key=lambda u: (len(u.in_range), u.id))

        for u in others:
            best = None
            for eid in u.in_range:
                e = enemies_by_id.get(eid)
                if e is None:
                    continue
                dmg = g_dmg(u.kind, e.kind)
                rhp = rem_hp[eid]
                if rhp <= 0:
                    score = -1000 + target_value(e.kind) - e.hp * 0.1
                else:
                    eff = min(rhp, dmg)
                    kill_b = 50 + 6 * target_value(e.kind) if rhp <= dmg else 0
                    score = eff * 2.0 + kill_b + target_value(e.kind) * 1.8 + dmg * 0.8 - rhp * 0.18
                key = (score, -e.hp, self.game.norm(e.pos))
                if best is None or key > best[0]:
                    best = (key, e, dmg)
            if best is not None:
                _, e, dmg = best
                c.attack(u, e)
                rem_hp[e.id] -= dmg

    def _plan_combat_and_moves(self, obs, c, blocked, tasks, enemy_units, enemy_defenses,
                                unit_threat_at, immediate_threat_at, def_danger_cells, rally_cell):
        units = obs.units
        if not units:
            return

        field_cache_1 = {}
        field_cache_2 = {}

        def get_macro_field(targets, fast=False):
            key = tuple(sorted(targets))
            cache = field_cache_2 if fast else field_cache_1
            if key not in cache:
                cache[key] = self._bfs_fast(key, blocked) if fast else self._bfs_from_adj(key, blocked)
            return cache[key]

        enemy_unit_pos = {e.pos for e in enemy_units}
        my_unit_at = {u.pos: u for u in units}
        my_trainer_exits = set()
        for b in obs.trainers(done=True):
            if b.queue and b.queue[0][1] <= 2:
                for bc in b.cells:
                    for n in neighbors(bc):
                        if self.game.walkable(n) and n not in blocked:
                            my_trainer_exits.add(n)

        want_stay = set()
        unit_move_cands = {}
        knight_charge_target = {}
        enemies_by_id = {e.id: e for e in obs.enemies}

        tanks = [u for u in units if u.kind in ('shield', 'knight', 'spear')]
        my_balls = [u for u in units if u.kind == 'ballista']
        my_medics = [u for u in units if u.kind == 'medic']
        infantry = [u for u in units if u.kind in ('shield', 'spear', 'archer', 'ballista')]
        infantry_anchor = min(infantry, key=lambda x: dist(x.pos, self.enemy_base)).pos if infantry else None

        wounded_healables = [
            u for u in units
            if u.kind not in ('medic', 'ballista') and u.hp < self.game.UNITS[u.kind]['hp']
        ]
        known_blds_all = list(self.known_enemy_blds.values()) + self.opening_enemy_blds
        my_def_blds = [b for b in obs.buildings if b.build_left == 0 and b.kind in ('tower', 'castle')]

        for u in units:
            role, goal_cells = tasks.get(u.id, ('PUSH', self.game.enemy_base_cells))

            local_retreat = False
            if role != 'DEFEND' and u.kind != 'scout' and enemy_units:
                near_en = obs.enemy_index.near(u.pos, 6)
                if near_en:
                    en_c = min(near_en, key=lambda e: dist(u.pos, e.pos)).pos
                    near_en_c = obs.enemy_index.near(en_c, 7)
                    near_my_c = [m for m in units if m.kind != 'scout' and dist(en_c, m.pos) <= 9]
                    en_v = sum(self.game.UNITS[e.kind]['cost'] for e in near_en_c if e.kind != 'medic')
                    my_v = sum(self.game.UNITS[m.kind]['cost'] for m in near_my_c)
                    for b in my_def_blds:
                        if min(dist(en_c, bc) for bc in b.cells) <= 6:
                            my_v += 110 if b.kind == 'tower' else 180
                    screening_ballista = u.kind in ('shield', 'spear', 'knight') and any(dist(u.pos, mb.pos) <= 4 for mb in my_balls)
                    if not screening_ballista and en_v > my_v * 1.45 and en_v >= 100:
                        local_retreat = True

            eff_goal = [rally_cell] if local_retreat else goal_cells
            is_fast = u.kind in ('knight', 'scout')
            field = get_macro_field(eff_goal, fast=is_fast)

            local_target = None
            if not local_retreat and (role == 'PUSH' or (role == 'RALLY' and self.rally_round_push)) and u.kind not in ('medic', 'sapper'):
                near_en = obs.enemy_index.near(u.pos, 7)
                if near_en:
                    if u.kind == 'knight':
                        local_target = min(near_en, key=lambda e: (
                            0 if e.kind in ('ballista', 'archer', 'medic') else 1,
                            dist(u.pos, e.pos), e.hp
                        ))
                    elif u.kind != 'ballista':
                        local_target = min(near_en, key=lambda e: (dist(u.pos, e.pos), e.hp))

            cur_d = field.get(u.pos, 999)
            cur_imm = immediate_threat_at(u.pos, u.kind)
            cur_thr = unit_threat_at(u.pos, u.kind)

            should_stay = False

            if u.kind == 'ballista':
                lethal = (cur_imm >= u.hp) or (
                    dist_min_melee(u.pos, enemy_units) <= 1 and cur_thr >= u.hp
                ) or any(dist(u.pos, e.pos) <= 2 and e.kind == 'knight' for e in enemy_units)
                if u.in_range and not lethal:
                    should_stay = True
                elif not u.can_fire and any(edist(u.pos, e) <= 6 for e in obs.enemies) and not lethal:
                    should_stay = True

            elif u.kind == 'medic':
                heal_near = any(dist(u.pos, w.pos) <= 2 for w in wounded_healables)
                if heal_near and cur_imm == 0 and cur_thr < u.hp and not local_retreat:
                    should_stay = True

            elif u.kind == 'knight':
                adj_enemies = [enemies_by_id[eid] for eid in u.in_range if eid in enemies_by_id]
                low_retreat = (
                    u.hp <= 85 and cur_thr >= u.hp
                    and any(dist(u.pos, m.pos) <= 5 for m in my_medics)
                )
                if adj_enemies and not low_retreat and not local_retreat:
                    high_charge = [
                        e for e in obs.enemies
                        if e.kind in ('ballista', 'archer', 'medic') and edist(u.pos, e) in (2, 3)
                    ]
                    if not high_charge:
                        should_stay = True
                if not local_retreat and role == 'RALLY' and not adj_enemies and dist(u.pos, rally_cell) <= 2:
                    should_stay = True
                if not local_retreat and role == 'PUSH' and not adj_enemies and not local_target and infantry_anchor:
                    if dist(u.pos, self.enemy_base) + 5 < dist(infantry_anchor, self.enemy_base) and dist(u.pos, self.enemy_base) > 9:
                        should_stay = True

            elif u.kind == 'archer':
                if u.in_range and not local_retreat:
                    in_tower = u.pos in def_danger_cells
                    knight_danger = any(e.kind == 'knight' and dist(u.pos, e.pos) <= 3 for e in enemy_units) and cur_thr >= u.hp
                    melee_danger = any(e.kind in ('spear', 'shield', 'sapper') and dist(u.pos, e.pos) == 1 for e in enemy_units)
                    has_medic_near = any(dist(u.pos, m.pos) <= 3 for m in my_medics)
                    can_kill_threat = any(
                        enemies_by_id[eid].hp <= self.game.damage('archer', enemies_by_id[eid].kind)
                        for eid in u.in_range if eid in enemies_by_id
                    )
                    if in_tower and not any(enemies_by_id[eid].kind in ('tower', 'castle') for eid in u.in_range if eid in enemies_by_id):
                        should_stay = False
                    elif (knight_danger or (melee_danger and has_medic_near)) and not can_kill_threat:
                        should_stay = False
                    else:
                        should_stay = True

            elif u.kind == 'scout':
                on_uncapped_holy = any(
                    any(dist(u.pos, hc) <= 2 for hc in h.cells) and not (h.holder == self.me and h.progress >= 10)
                    for h in obs.holy
                )
                if role == 'HOLY' and on_uncapped_holy and cur_imm == 0 and cur_thr < 18:
                    should_stay = True

            else:
                if u.in_range and not local_retreat:
                    if u.kind == 'shield' and u.hp <= 35 and cur_thr >= u.hp and any(dist(u.pos, m.pos) <= 4 for m in my_medics):
                        should_stay = False
                    else:
                        should_stay = True
                elif role == 'HOLY' and not local_retreat and any(
                    any(dist(u.pos, hc) <= 2 for hc in h.cells) and not (h.holder == self.me and h.progress >= 10)
                    for h in obs.holy
                ):
                    should_stay = True

            if should_stay:
                want_stay.add(u.id)

            cands = []
            nb1 = [n for n in self.nb_walk.get(u.pos, ()) if n not in blocked and n not in enemy_unit_pos]

            nearest_tank_en_d = 999
            if tanks and enemy_units:
                ne_any = min(enemy_units, key=lambda e: dist(u.pos, e.pos))
                nearest_tank_en_d = min(dist(t.pos, ne_any.pos) for t in tanks)

            if u.kind == 'knight':
                paths = []
                for c1 in nb1:
                    paths.append([c1])
                    if c1 not in self.swamps:
                        for c2 in self.nb_walk.get(c1, ()):
                            if c2 != u.pos and c2 not in blocked and c2 not in enemy_unit_pos:
                                paths.append([c1, c2])
                for p in paths:
                    end = p[-1]
                    ed = field.get(end, 999)
                    sc = (cur_d - ed) * 9.0
                    if local_target is not None:
                        sc += (dist(u.pos, local_target.pos) - dist(end, local_target.pos)) * 7.5
                    best_chg = None
                    if not local_retreat:
                        for e in obs.enemies:
                            if edist(end, e) <= 1:
                                val = 48 if e.kind in ('ballista', 'archer', 'medic') else (32 if e.kind in ('shield', 'sapper', 'collector', 'base') else 24)
                                if e.hp <= self.game.damage('knight', e.kind):
                                    val += 36
                                if best_chg is None or val > best_chg[0]:
                                    best_chg = (val, e)
                    if best_chg:
                        sc += best_chg[0]
                    thr_end = unit_threat_at(end, 'knight')
                    if u.hp <= 95 or local_retreat:
                        sc -= thr_end * 0.7
                    elif thr_end >= u.hp:
                        sc -= 45
                    elif end in def_danger_cells:
                        if not self.rally_round_push or not best_chg:
                            sc -= 30
                        elif len(tanks) <= 4 and best_chg[1].hp > self.game.damage('knight', best_chg[1].kind) and not any(
                            dist(mb.pos, bc) <= 8 for mb in my_balls for _, bcells in enemy_defenses for bc in bcells
                        ):
                            sc -= 36
                    if not local_retreat and role == 'PUSH' and not best_chg and not local_target and infantry_anchor:
                        if dist(end, self.enemy_base) + 5 < dist(infantry_anchor, self.enemy_base) and dist(end, self.enemy_base) > 9:
                            sc -= 20
                    sc += len(p) * 0.4
                    cands.append((sc, p, best_chg[1] if best_chg else None))

            elif u.kind == 'scout':
                paths = []
                for c1 in nb1:
                    paths.append([c1])
                    if c1 not in self.swamps:
                        for c2 in self.nb_walk.get(c1, ()):
                            if c2 != u.pos and c2 not in blocked and c2 not in enemy_unit_pos:
                                paths.append([c1, c2])
                for p in paths:
                    end = p[-1]
                    ed = field.get(end, 999)
                    sc = (cur_d - ed) * 12.0
                    imm_end = immediate_threat_at(end, 'scout')
                    thr_end = unit_threat_at(end, 'scout')
                    if imm_end > 0 or thr_end >= u.hp:
                        sc -= 105 + thr_end
                    elif thr_end > 0:
                        sc -= thr_end * 1.4
                    if end in def_danger_cells:
                        sc -= 120
                    cands.append((sc, p, None))

            else:
                en_blds_vis = [e for e in obs.enemies if e.building]
                for c1 in nb1:
                    ed = field.get(c1, 999)
                    sc = (cur_d - ed) * 11.0
                    if local_target is not None:
                        sc += (dist(u.pos, local_target.pos) - dist(c1, local_target.pos)) * 7.0
                    thr_end = unit_threat_at(c1, u.kind)
                    imm_end = immediate_threat_at(c1, u.kind)

                    if u.kind == 'ballista':
                        if c1 in def_danger_cells:
                            sc -= 95
                        if any(dist(c1, e.pos) <= 4 for e in enemy_units if e.kind != 'medic'):
                            sc -= 55
                        in_6_vis = any(edist(c1, e) <= 6 for e in obs.enemies)
                        at_6_bld = any(min(dist(c1, bc) for bc in kb['cells']) == 6 for kb in known_blds_all if kb['kind'] in ('tower', 'castle', 'base'))
                        if in_6_vis and not local_retreat:
                            sc += 18
                        elif at_6_bld and not local_retreat:
                            sc += 12
                        sc -= thr_end * 0.8

                    elif u.kind == 'archer':
                        if c1 in def_danger_cells:
                            sc -= 55
                        if thr_end >= u.hp or local_retreat:
                            sc -= thr_end * 0.8
                        elif imm_end > 0:
                            sc -= imm_end * 0.4
                        if not local_retreat and any(edist(c1, e) == 3 for e in obs.enemies):
                            sc += 12
                        if not local_retreat and enemy_units and tanks:
                            ne = min(enemy_units, key=lambda e: dist(c1, e.pos))
                            if dist(c1, ne.pos) < nearest_tank_en_d:
                                sc -= 14
                            elif any(dist(t.pos, ne.pos) < dist(c1, ne.pos) and dist(t.pos, c1) <= 3 for t in tanks):
                                sc += 7

                    elif u.kind == 'medic':
                        if wounded_healables:
                            nw = min(wounded_healables, key=lambda w: dist(c1, w.pos))
                            sc = (dist(u.pos, nw.pos) - dist(c1, nw.pos)) * 14.0
                            if dist(c1, nw.pos) <= 2:
                                sc += 25
                        elif tanks:
                            nt = min(tanks, key=lambda t: dist(t.pos, self.enemy_base))
                            sc = (dist(u.pos, nt.pos) - dist(c1, nt.pos)) * 10.0
                            if dist(c1, nt.pos) in (1, 2):
                                sc += 15
                        if c1 in def_danger_cells:
                            sc -= 65
                        if cur_imm > 0:
                            sc += (cur_imm - imm_end) * 2.2 + (cur_thr - thr_end) * 0.9
                        else:
                            sc -= imm_end * 2.2 + thr_end * 1.1

                    else:
                        if c1 in def_danger_cells and role != 'DEFEND':
                            if not self.rally_round_push:
                                sc -= 55
                            elif len(tanks) < 4 and not any(
                                dist(mb.pos, bc) <= 8 for mb in my_balls for _, bcells in enemy_defenses for bc in bcells
                            ):
                                sc -= 22
                        if local_retreat:
                            sc -= thr_end * 0.5
                        if u.kind == 'shield' and u.hp <= 35 and thr_end < cur_thr:
                            sc += 25
                        if u.kind == 'sapper':
                            if any(edist(c1, e) <= 1 for e in en_blds_vis):
                                sc += 32
                            elif en_blds_vis:
                                nbld = min(en_blds_vis, key=lambda e: edist(u.pos, e))
                                if edist(u.pos, nbld) <= 6:
                                    sc += (edist(u.pos, nbld) - edist(c1, nbld)) * 8.0
                            if c1 in def_danger_cells and not self.rally_round_push:
                                sc -= 35
                        if u.kind == 'spear':
                            if any(e.kind == 'knight' and dist(c1, e.pos) <= 2 for e in enemy_units):
                                sc += 18

                    if u.pos in my_trainer_exits and c1 not in my_trainer_exits:
                        sc += 4

                    cands.append((sc, [c1], None))

            cands.sort(key=lambda x: (x[0], -dist(x[1][-1], self.enemy_base)), reverse=True)
            unit_move_cands[u.id] = cands

        sub1_dest = {}
        sub1_claim = {}
        fixed_stay = set(want_stay)

        movers = []
        for u in units:
            if u.id in fixed_stay:
                continue
            cands = unit_move_cands.get(u.id, [])
            if not cands:
                fixed_stay.add(u.id)
                continue
            best_sc = cands[0][0]
            if best_sc > -2.5 or u.pos in my_trainer_exits:
                movers.append((best_sc, u))
            else:
                fixed_stay.add(u.id)

        movers.sort(key=lambda x: (
            0 if (x[1].kind == 'knight' or immediate_threat_at(x[1].pos, x[1].kind) >= x[1].hp) else 1,
            -x[0],
            x[1].id
        ))

        stay_cells = {u.pos: u.id for u in units if u.id in fixed_stay}
        mover_ids = {u.id for _, u in movers}
        chosen_paths = {}

        for _, u in movers:
            if u.id in sub1_dest:
                continue
            cands = unit_move_cands[u.id]
            picked = False
            for sc, p, chg in cands:
                if sc <= -15.0 and u.pos not in my_trainer_exits:
                    break
                c1 = p[0]
                if c1 in sub1_claim:
                    continue
                if c1 in stay_cells:
                    blocker_id = stay_cells[c1]
                    blocker = next((x for x in units if x.id == blocker_id), None)
                    if blocker and not blocker.in_range and blocker.kind not in ('ballista', 'medic') and u.pos not in sub1_claim:
                        del stay_cells[c1]
                        fixed_stay.discard(blocker.id)
                        sub1_dest[u.id] = c1
                        sub1_claim[c1] = u.id
                        sub1_dest[blocker.id] = u.pos
                        sub1_claim[u.pos] = blocker.id
                        chosen_paths[u.id] = p
                        chosen_paths[blocker.id] = [u.pos]
                        if chg:
                            knight_charge_target[u.id] = chg
                        picked = True
                        break
                    continue
                occ = my_unit_at.get(c1)
                if occ is None or occ.id in sub1_dest or occ.id in mover_ids:
                    sub1_dest[u.id] = c1
                    sub1_claim[c1] = u.id
                    chosen_paths[u.id] = p
                    if chg:
                        knight_charge_target[u.id] = chg
                    picked = True
                    break
            if not picked:
                fixed_stay.add(u.id)
                stay_cells[u.pos] = u.id

        changed = True
        while changed:
            changed = False
            for uid in list(sub1_dest):
                c1 = sub1_dest[uid]
                occ = my_unit_at.get(c1)
                if occ is not None and occ.id in fixed_stay:
                    u_obj = next(x for x in units if x.id == uid)
                    del sub1_claim[c1]
                    del sub1_dest[uid]
                    chosen_paths.pop(uid, None)
                    knight_charge_target.pop(uid, None)
                    fixed_stay.add(uid)
                    stay_cells[u_obj.pos] = uid
                    changed = True

        pos_after_sub1 = {}
        occ_sub1 = set()
        for u in units:
            p1 = sub1_dest.get(u.id, u.pos)
            pos_after_sub1[u.id] = p1
            occ_sub1.add(p1)

        sub2_claim = set()
        for u in units:
            if u.id not in chosen_paths:
                continue
            p = chosen_paths[u.id]
            if len(p) == 2:
                c1, c2 = p[0], p[1]
                if c1 in self.swamps or c2 in occ_sub1 or c2 in sub2_claim or c2 in blocked or c2 in enemy_unit_pos:
                    best_c2 = None
                    if c1 not in self.swamps:
                        for sc, cand_p, chg in unit_move_cands[u.id]:
                            if len(cand_p) == 2 and cand_p[0] == c1:
                                cc2 = cand_p[1]
                                if cc2 not in occ_sub1 and cc2 not in sub2_claim and cc2 not in blocked and cc2 not in enemy_unit_pos and sc > -5:
                                    best_c2 = (cc2, chg)
                                    break
                    if best_c2:
                        chosen_paths[u.id] = [c1, best_c2[0]]
                        sub2_claim.add(best_c2[0])
                        occ_sub1.discard(c1)
                        occ_sub1.add(best_c2[0])
                        if best_c2[1]:
                            knight_charge_target[u.id] = best_c2[1]
                    else:
                        chosen_paths[u.id] = [c1]
                else:
                    sub2_claim.add(c2)
                    occ_sub1.discard(c1)
                    occ_sub1.add(c2)

        for uid, p in chosen_paths.items():
            c.step(uid, p)
            if uid in knight_charge_target:
                c.attack(uid, knight_charge_target[uid])

        staying_units = [u for u in units if u.id in fixed_stay]
        self._assign_fire_orders(obs, c, staying_units)

    def act(self, obs):
        c = Commands()
        vis = self._vision_set(obs)
        self._update_enemy_memory(obs, vis)

        blocked = {b_c for b in obs.buildings for b_c in b.cells}
        for kb in self.known_enemy_blds.values():
            blocked.update(kb['cells'])
        for ob in self.opening_enemy_blds:
            blocked.update(ob['cells'])

        enemy_units, enemy_defenses, unit_threat_at, immediate_threat_at, def_danger_cells = \
            self._build_threat_helpers(obs)

        tasks, under_threat, base_threat_pos, rally_cell, my_power, known_en_power = self._assign_tasks(
            obs, blocked, enemy_units, enemy_defenses, def_danger_cells
        )

        self._plan_economy(
            obs, c, enemy_units, enemy_defenses, under_threat, base_threat_pos,
            my_power, known_en_power
        )

        self._plan_combat_and_moves(
            obs, c, blocked, tasks, enemy_units, enemy_defenses,
            unit_threat_at, immediate_threat_at, def_danger_cells, rally_cell
        )

        return c


def dist_min_melee(pos, enemy_units):
    best = 99
    for e in enemy_units:
        if e.kind not in ('medic', 'ballista', 'archer'):
            d = dist(pos, e.pos)
            if d < best:
                best = d
    return best
