from arena_sdk import *
from collections import deque

INF = 999

# tunable constants
UPGRADE_ROUND_LIMIT = 500
MIN_ARMY_PREUPGRADE = 6


class Bot:
    def _pnb(self, cell):
        return [(cell[0] + a, cell[1] + b) for a, b in self._pdirs]

    def setup(self, game):
        try:
            self._setup_impl(game)
        except Exception:
            # minimal fallback state so act() can idle safely instead of crashing
            self.game = game
            if not hasattr(self, '_pdirs'):
                self._pdirs = DIRS
            if not hasattr(self, 'idx'):
                self.idx = {}
            if not hasattr(self, '_beacon_built_total'):
                self._beacon_built_total = 0
            if not hasattr(self, 'forward_anchor'):
                self.forward_anchor = getattr(game, 'my_base', (0, 0))

    def _setup_impl(self, game):
        self.game = game
        self._pdirs = DIRS if game.me == 0 else tuple((-a, -b) for a, b in DIRS)
        self.cells = list(game.cells)
        self.idx = {c: i for i, c in enumerate(self.cells)}
        self.N = len(self.cells)
        self.nbrs = []
        for c in self.cells:
            lst = []
            for nb in neighbors(c):
                j = self.idx.get(nb)
                if j is not None:
                    lst.append(j)
            self.nbrs.append(lst)
        self.static_blocked = {i for i, c in enumerate(self.cells) if not game.walkable(c)}
        self.swamp_idx = {self.idx[c] for c in game.swamps if c in self.idx}
        # offsets by radius
        self.off_by_r = []
        for r in range(7):
            offs = []
            for dq in range(-r, r + 1):
                for dr in range(max(-r, -dq - r), min(r, -dq + r) + 1):
                    offs.append((dq, dr))
            self.off_by_r.append(offs)
        self._field_key = None
        self._fields = None
        base_blocked = set()
        for c in game.my_base_cells + game.enemy_base_cells:
            if c in self.idx:
                base_blocked.add(self.idx[c])
        self._compute_fields(base_blocked)
        # static holy distances (path, from base perimeters)
        try:
            fm = self._fields['mybase']; fe = self._fields['enemybase']
            self.holy_dist_my = []
            self.holy_dist_en = []
            for hf in self._fields['holy']:
                self.holy_dist_my.append(min((hf[self.idx[c]] for c in game.my_base_cells if c in self.idx), default=20))
                self.holy_dist_en.append(min((hf[self.idx[c]] for c in game.enemy_base_cells if c in self.idx), default=20))
        except Exception:
            self.holy_dist_my = []
            self.holy_dist_en = []
        # forward anchor: most-forward cell in the path-distance band 8..11 from my base
        self._beacon_built_total = 0
        self.forward_anchor = game.my_base
        try:
            fm = self._fields['mybase']; fe = self._fields['enemybase']
            best = None; best_key = None
            for cell, j in self.idx.items():
                if game.terrain(cell) != 'open':
                    continue
                dm = fm[j]
                if 8 <= dm <= 11 and fe[j] < INF:
                    key = (fe[j], abs(dm - 9), j)
                    if best_key is None or key < best_key:
                        best_key = key; best = cell
            if best is not None:
                self.forward_anchor = best
        except Exception:
            pass

    # ---------- BFS fields ----------
    def _bfs(self, sources, blocked):
        N = self.N
        d = [INF] * N
        q = deque()
        for s in sources:
            if 0 <= s < N and d[s] != 0:
                d[s] = 0
                q.append(s)
        nbrs = self.nbrs
        while q:
            cur = q.popleft()
            nd = d[cur] + 1
            for nb in nbrs[cur]:
                if d[nb] == INF and nb not in blocked:
                    d[nb] = nd
                    q.append(nb)
        return d

    def _perimeter(self, base_cells):
        out = set()
        for c in base_cells:
            for nb in neighbors(c):
                j = self.idx.get(nb)
                if j is not None and j not in self.static_blocked:
                    out.add(j)
        return out

    def _compute_fields(self, dyn_blocked_idx):
        blocked = self.static_blocked | set(dyn_blocked_idx)
        g = self.game
        f_my = self._bfs(self._perimeter(g.my_base_cells), blocked)
        f_en = self._bfs(self._perimeter(g.enemy_base_cells), blocked)
        f_holy = []
        for site in g.holy_sites:
            src = set()
            for cell in site:
                for c in cells_within(cell, 2):
                    j = self.idx.get(c)
                    if j is not None and j not in self.static_blocked:
                        src.add(j)
            f_holy.append(self._bfs(src, blocked))
        self._fields = {'mybase': f_my, 'enemybase': f_en, 'holy': f_holy}
        self._blocked_idx = blocked

    # ---------- main ----------
    def act(self, obs):
        try:
            return self._act_impl(obs)
        except Exception:
            return Commands()

    def _act_impl(self, obs):
        g = self.game
        rnd = obs.round
        idx = self.idx
        pnb = self._pnb
        c = Commands()
        if rnd % 97 == 1:
            try:
                c.think(f"r{rnd} eco+holy+siege")
            except Exception:
                pass

        my_units = list(obs.my_units())
        buildings = list(obs.buildings)
        e_units = list(obs.enemy_units())
        e_buildings = list(obs.enemy_buildings())
        enemy_by_id = {e.id: e for e in obs.enemies}
        occ_obs = None
        try:
            occ_obs = obs.occupied()
        except Exception:
            occ_obs = set()

        # dynamic building cells -> fields
        blocked_cells = set()
        for b in buildings + e_buildings:
            for cl in getattr(b, 'cells', [b.pos]):
                blocked_cells.add(cl)
        for ls in getattr(obs, 'last_seen', []):
            if getattr(ls, 'building', False):
                cells_ls = getattr(ls, 'cells', None)
                if cells_ls:
                    for cl in cells_ls:
                        blocked_cells.add(cl)
        for cl in g.my_base_cells + g.enemy_base_cells:
            blocked_cells.add(cl)
        key = frozenset(blocked_cells)
        if key != self._field_key:
            dyn_idx = {idx[cl] for cl in blocked_cells if cl in idx}
            self._compute_fields(dyn_idx)
            self._field_key = key
        F = self._fields
        f_mybase = F['mybase']; f_enbase = F['enemybase']; f_holy = F['holy']
        blocked_idx = self._blocked_idx

        # dynamic enemy field (to nearest visible enemy unit/building or enemy base)
        src = []
        for e in e_units:
            j = idx.get(e.pos)
            if j is not None:
                src.append(j)
        for b in e_buildings:
            for cl in getattr(b, 'cells', [b.pos]):
                j = idx.get(cl)
                if j is not None:
                    src.append(j)
        for cl in g.enemy_base_cells:
            j = idx.get(cl)
            if j is not None:
                src.append(j)
        f_enemy = self._bfs(src, blocked_idx)
        # field to enemy *units* only (avoid marching into towers/castles in normal posture)
        src_u = []
        for e in e_units:
            j = idx.get(e.pos)
            if j is not None:
                src_u.append(j)
        if src_u:
            f_enemy_units = self._bfs(src_u, blocked_idx)
        else:
            f_enemy_units = f_enemy
        # field to enemy combat units (exclude scout/medic screens that kite us apart)
        src_c = []
        for e in e_units:
            if e.kind in ('scout', 'medic'):
                continue
            j = idx.get(e.pos)
            if j is not None:
                src_c.append(j)
        f_enemy_combat = self._bfs(src_c, blocked_idx) if src_c else f_enemy_units

        # threat grids (lazy per defender kind)
        threat_cache = {}
        def threat_grid(dkind):
            if dkind in threat_cache:
                return threat_cache[dkind]
            arr = [0] * self.N
            for e in e_units:
                ek = e.kind
                if ek == 'medic':
                    continue
                if ek == 'ballista':
                    rad = 6
                elif ek == 'archer':
                    rad = 4
                elif ek in ('knight', 'scout'):
                    rad = 3
                else:
                    rad = 2
                dmg = g.damage(ek, dkind)
                if dmg <= 0:
                    continue
                eq, er = e.pos
                for dq, dr in self.off_by_r[rad]:
                    j = idx.get((eq + dq, er + dr))
                    if j is not None:
                        arr[j] += dmg
            for b in e_buildings:
                if b.kind in ('tower', 'castle') and getattr(b, 'build_left', 0) == 0:
                    dmg = g.damage(b.kind, dkind)
                    if dmg <= 0:
                        continue
                    cells_set = set()
                    for bc in getattr(b, 'cells', [b.pos]):
                        bq, br = bc
                        for dq, dr in self.off_by_r[5]:
                            cell = (bq + dq, br + dr)
                            if cell in idx:
                                cells_set.add(cell)
                    bcells = list(getattr(b, 'cells', [b.pos]))
                    for cell in cells_set:
                        if min(dist(cell, x) for x in bcells) <= 5:
                            arr[idx[cell]] += dmg
            threat_cache[dkind] = arr
            return arr

        def hexd(a, b):
            return dist(a, b)

        def edist_cells(pos, cells):
            return min((dist(pos, x) for x in cells), default=99)

        def defense_pen(cell, ukind):
            if push_ready and ukind in ('ballista', 'knight', 'sapper', 'spear', 'shield'):
                return 0.0
            pen = 0.0
            for b in e_buildings:
                if b.kind not in ('tower', 'castle') or getattr(b, 'build_left', 0) != 0:
                    continue
                d = edist_cells(cell, getattr(b, 'cells', [b.pos]))
                if ukind == 'ballista':
                    if d <= 5:
                        pen += (6 - d) * 30
                elif ukind == 'knight':
                    if d <= 5:
                        pen += (6 - d) * 7
                elif ukind in ('archer', 'medic', 'scout'):
                    if d <= 6:
                        pen += (7 - d) * 22
                else:
                    if d <= 6:
                        pen += (7 - d) * 20
            return pen

        UN = g.UNITS; BD = g.BUILDINGS
        def maxhp_of(kind):
            if kind in UN:
                return UN[kind]['hp']
            return BD[kind]['hp']

        def cost_of(kind):
            if kind in UN:
                return UN[kind]['cost']
            return BD.get(kind, {}).get('cost', 0)

        # counts
        cnt = {}
        for u in my_units:
            cnt[u.kind] = cnt.get(u.kind, 0) + 1
        trainers_all = [b for b in buildings if b.kind in ('barracks', 'castle')]
        trainers_done = [b for b in trainers_all if getattr(b, 'build_left', 0) == 0]
        for b in trainers_all:
            for q in getattr(b, 'queue', []) or []:
                try:
                    cnt[q[0]] = cnt.get(q[0], 0) + 1
                except Exception:
                    pass
        army_total = len(my_units) + sum(len(getattr(b, 'queue', []) or []) for b in trainers_all)

        b_total = {}
        b_done_c = {}
        for b in buildings:
            b_total[b.kind] = b_total.get(b.kind, 0) + 1
            if getattr(b, 'build_left', 0) == 0:
                b_done_c[b.kind] = b_done_c.get(b.kind, 0) + 1

        my_collectors_ore = set()
        for b in buildings:
            if b.kind == 'collector':
                ore_id = getattr(b, 'ore', None)
                if ore_id is not None:
                    my_collectors_ore.add(ore_id)

        # ore distances
        ore_my_dist = {}
        ore_en_dist = {}
        for o in obs.ores:
            dm = 99; de = 99
            for nb in neighbors(o.pos):
                j = idx.get(nb)
                if j is not None:
                    if f_mybase[j] < dm:
                        dm = f_mybase[j]
                    if f_enbase[j] < de:
                        de = f_enbase[j]
            ore_my_dist[o.id] = dm
            ore_en_dist[o.id] = de
        ores_sorted_my = sorted(obs.ores, key=lambda o: ore_my_dist.get(o.id, 99))
        home_ore_ids = [o.id for o in ores_sorted_my[:2]]
        income_est = 5 + 2 * b_done_c.get('collector', 0)
        for h in obs.holy:
            if getattr(h, 'holder', None) == g.me:
                income_est += 2

        # enemy visible composition (for adaptation)
        e_cnt = {}
        for e in e_units:
            e_cnt[e.kind] = e_cnt.get(e.kind, 0) + 1
        for ls in getattr(obs, 'last_seen', []):
            if not getattr(ls, 'building', False) and rnd - getattr(ls, 'round', 0) <= 12:
                e_cnt[ls.kind] = e_cnt.get(ls.kind, 0) + 1
        enemy_knights = e_cnt.get('knight', 0)
        enemy_archers = e_cnt.get('archer', 0)

        enemy_base_obj = None
        for b in e_buildings:
            if b.kind == 'base':
                enemy_base_obj = b
                break
        enemy_base_hp = enemy_base_obj.hp if enemy_base_obj else 1200

        holy_my = sum(1 for h in obs.holy if getattr(h, 'holder', None) == g.me)
        holy_en = sum(1 for h in obs.holy if getattr(h, 'holder', None) == g.enemy)
        holy_diff = holy_my - holy_en

        ballista_tot = cnt.get('ballista', 0)
        knight_tot = cnt.get('knight', 0)
        wrath_lead = (rnd >= 330 and holy_diff > 0)
        push_ready = False
        if not wrath_lead:
            if ballista_tot >= 2 and knight_tot >= 2 and army_total >= 12:
                push_ready = True
            elif knight_tot >= 4 and army_total >= 14:
                push_ready = True
            elif rnd >= 400 and army_total >= 14 and (ballista_tot >= 1 or knight_tot >= 3):
                push_ready = True
            elif enemy_base_hp <= 450 and army_total >= 10 and (knight_tot >= 2 or ballista_tot >= 1):
                push_ready = True
        if rnd < 80:
            advance_cap = 10
        elif rnd < 180:
            advance_cap = 11
        elif rnd < 330:
            advance_cap = 10
        else:
            advance_cap = 8
        if ballista_tot >= 2:
            advance_cap = min(advance_cap, 9)
        if push_ready:
            advance_cap = 0

        # ---------- holy assignment ----------
        holy_assign = {}  # uid -> site index
        kind_pref = {'scout': 0, 'spear': 1, 'shield': 2, 'archer': 3, 'sapper': 4, 'knight': 5}
        def site_arrival(u, si):
            hf = f_holy[si] if si < len(f_holy) else None
            j = idx.get(u.pos)
            if hf is not None and j is not None and hf[j] < INF:
                d = hf[j]
            else:
                d = edist_cells(u.pos, obs.holy[si].cells) + 4
            mv = UN[u.kind].get('move', 1)
            return (d + mv - 1) // mv

        def enemy_site_arrival(si):
            best = None
            hf = f_holy[si] if si < len(f_holy) else None
            cands = list(e_units)
            for ls in getattr(obs, 'last_seen', []):
                if not getattr(ls, 'building', False) and rnd - getattr(ls, 'round', 0) <= 15:
                    cands.append(ls)
            for e in cands:
                if hf is not None and e.pos in idx:
                    d = hf[idx[e.pos]]
                    if d >= INF:
                        continue
                else:
                    d = edist_cells(e.pos, obs.holy[si].cells)
                mv = UN.get(e.kind, {}).get('move', 1)
                arr = (d + mv - 1) // mv
                if best is None or arr < best:
                    best = arr
            if best is None:
                # from enemy base static
                if si < len(self.holy_dist_en):
                    best = max(1, self.holy_dist_en[si] // 2)
                else:
                    best = 20
            return best

        site_priorities = []
        for si, h in enumerate(obs.holy):
            holder = getattr(h, 'holder', None)
            prog = getattr(h, 'progress', 0)
            if holder == g.me:
                val = 2 + (3 if prog < 10 else 0)
            elif holder == g.enemy:
                val = 6
            else:
                if prog < 0:
                    val = 5
                elif prog > 0:
                    val = 5
                else:
                    val = 3
            if rnd >= 300:
                val += 2
            site_priorities.append((-val, si))
        site_priorities.sort()

        combat_holy_taken = 0
        for negv, si in site_priorities:
            h = obs.holy[si]
            holder = getattr(h, 'holder', None)
            prog = getattr(h, 'progress', 0)
            cells_h = list(getattr(h, 'cells', []))
            our_present = [u for u in my_units if edist_cells(u.pos, cells_h) <= 2]
            en_present = [e for e in e_units if edist_cells(e.pos, cells_h) <= 2]
            en_arr = enemy_site_arrival(si)
            desired = 0
            if holder == g.me and prog >= 10:
                if our_present:
                    desired = 1
                elif en_arr > 18 and rnd < 280:
                    desired = 0
                else:
                    desired = 1
            elif holder == g.me:
                desired = 1
            elif holder == g.enemy:
                if en_present:
                    desired = 2
                else:
                    desired = 1
                if rnd >= 300:
                    desired += 1
            else:
                if prog < 0:
                    desired = 2 if en_present else 1
                elif prog > 0:
                    desired = 1
                else:
                    # race
                    pool_tmp = [u for u in my_units if u.kind not in ('medic', 'ballista') and u.id not in holy_assign]
                    if pool_tmp:
                        best_arr = min(site_arrival(u, si) for u in pool_tmp)
                        has_scout = any(u.kind == 'scout' for u in pool_tmp)
                        if best_arr <= en_arr + 3 or has_scout:
                            desired = 1
                        else:
                            desired = 0
            # do not feed a lone unit into a superior enemy cluster at the site
            hf_si = f_holy[si] if si < len(f_holy) else None
            if hf_si is not None and holder != g.me:
                en_near5 = sum(1 for e in e_units if e.pos in idx and hf_si[idx[e.pos]] <= 5)
                our_near5 = sum(1 for u in my_units if u.pos in idx and hf_si[idx[u.pos]] <= 5)
                if en_near5 >= 3 and our_near5 <= 1:
                    desired = 0 if rnd < 330 else 1
            if holder == g.me and prog < 10 and en_present:
                desired = max(desired, 2)
            if desired <= 0:
                continue
            # pool sorted by score
            pool = []
            for u in my_units:
                if u.id in holy_assign:
                    continue
                if u.kind in ('medic', 'ballista'):
                    continue
                if en_present and u.kind == 'scout' and edist_cells(u.pos, cells_h) > 2:
                    continue
                if u.hp < maxhp_of(u.kind) * 0.3 and edist_cells(u.pos, cells_h) > 2:
                    continue
                arr = site_arrival(u, si)
                present = 0 if edist_cells(u.pos, cells_h) <= 2 else 1
                score = arr + kind_pref.get(u.kind, 3) * 1.5 + present * 2
                pool.append((score, arr, u))
            pool.sort(key=lambda t: (t[0], t[1], g.norm(t[2].pos)))
            lim = desired
            if holder == g.enemy and en_present:
                lim = desired
            taken = 0
            for score, arr, u in pool:
                if taken >= lim:
                    break
                if arr > max(24, en_arr + 10) and edist_cells(u.pos, cells_h) > 2 and rnd < 300:
                    continue
                if u.kind != 'scout' and edist_cells(u.pos, cells_h) > 2 and combat_holy_taken >= 2:
                    continue
                # combat units only travel to a site when already near it or the army is large;
                # otherwise the ball stays together and contests sites by presence
                if u.kind != 'scout' and edist_cells(u.pos, cells_h) > 4 and army_total < 10:
                    continue
                if u.kind != 'scout' and holder != g.me and edist_cells(u.pos, cells_h) > 2:
                    en5 = sum(1 for e in e_units if e.pos in idx and hf_si is not None and hf_si[idx[e.pos]] <= 5)
                    our5 = sum(1 for a in my_units if a.pos in idx and hf_si is not None and hf_si[idx[a.pos]] <= 5)
                    if en5 > our5 + 1:
                        continue
                holy_assign[u.id] = si
                if u.kind != 'scout':
                    combat_holy_taken += 1
                taken += 1

        # defense emergency: enemies close to my base
        defense_emergency = False
        for e in e_units:
            j = idx.get(e.pos)
            if j is not None and f_mybase[j] <= 12:
                defense_emergency = True
                break

        # retreat assignment (without a medic, wounded troops hold the line longer)
        has_medic_alive = any(u.kind == 'medic' for u in my_units)
        retreat_ids = set()
        for u in my_units:
            if u.kind in ('medic', 'ballista'):
                continue
            mx = maxhp_of(u.kind)
            th = getattr(u, 'threat', 0) or 0
            if has_medic_alive:
                crit = (u.hp <= mx * 0.35) or (th > 0 and u.hp <= th and u.hp <= mx * 0.55)
            else:
                crit = (u.hp <= mx * 0.25) or (th > 0 and u.hp <= th and u.hp <= mx * 0.35)
            if crit:
                if u.id in holy_assign:
                    si = holy_assign[u.id]
                    if getattr(obs.holy[si], 'progress', 0) >= 8 and getattr(obs.holy[si], 'holder', None) == g.me:
                        continue
                retreat_ids.add(u.id)

        # ---------- economy ----------
        vc = obs.crystal
        upgraded = bool(getattr(obs, 'upgraded', False))
        upgrading = getattr(obs, 'upgrade_left', None) is not None
        placed = []  # (kind, center, cells set)
        placed_ore = set()
        pop_virt = obs.pop
        planned_cnt = dict(cnt)

        def spot_ok(kind, cell):
            if vc < BD[kind]['cost']:
                return False
            cells_b = g.build_cells(kind, cell)
            for cl in cells_b:
                if g.terrain(cl) != 'open':
                    return False
                if cl in occ_obs:
                    return False
                for (_, _, pc) in placed:
                    if cl in pc:
                        return False
            radius = 1 if len(cells_b) > 1 else 0
            for (pk, pc_center, pcells) in placed:
                prad = 1 if len(pcells) > 1 else 0
                gap = dist(cell, pc_center) - (radius + prad)
                if gap <= 0:
                    return False
                if (radius + prad) and gap == 1:
                    return False
            return True

        def do_build(kind, cell, ore=None):
            nonlocal vc
            cost = BD[kind]['cost']
            if vc < cost:
                return False
            c.build(kind, cell, ore.id if ore is not None else None)
            vc -= cost
            placed.append((kind, tuple(cell), set(g.build_cells(kind, cell))))
            if ore is not None:
                placed_ore.add(ore.id)
                my_collectors_ore.add(ore.id)
            return True

        spots_cache = {}
        def get_spots(kind, near, limit=12):
            kk = (kind, tuple(near) if near else None, limit)
            if kk in spots_cache:
                return spots_cache[kk]
            try:
                res = obs.build_spots(kind, near=near, limit=limit)
            except Exception:
                res = []
            spots_cache[kk] = res
            return res

        collector_spots_map = None
        def get_collector_map():
            nonlocal collector_spots_map
            if collector_spots_map is not None:
                return collector_spots_map
            m = {}
            try:
                for (cell, ore) in obs.collector_spots():
                    m.setdefault(ore.id, []).append(cell)
            except Exception:
                pass
            collector_spots_map = m
            return m

        def can_spend(cost, category):
            if vc < cost:
                return False
            if upgraded or upgrading:
                return True
            if category == 'essential':
                return True
            if category == 'train':
                if planned_cnt_total() < 6 and rnd < 80:
                    return True
                if planned_cnt_total() < 4 and defense_emergency:
                    return True
                # keep producing cheap units; only hard-save for upgrade late
                buf = 320 if rnd >= 85 else 60
                return vc - cost >= buf
            if category == 'expansion':
                if not upgraded and rnd >= 60:
                    return vc >= 330  # do not drain the upgrade fund late in the pre-upgrade phase
                return vc >= 205
            return vc >= cost

        def planned_cnt_total():
            return sum(planned_cnt.values())

        # 1) first barracks
        trainers_total_virt = b_total.get('barracks', 0) + b_total.get('castle', 0)
        if b_total.get('barracks', 0) + b_total.get('castle', 0) == 0 and vc >= 60:
            spots = get_spots('barracks', g.enemy_base, limit=14)
            # score spots: forward but leave collector room
            best = None; best_sc = None
            home_ore_cells = [o.pos for o in obs.ores if o.id in home_ore_ids]
            for sp in spots:
                if not spot_ok('barracks', sp):
                    continue
                fcells = g.build_cells('barracks', sp)
                # forwardness: dist to enemy base smaller better
                sc = dist(sp, g.enemy_base) * 2
                # collector interference: footprint near home ores
                for oc in home_ore_cells:
                    dmin = min(dist(x, oc) for x in fcells)
                    if dmin <= 2:
                        sc += 15
                if best_sc is None or sc < best_sc:
                    best_sc = sc; best = sp
            if best is not None:
                if do_build('barracks', best):
                    b_total['barracks'] = b_total.get('barracks', 0) + 1
                    trainers_total_virt += 1

        # 2) home collectors
        for oid in home_ore_ids:
            if oid in my_collectors_ore or oid in placed_ore:
                continue
            ore_obj = next((o for o in obs.ores if o.id == oid), None)
            if ore_obj is None:
                continue
            if getattr(ore_obj, 'collector_owner', None) == g.enemy:
                continue
            if vc < 65:
                break
            cmap = get_collector_map()
            cells_try = cmap.get(oid, [])
            # prefer cells farther from placed barracks (spot_ok handles) and closer to base
            cells_try = sorted(cells_try, key=lambda cl: dist(cl, g.my_base))
            for cell in cells_try:
                if spot_ok('collector', cell):
                    if do_build('collector', cell, ore_obj):
                        b_total['collector'] = b_total.get('collector', 0) + 1
                    break

        # 2b) second barracks ASAP (production capacity is decisive early)
        if trainers_total_virt < 2 and vc >= 60:
            spots2 = get_spots('barracks', self.forward_anchor, limit=30)
            best2 = None; best2_sc = None
            for sp in spots2:
                if not spot_ok('barracks', sp):
                    continue
                sc2 = dist(sp, self.forward_anchor) * 2 + dist(sp, g.enemy_base) * 0.3
                if best2_sc is None or sc2 < best2_sc:
                    best2_sc = sc2; best2 = sp
            if best2 is not None:
                if do_build('barracks', best2):
                    b_total['barracks'] = b_total.get('barracks', 0) + 1
                    trainers_total_virt += 1

        # 3) upgrade
        if not upgraded and not upgrading and vc >= 320 and rnd <= UPGRADE_ROUND_LIMIT:
            c.upgrade()
            vc -= 320
            upgrading = True

        # training helper
        queue_virt = {b.id: len(getattr(b, 'queue', []) or []) for b in trainers_all}
        def choose_kind(trainer):
            # returns kind or None
            tot = planned_cnt_total()
            if not upgraded:
                desired_c = {
                    'scout': 1 if rnd < 250 else 2,
                    'spear': 1 + (2 if enemy_knights >= 2 else 0),
                    'shield': 4 + (1 if enemy_archers >= 2 else 0) + (1 if enemy_archers >= 4 else 0),
                    'archer': 8,
                    'medic': (1 if tot >= 3 else 0) + (1 if tot >= 8 else 0),
                    'sapper': 0,
                    'knight': 0, 'ballista': 0,
                }
                order = ['scout', 'medic', 'shield', 'archer', 'spear']
                if trainer.kind == 'castle':
                    order = ['shield', 'spear', 'archer', 'scout', 'medic']
            else:
                tt = max(tot + 6, 14)
                desired_c = {
                    'knight': int(tt * 0.32 + 0.5),
                    'spear': int(tt * 0.22 + 0.5) + (2 if enemy_knights >= 3 else 0),
                    'shield': int(tt * 0.18 + 0.5) + (1 if enemy_archers >= 3 else 0),
                    'archer': int(tt * 0.14 + 0.5),
                    'ballista': 3 if tot < 20 else (3 if tot < 35 else 4),
                    'medic': min(3, max(1 if tot >= 5 else 0, tot // 9)),
                    'scout': 1 if tot < 25 else 2,
                    'sapper': 0,
                }
                if push_ready:
                    desired_c['ballista'] += 1
                if trainer.kind == 'castle':
                    order = ['knight', 'ballista', 'spear', 'shield', 'archer', 'medic', 'scout']
                else:
                    order = ['spear', 'knight', 'shield', 'archer', 'ballista', 'medic', 'scout']
            best = None; best_def = 0
            for k in order:
                if not upgraded and UN[k].get('tier2'):
                    continue
                deficit = desired_c.get(k, 0) - planned_cnt.get(k, 0)
                # tie-break by order position (earlier better): encode
                score = deficit * 10 - order.index(k) * 0.1
                if deficit > 0 and score > best_def:
                    # check affordability later
                    best_def = score; best = k
            if best is not None:
                # affordability fallback in caller
                return best, desired_c, order
            # all desired met: fallback cheapest useful
            if not upgraded:
                return 'spear', desired_c, order
            # pick lowest proportion kind
            return 'knight', desired_c, order

        def do_trains(desired_q):
            nonlocal vc, pop_virt
            did = False
            # castle first (speed), then barracks by queue length
            trs = sorted(trainers_done, key=lambda b: (0 if b.kind == 'castle' else 1, queue_virt.get(b.id, 0)))
            for tr in trs:
                while queue_virt.get(tr.id, 0) < desired_q:
                    if pop_virt >= obs.pop_cap:
                        return did
                    kind, desired_c, order = choose_kind(tr)
                    # wish list: deficit>0 kinds, expensive siege/knight boosted
                    wish = []
                    for k in order:
                        if UN[k].get('tier2') and not upgraded:
                            continue
                        deficit = desired_c.get(k, 0) - planned_cnt.get(k, 0)
                        if deficit <= 0:
                            continue
                        eff = deficit
                        if k == 'ballista' and planned_cnt.get('ballista', 0) < 2:
                            eff += 3
                        if k == 'knight' and planned_cnt.get('knight', 0) < 3:
                            eff += 2
                        if k == 'scout' and planned_cnt.get('scout', 0) < 1 and planned_cnt_total() < 5:
                            eff += 6
                        if k == 'medic' and planned_cnt.get('medic', 0) < 1 and planned_cnt_total() >= 3:
                            eff += 5
                        if k == 'shield' and enemy_archers >= 2 and planned_cnt.get('shield', 0) < 3:
                            eff += 2
                        wish.append((-eff, order.index(k), k))
                    wish.sort()
                    chosen = None
                    waited = False
                    if wish:
                        topk = wish[0][2]
                        topcost = UN[topk]['cost']
                        if topcost <= vc and can_spend(topcost, 'train'):
                            chosen = topk
                        elif topk in ('knight', 'ballista'):
                            # train a cheap filler only if we can still afford the expensive wish afterwards
                            filler = None
                            for _, _, k2 in wish[1:]:
                                if k2 in ('knight', 'ballista'):
                                    continue
                                if UN[k2]['cost'] <= vc - topcost and can_spend(UN[k2]['cost'], 'train'):
                                    filler = k2
                                    break
                            if filler is not None:
                                chosen = filler
                            else:
                                waited = True  # save for knight/ballista, do not drain on spears
                        elif topk in ('scout', 'medic'):
                            waited = True  # first scout/medic are worth waiting a few rounds for
                        else:
                            for _, _, k2 in wish:
                                if UN[k2]['cost'] <= vc and can_spend(UN[k2]['cost'], 'train'):
                                    chosen = k2
                                    break
                    if chosen is None and not waited and not wish:
                        # all desired met: overflow into the strongest cheap kinds
                        fb_order = ['archer', 'shield', 'spear', 'medic'] if not upgraded else ['knight', 'archer', 'shield', 'spear']
                        for k2 in fb_order:
                            if UN[k2].get('tier2') and not upgraded:
                                continue
                            if UN[k2]['cost'] <= vc and can_spend(UN[k2]['cost'], 'train'):
                                chosen = k2
                                break
                    if chosen is None:
                        break
                    c.train(tr, chosen)
                    vc -= UN[chosen]['cost']
                    pop_virt += 1
                    queue_virt[tr.id] = queue_virt.get(tr.id, 0) + 1
                    planned_cnt[chosen] = planned_cnt.get(chosen, 0) + 1
                    did = True
            return did

        if upgraded or upgrading:
            dq = 2
            if vc > 380:
                dq = 3
            if vc > 650:
                dq = 4
            do_trains(dq)
        else:
            # pre-upgrade: queue 1, more only if army small
            do_trains(1)
            if planned_cnt_total() < MIN_ARMY_PREUPGRADE:
                do_trains(2)

        # 4) expansion collectors (our half)
        def desired_neutral_ores():
            out = []
            cmap_ores = []
            for o in obs.ores:
                if o.id in my_collectors_ore or o.id in placed_ore:
                    continue
                owner = getattr(o, 'collector_owner', None)
                if owner is not None:
                    continue
                if getattr(o, 'left', None) is not None and o.left <= 0:
                    continue
                dm = ore_my_dist.get(o.id, 99); de = ore_en_dist.get(o.id, 99)
                if dm <= de + 1 or push_ready:
                    cmap_ores.append(o)
            cmap_ores.sort(key=lambda o: (ore_my_dist.get(o.id, 99) - ore_en_dist.get(o.id, 99), ore_my_dist.get(o.id, 99)))
            return cmap_ores

        neutral = desired_neutral_ores()
        built_exp = 0
        for ore_obj in neutral:
            if built_exp >= 2:
                break
            if vc < 65 or not can_spend(65, 'expansion'):
                break
            cmap = get_collector_map()
            for cell in sorted(cmap.get(ore_obj.id, []), key=lambda cl: dist(cl, g.my_base)):
                if spot_ok('collector', cell):
                    if do_build('collector', cell, ore_obj):
                        b_total['collector'] = b_total.get('collector', 0) + 1
                        built_exp += 1
                    break

        # 5) second trainer / castle
        pop_cap_now = obs.pop_cap
        trainers_under = sum(1 for b in buildings if b.kind in ('barracks', 'castle') and getattr(b, 'build_left', 0) > 0)
        eff_cap = min(60, pop_cap_now + 10 * trainers_under)
        need_trainer = False
        if trainers_total_virt < 1:
            need_trainer = True
        elif trainers_total_virt < 5 and eff_cap - pop_virt <= 2 and vc > 120:
            need_trainer = True
        elif rnd > 180 and trainers_total_virt < 2 and income_est >= 12:
            need_trainer = True
        elif trainers_total_virt < 3 and pop_virt >= eff_cap - 6 and vc > 170:
            need_trainer = True
        elif rnd > 320 and trainers_total_virt < 3 and income_est >= 16:
            need_trainer = True

        if need_trainer and vc >= 60 and can_spend(60, 'expansion'):
            # prefer castle if upgraded, no castle yet, rich
            castle_wanted = upgraded and b_total.get('castle', 0) == 0 and vc >= 320 and (rnd > 110 or pop_cap_now - pop_virt <= 2)
            built_trainer = False
            if castle_wanted and vc >= 240:
                spots = get_spots('castle', self.forward_anchor, limit=12)
                if not spots:
                    spots = get_spots('castle', g.my_base, limit=12)
                for sp in spots:
                    if spot_ok('castle', sp):
                        if do_build('castle', sp):
                            b_total['castle'] = b_total.get('castle', 0) + 1
                            trainers_total_virt += 1
                            built_trainer = True
                        break
            if not built_trainer and vc >= 60:
                near_pt = self.forward_anchor if rnd > 60 else g.my_base
                spots = get_spots('barracks', near_pt, limit=12)
                if not spots:
                    spots = get_spots('barracks', g.my_base, limit=12)
                for sp in spots:
                    if spot_ok('barracks', sp):
                        if do_build('barracks', sp):
                            b_total['barracks'] = b_total.get('barracks', 0) + 1
                            trainers_total_virt += 1
                        break

        # 6) beacon chain toward nearest desired ore not buildable
        if vc >= 140 and can_spend(55, 'expansion') and b_total.get('beacon', 0) < 3 and self._beacon_built_total < 3:
            # any beacon etc under construction?
            under = any(getattr(b, 'build_left', 0) > 0 and b.kind in ('beacon', 'barracks', 'castle', 'tower') for b in buildings)
            if not under and neutral:
                cmap = get_collector_map()
                target_ore = None
                for ore_obj in neutral:
                    if ore_obj.id not in cmap:
                        target_ore = ore_obj
                        break
                if target_ore is not None:
                    spots = get_spots('beacon', target_ore.pos, limit=12)
                    best = None; best_d = 999
                    for sp in spots:
                        if not spot_ok('beacon', sp):
                            continue
                        # prefer our-side spots (by path distance to bases)
                        spj = idx.get(sp)
                        if spj is not None and f_mybase[spj] > f_enbase[spj] + 2:
                            continue
                        if defense_pen(sp, 'scout') > 30:
                            continue
                        d = dist(sp, target_ore.pos)
                        if d < best_d:
                            best_d = d; best = sp
                    if best is not None and best_d <= 8:
                        if do_build('beacon', best):
                            b_total['beacon'] = b_total.get('beacon', 0) + 1
                            self._beacon_built_total += 1

        # 7) workshop
        if b_total.get('workshop', 0) == 0 and vc >= 115 + 180 and rnd > 90 and len(trainers_done) >= 2 and can_spend(115, 'expansion'):
            first_tr = trainers_done[0]
            spots = get_spots('workshop', first_tr.pos, limit=20)
            best = None; best_cov = -1
            for sp in spots:
                if not spot_ok('workshop', sp):
                    continue
                wcells = g.build_cells('workshop', sp)
                cov = 0
                for tr in trainers_done:
                    tcells = getattr(tr, 'cells', [tr.pos])
                    dmin = min(dist(x, y) for x in wcells for y in tcells)
                    if dmin <= 3:
                        cov += 1
                if cov > best_cov:
                    best_cov = cov; best = sp
            if best is not None and best_cov >= 2:
                if do_build('workshop', best):
                    b_total['workshop'] = 1

        # 8) defensive tower
        tower_wanted = False
        tower_near = g.my_base
        if defense_emergency and b_total.get('tower', 0) < 2 and vc >= 280:
            tower_wanted = True
            tower_near = g.my_base
        elif not upgraded and rnd >= 55 and b_total.get('tower', 0) == 0 and vc >= 400 and holy_diff < 0:
            # forward anchor tower when losing the holy-site economy war
            tower_wanted = True
            tower_near = self.forward_anchor
        elif rnd > 200 and b_total.get('tower', 0) == 0 and vc >= 420 and income_est >= 14:
            # one tower at base area as insurance if rich
            tower_wanted = True
        if tower_wanted and vc >= 110 and can_spend(110, 'expansion'):
            spots = get_spots('tower', tower_near, limit=12)
            for sp in spots:
                if spot_ok('tower', sp):
                    if do_build('tower', sp):
                        b_total['tower'] = b_total.get('tower', 0) + 1
                    break

        # second train pass if still rich (after buildings)
        if (upgraded or upgrading) and vc > 320:
            do_trains(3 if vc > 450 else 2)

        # ---------- unit micro ----------
        ally_pos = {u.pos: u for u in my_units}
        enemy_pos_set = {e.pos for e in e_units}
        # nearest enemy unit dist per unit
        nearest_enemy = {}
        for u in my_units:
            best = 99; be = None
            for e in e_units:
                d = dist(u.pos, e.pos)
                if d < best:
                    best = d; be = e
            nearest_enemy[u.id] = (best, be)

        # front-line reference: closest (to enemy combat) friendly melee unit
        melee_front_fe = 99
        for v in my_units:
            if v.kind in ('spear', 'shield', 'knight', 'sapper') and v.pos in idx:
                fv = f_enemy_combat[idx[v.pos]]
                if fv < melee_front_fe:
                    melee_front_fe = fv
        if melee_front_fe >= 99:
            melee_front_fe = 99

        def nearest_ally_dist(cell, exclude_id):
            best = 99
            for v in my_units:
                if v.id == exclude_id:
                    continue
                d = dist(cell, v.pos)
                if d < best:
                    best = d
                    if best <= 2:
                        break
            return best

        def attack_score(att_kind, e):
            try:
                dmg = g.damage(att_kind, e.kind)
            except Exception:
                dmg = 5
            if dmg <= 0:
                return -10000
            sc = min(dmg, e.hp)
            if dmg >= e.hp:
                sc += 35
            mx = maxhp_of(e.kind)
            co = cost_of(e.kind)
            sc += co * 0.12
            sc += (mx - e.hp) * 0.02
            if e.kind == 'base':
                sc += 220 if att_kind in ('ballista', 'sapper') else 40
            if getattr(e, 'building', False):
                if att_kind not in ('ballista', 'sapper'):
                    sc -= 70
                else:
                    # ballista/sapper building focus
                    if e.kind in ('tower', 'castle'):
                        sc += 25
                    elif e.kind in ('barracks',):
                        sc += 20
                    elif e.kind == 'collector':
                        sc += 5
            else:
                # unit preferences
                if att_kind == 'knight' and e.kind in ('archer', 'medic', 'ballista', 'shield', 'sapper'):
                    sc += 18
                if att_kind == 'spear' and e.kind in ('knight', 'scout'):
                    sc += 12
                if att_kind == 'archer' and e.kind in ('spear', 'sapper', 'medic'):
                    sc += 10
                if att_kind == 'shield' and e.kind == 'archer':
                    sc += 10
                if att_kind == 'ballista':
                    # splash cluster bonus: enemies near target
                    cl = 0
                    for oe in e_units:
                        if oe.id != e.id and dist(oe.pos, e.pos) <= 1:
                            cl += 1
                    sc += cl * 6
            sc -= e.hp * 0.03
            return sc

        def best_target(att_kind, targets):
            best = None; bs = -1e18
            for e in targets:
                s = attack_score(att_kind, e)
                if s > bs + 1e-9 or (best is not None and abs(s - bs) <= 1e-9 and g.norm(e.pos) < g.norm(best.pos)):
                    bs = s; best = e
            return best, bs

        def enemies_adjacent(cell):
            out = []
            for e in e_units:
                if dist(cell, e.pos) <= 1:
                    out.append(e)
            for b in e_buildings:
                if edist_cells(cell, getattr(b, 'cells', [b.pos])) <= 1:
                    out.append(b)
            return out

        # medic heal targets
        wounded_allies = [u for u in my_units if u.hp < maxhp_of(u.kind) and u.kind not in ('medic', 'ballista')]

        # ball objective: nearest contestable holy site (whole army moves there together)
        ball_site = None
        if not push_ready and not defense_emergency and army_total >= 8 and len(f_holy) == len(obs.holy):
            best_bs = None; best_bsc = None
            for si, h in enumerate(obs.holy):
                if getattr(h, 'holder', None) == g.me:
                    continue
                hf = f_holy[si]
                our_arr = min((hf[idx[u.pos]] for u in my_units if u.kind not in ('scout', 'medic') and u.pos in idx), default=99)
                en_arr = min((hf[idx[e.pos]] for e in e_units if e.pos in idx), default=30)
                if our_arr >= 90:
                    continue
                bsc = our_arr * 0.5 + max(0, our_arr - en_arr) * 3 + (15 if getattr(h, 'holder', None) == g.enemy else 0)
                if best_bsc is None or bsc < best_bsc:
                    best_bsc = bsc; ball_site = si

        # roles
        roles = {}
        for u in my_units:
            if u.kind == 'medic':
                roles[u.id] = ('medic', None)
            elif u.kind == 'ballista':
                roles[u.id] = ('ballista', None)
            elif u.id in retreat_ids:
                roles[u.id] = ('retreat', None)
            elif u.id in holy_assign:
                roles[u.id] = ('holy', holy_assign[u.id])
            elif u.kind == 'scout':
                roles[u.id] = ('scout', None)
            elif defense_emergency:
                # nearest half to base defend, others main (main will also move to enemy field that is near base)
                roles[u.id] = ('defend', None)
            else:
                roles[u.id] = ('main', None)

        # rally: lone main units (not in the largest cluster) join the main cluster first
        rally_field = None
        combat_ids = [u.id for u in my_units if u.kind not in ('scout', 'medic')]
        if len(combat_ids) >= 4 and not defense_emergency:
            parent = {i: i for i in combat_ids}
            def find(x):
                while parent[x] != x:
                    parent[x] = parent[parent[x]]
                    x = parent[x]
                return x
            pos_by_id = {u.id: u.pos for u in my_units}
            for ii in range(len(combat_ids)):
                for jj in range(ii + 1, len(combat_ids)):
                    a = combat_ids[ii]; b = combat_ids[jj]
                    if dist(pos_by_id[a], pos_by_id[b]) <= 4:
                        ra, rb = find(a), find(b)
                        if ra != rb:
                            parent[ra] = rb
            clusters = {}
            for i in combat_ids:
                clusters.setdefault(find(i), []).append(i)
            main_cluster = max(clusters.values(), key=len) if clusters else []
            if len(main_cluster) >= 3:
                rally_field = self._bfs([idx[pos_by_id[i]] for i in main_cluster if pos_by_id[i] in idx], blocked_idx)
                mc = set(main_cluster)
                for u in my_units:
                    if roles[u.id][0] != 'main':
                        continue
                    if u.id in mc or u.kind == 'knight':
                        continue
                    na = min((dist(u.pos, pos_by_id[o]) for o in combat_ids if o != u.id), default=99)
                    if na > 4:
                        roles[u.id] = ('rally', None)

        def goal_field_for(u, role):
            if role[0] == 'holy':
                si = role[1]
                return f_holy[si] if si < len(f_holy) else f_enbase
            if role[0] == 'retreat':
                return f_mybase
            if role[0] == 'rally' and rally_field is not None:
                return rally_field
            if role[0] == 'scout':
                return f_enbase
            if role[0] == 'defend':
                return f_enemy_combat
            # main
            nd, _ = nearest_enemy.get(u.id, (99, None))
            if nd <= 7:
                return f_enemy_combat
            if ball_site is not None and ball_site < len(f_holy):
                return f_holy[ball_site]
            return f_enbase

        # processing order
        def role_prio(u):
            r = roles[u.id][0]
            if r == 'retreat':
                return 0
            if u.kind == 'medic':
                # fleeing medics earlier handled by threat check below; default last
                return 6
            if r == 'scout':
                return 1
            if u.kind == 'knight':
                return 2
            if r == 'holy':
                return 2
            if u.kind in ('spear', 'shield', 'sapper'):
                return 3
            if u.kind == 'archer':
                return 4
            if u.kind == 'ballista':
                return 5
            return 3

        order_units = sorted(my_units, key=lambda u: (role_prio(u), goal_field_for(u, roles[u.id])[idx[u.pos]] if u.pos in idx else 99, g.norm(u.pos)))

        reserved1 = set()
        reserved2 = set()
        planned = {}
        occ1 = {u.pos: u.id for u in my_units}  # predicted after substep1

        def can_enter1(cell, uid):
            if cell in reserved1:
                return False
            if cell in enemy_pos_set:
                return False
            occ = ally_pos.get(cell)
            if occ is not None and occ.id != uid:
                if occ.id not in planned:
                    return False
            return True

        def valid_dest(cell):
            if cell not in idx:
                return False
            if not g.walkable(cell):
                return False
            if cell in blocked_cells:
                return False
            return True

        def crowd_pen(cell):
            cntc = 0
            for nb in neighbors(cell):
                if nb in ally_pos or nb in reserved1:
                    cntc += 1
            return cntc * 1.5

        def threat_at(cell, dkind):
            j = idx.get(cell)
            if j is None:
                return 999
            return threat_grid(dkind)[j]

        # ---- helpers for move1 candidate selection ----
        def pick_move1(u, score_fn, goal_field, require_improve=True):
            pos = u.pos
            gf0 = goal_field[idx[pos]] if pos in idx else INF
            cands = []
            for nb in pnb(pos):
                if not valid_dest(nb):
                    continue
                if not can_enter1(nb, u.id):
                    continue
                sc = score_fn(nb)
                cands.append((sc, nb))
            if not cands:
                return None
            cands.sort(key=lambda t: t[0])
            for sc, nb in cands:
                gf = goal_field[idx[nb]]
                if require_improve and gf >= gf0 and gf0 < INF:
                    continue
                # found
                path = [nb]
                planned[u.id] = path
                reserved1.add(nb)
                if occ1.get(pos) == u.id:
                    del occ1[pos]
                occ1[nb] = u.id
                return path
            return None

        focus_committed = {}

        def do_stay_attack(u, targets):
            if u.kind == 'medic' or not targets:
                return
            if u.kind == 'sapper':
                btargets = [t for t in targets if getattr(t, 'building', False)]
                if btargets:
                    bt, _ = best_target('sapper', btargets)
                    if bt is not None:
                        c.attack(u, bt)
                        return
            # coordinated focus fire: prefer targets already being shot by earlier attackers
            bt = None; bs = -1e18
            for t in targets:
                s = attack_score(u.kind, t)
                cm = focus_committed.get(t.id, 0)
                if cm > 0 and not getattr(t, 'building', False):
                    s += min(cm, t.hp) * 0.35
                    if cm >= t.hp:
                        s += 25
                if s > bs + 1e-9 or (bt is not None and abs(s - bs) <= 1e-9 and g.norm(t.pos) < g.norm(bt.pos)):
                    bs = s; bt = t
            if bt is not None:
                try:
                    c.attack(u, bt)
                except Exception:
                    pass
                try:
                    focus_committed[bt.id] = focus_committed.get(bt.id, 0) + g.damage(u.kind, bt.kind)
                except Exception:
                    pass

        # f_to_medic lazy
        medic_field = [None]
        def get_medic_field():
            if medic_field[0] is not None:
                return medic_field[0]
            srcs = [idx[u.pos] for u in my_units if u.kind == 'medic' and u.pos in idx]
            if not srcs:
                medic_field[0] = f_mybase
            else:
                medic_field[0] = self._bfs(srcs, blocked_idx)
            return medic_field[0]

        for u in order_units:
            role = roles[u.id]
            rname = role[0]
            mx = maxhp_of(u.kind)
            in_range_objs = []
            for tid in getattr(u, 'in_range', []) or []:
                eobj = enemy_by_id.get(tid)
                if eobj is not None:
                    in_range_objs.append(eobj)
            can_fire = getattr(u, 'can_fire', True)
            th = getattr(u, 'threat', 0) or 0
            nd_enemy, near_enemy = nearest_enemy.get(u.id, (99, None))
            pos = u.pos
            jpos = idx.get(pos, -1)

            # ---------- MEDIC ----------
            if u.kind == 'medic':
                healable = [a for a in wounded_allies if a.id != u.id and dist(pos, a.pos) <= 2]
                fleeing = (nd_enemy <= 2 and th >= u.hp and u.hp <= 40) or (th >= u.hp and nd_enemy <= 3)
                if healable and not fleeing:
                    continue
                # decide move
                def medic_score(cell, fleeing=fleeing):
                    sc = 0.0
                    if fleeing:
                        sc -= f_enemy[idx[cell]] * 18
                        sc += f_mybase[idx[cell]] * 2
                        return sc
                    if wounded_allies:
                        dw = min(dist(cell, a.pos) for a in wounded_allies)
                        if dw <= 2:
                            sc += 0
                        else:
                            sc += (dw - 2) * 22
                        # stay away from enemies
                        fe = f_enemy_combat[idx[cell]]
                        if fe < 4:
                            sc += (4 - fe) * 30
                        tg = threat_at(cell, 'medic')
                        if tg >= u.hp:
                            sc += 200
                        elif tg > 0:
                            sc += tg * 2.0
                        return sc
                    else:
                        na = nearest_ally_dist(cell, u.id)
                        if na > 3:
                            sc += (na - 3) * 10
                        fe = f_enemy[idx[cell]]
                        if fe < 3:
                            sc += (3 - fe) * 20
                        sc += f_enbase[idx[cell]] * 0.4
                        if cell in self.swamp_idx:
                            sc += 4
                        return sc
                # if not fleeing and no wounded and already fine, stay
                if not fleeing and not wounded_allies:
                    na0 = nearest_ally_dist(pos, u.id)
                    if na0 <= 3 and f_enemy[jpos] >= 3:
                        continue
                if not fleeing and wounded_allies:
                    dw0 = min(dist(pos, a.pos) for a in wounded_allies)
                    if dw0 <= 2:
                        continue  # handled by healable (should have)
                # move: goal field for improvement check: use f_enemybase generally, but medic_score defines
                # require improvement in score vs current
                cur_sc = medic_score(pos)
                cands = []
                for nb in pnb(pos):
                    if not valid_dest(nb) or not can_enter1(nb, u.id):
                        continue
                    cands.append((medic_score(nb), nb))
                if not cands:
                    continue
                cands.sort(key=lambda t: t[0])
                if cands[0][0] < cur_sc - 0.5:
                    nb = cands[0][1]
                    c.step(u, [nb])
                    planned[u.id] = [nb]; reserved1.add(nb)
                    if occ1.get(pos) == u.id:
                        del occ1[pos]
                    occ1[nb] = u.id
                continue

            # ---------- BALLISTA ----------
            if u.kind == 'ballista':
                flee_setup = False
                if in_range_objs:
                    if can_fire:
                        do_stay_attack(u, in_range_objs)
                        continue
                    else:
                        # setup; flee only if melee very close and lethal
                        if nd_enemy <= 1 and th >= u.hp and near_enemy is not None and near_enemy.kind == 'knight':
                            flee_setup = True  # flee below
                        else:
                            continue
                # distance to primary target: enemy base if push, else nearest enemy entity
                if push_ready or not e_units:
                    d_target = edist_cells(pos, g.enemy_base_cells)
                else:
                    d_target = nd_enemy
                    # also consider buildings
                    for b in e_buildings:
                        dd = edist_cells(pos, getattr(b, 'cells', [b.pos]))
                        if dd < d_target:
                            d_target = dd
                flee_ball = (nd_enemy <= 2 and th >= u.hp)
                if not flee_ball and 3 <= d_target <= 4 and (not can_fire or not in_range_objs):
                    # if at ideal range but no target in range due vision, stay to setup / spotter may arrive
                    # if can_fire and d_target<=4 own vision should see; if still no in_range after a round, logic next round will move closer (d<=4 branch below would stay loop)
                    # Break loop: if can_fire and no in_range, move closer to target
                    if can_fire and not in_range_objs:
                        pass
                    else:
                        continue
                def ball_score(cell, flee_ball=flee_ball):
                    sc = 0.0
                    fe = f_enemy[idx[cell]]
                    if flee_ball:
                        sc -= fe * 20
                        return sc
                    if d_target > 4:
                        sc += f_enemy[idx[cell]] * 10
                        # prefer not too close to enemy units
                        if fe < 3:
                            sc += (3 - fe) * 30
                    else:
                        # want dist ~4 to target: use hex to base/enemy approx via f_enemy
                        sc += abs(fe - 4) * 12
                        sc += f_enbase[idx[cell]] * 0.3
                    sc += defense_pen(cell, 'ballista')
                    tg = threat_at(cell, 'ballista')
                    if tg >= u.hp:
                        sc += 150
                    elif tg > 0:
                        sc += tg * 0.8
                    if idx[cell] in self.swamp_idx:
                        sc += 8
                    sc += crowd_pen(cell)
                    return sc
                cur_sc = ball_score(pos)
                cands = []
                for nb in pnb(pos):
                    if not valid_dest(nb) or not can_enter1(nb, u.id):
                        continue
                    cands.append((ball_score(nb), nb))
                if not cands:
                    continue
                cands.sort(key=lambda t: t[0])
                if cands[0][0] < cur_sc - 0.5:
                    nb = cands[0][1]
                    c.step(u, [nb])
                    planned[u.id] = [nb]; reserved1.add(nb)
                    if occ1.get(pos) == u.id:
                        del occ1[pos]
                    occ1[nb] = u.id
                    # if moving adjacent-ish to a target, pre-set attack? ballista must setup, skip
                continue

            # ---------- KNIGHT ----------
            if u.kind == 'knight':
                # retreat handling first if critical and no kill opportunity
                in_range_best = None; in_range_sc = -1e18
                if in_range_objs:
                    in_range_best, in_range_sc = best_target('knight', in_range_objs)
                # evaluate 2-step moves helper
                def knight_best_move(goal_field):
                    best = None  # (score, path, charge_target, charge_sc, endpoint)
                    gf0k = goal_field[jpos] if jpos >= 0 else INF
                    for n1 in pnb(pos):
                        if not valid_dest(n1) or not can_enter1(n1, u.id):
                            continue
                        # paths: [n1] and [n1,n2]
                        paths = []
                        if n1 in self.swamp_idx:
                            paths.append([n1])
                        else:
                            paths.append([n1])
                            for n2 in pnb(n1):
                                if n2 == pos:
                                    continue
                                if not valid_dest(n2):
                                    continue
                                if n2 in reserved2 or n2 in enemy_pos_set:
                                    continue
                                # occ1 check (excluding self at pos/n1)
                                occ_uid = occ1.get(n2)
                                if occ_uid is not None and occ_uid != u.id:
                                    continue
                                if n2 == n1:
                                    continue
                                paths.append([n1, n2])
                        for path in paths:
                            endp = path[-1]
                            gf = goal_field[idx[endp]]
                            sc = gf * 10
                            if endp in self.swamp_idx:
                                sc += 15
                            if len(path) == 2 and path[0] in self.swamp_idx:
                                sc += 100
                            sc += defense_pen(endp, 'knight')
                            tg = threat_at(endp, 'knight')
                            if tg >= u.hp:
                                sc += 60
                            elif tg > 0:
                                sc += tg * 0.25
                            # cohesion
                            na = nearest_ally_dist(endp, u.id)
                            if na > 7:
                                sc += (na - 7) * 6
                            sc += crowd_pen(endp) * 0.5
                            # charge
                            adj = enemies_adjacent(endp)
                            ch_t = None; ch_sc = -1e18
                            if adj:
                                ch_t, ch_sc = best_target('knight', adj)
                                sc -= min(max(ch_sc, 0), 90) * 0.7
                                if ch_t is not None and g.damage('knight', ch_t.kind) >= ch_t.hp:
                                    sc -= 30
                            # advance cap penalty for main
                            if rname == 'main' and not push_ready and not defense_emergency:
                                if f_enbase[idx[endp]] < advance_cap:
                                    sc += 45
                            # jitter
                            sc += ((idx[g.norm(pos)] * 37 + idx[g.norm(endp)] * 13) % 10) * 0.12 + idx[g.norm(endp)] * 0.0004
                            rec = (sc, path, ch_t, ch_sc, endp, gf)
                            if best is None or sc < best[0]:
                                best = rec
                    return best, gf0k

                if rname == 'retreat':
                    gfret = get_medic_field() if any(x.kind == 'medic' for x in my_units) else f_mybase
                    # if medic field is to medic, use it; else home
                    best, gf0k = knight_best_move(gfret)
                    if best is not None:
                        sc, path, ch_t, ch_sc, endp, gf = best
                        if gf < gf0k or ch_t is not None:
                            c.step(u, path)
                            if ch_t is not None:
                                try: c.attack(u, ch_t)
                                except Exception: pass
                            planned[u.id] = path; reserved1.add(path[0])
                            if len(path) > 1:
                                reserved2.add(path[1])
                            if occ1.get(pos) == u.id:
                                del occ1[pos]
                            occ1[path[0]] = u.id
                    continue

                if in_range_objs:
                    # consider moving to a much better charge target
                    gf_goal = goal_field_for(u, role)
                    best, gf0k = knight_best_move(gf_goal)
                    move_better = False
                    if best is not None and best[2] is not None:
                        ch_sc = best[3]
                        if ch_sc > in_range_sc + 18:
                            move_better = True
                    if move_better:
                        sc, path, ch_t, ch_sc, endp, gf = best
                        tg = threat_at(endp, 'knight')
                        if not (tg >= u.hp and ch_sc < 90):
                            c.step(u, path)
                            if ch_t is not None:
                                try: c.attack(u, ch_t)
                                except Exception: pass
                            planned[u.id] = path; reserved1.add(path[0])
                            if len(path) > 1:
                                reserved2.add(path[1])
                            if occ1.get(pos) == u.id:
                                del occ1[pos]
                            occ1[path[0]] = u.id
                            continue
                    do_stay_attack(u, in_range_objs)
                    continue

                # not in range: move toward goal / charge
                if rname == 'holy':
                    si = role[1]
                    if edist_cells(pos, obs.holy[si].cells) <= 2:
                        continue
                gf_goal = goal_field_for(u, role)
                if rname == 'main' and not push_ready and not defense_emergency and gf_goal is f_enbase and f_enbase[jpos] <= advance_cap:
                    # hold line unless charge opportunity within 2 (handled by best move charge check below with cap penalty)
                    best, gf0k = knight_best_move(gf_goal)
                    if best is not None and best[2] is not None and best[3] > 40:
                        sc, path, ch_t, ch_sc, endp, gf = best
                        c.step(u, path)
                        if ch_t is not None:
                            try: c.attack(u, ch_t)
                            except Exception: pass
                        planned[u.id] = path; reserved1.add(path[0])
                        if len(path) > 1:
                            reserved2.add(path[1])
                        if occ1.get(pos) == u.id:
                            del occ1[pos]
                        occ1[path[0]] = u.id
                    continue
                gf_goal = goal_field_for(u, role)
                best, gf0k = knight_best_move(gf_goal)
                if best is None:
                    continue
                sc, path, ch_t, ch_sc, endp, gf = best
                if gf < gf0k or ch_t is not None:
                    # safety: if endpoint threatened lethal and charge not kill, skip toward-enemy move if gf improvement small?
                    c.step(u, path)
                    if ch_t is not None:
                        try: c.attack(u, ch_t)
                        except Exception: pass
                    planned[u.id] = path; reserved1.add(path[0])
                    if len(path) > 1:
                        reserved2.add(path[1])
                    if occ1.get(pos) == u.id:
                        del occ1[pos]
                    occ1[path[0]] = u.id
                continue

            # ---------- SCOUT ----------
            if u.kind == 'scout':
                if rname == 'holy':
                    si = role[1]
                    if edist_cells(pos, obs.holy[si].cells) <= 2:
                        if in_range_objs and nd_enemy > 1:
                            do_stay_attack(u, in_range_objs)
                        continue
                    gf_goal = f_holy[si]
                elif rname == 'retreat':
                    gf_goal = f_mybase
                else:
                    # scout toward enemy base, stop at vision range
                    dbase = edist_cells(pos, g.enemy_base_cells)
                    if dbase <= 8 and rname == 'scout':
                        if nd_enemy <= 3 and th >= u.hp * 0.7:
                            gf_goal = f_mybase
                        else:
                            if in_range_objs:
                                do_stay_attack(u, in_range_objs)
                            continue
                    else:
                        gf_goal = f_enbase
                # 2-step move
                gf0 = gf_goal[jpos] if jpos >= 0 else INF
                best = None
                for n1 in pnb(pos):
                    if not valid_dest(n1) or not can_enter1(n1, u.id):
                        continue
                    paths = [[n1]]
                    if n1 not in self.swamp_idx:
                        for n2 in pnb(n1):
                            if n2 == pos or not valid_dest(n2):
                                continue
                            if n2 in reserved2 or n2 in enemy_pos_set:
                                continue
                            occ_uid = occ1.get(n2)
                            if occ_uid is not None and occ_uid != u.id:
                                continue
                            paths.append([n1, n2])
                    for path in paths:
                        endp = path[-1]
                        gf = gf_goal[idx[endp]]
                        sc = gf * 10
                        tg = threat_at(endp, 'scout')
                        if tg >= u.hp:
                            sc += 180
                        elif tg > 0:
                            sc += tg * 1.2
                        fe = f_enemy[idx[endp]]
                        if rname != 'holy' and fe <= 2:
                            sc += 40
                        if endp in self.swamp_idx:
                            sc += 20
                        if best is None or sc < best[0]:
                            best = (sc, path, gf)
                if best is not None and best[2] < gf0:
                    sc, path, gf = best
                    c.step(u, path)
                    planned[u.id] = path; reserved1.add(path[0])
                    if len(path) > 1:
                        reserved2.add(path[1])
                    if occ1.get(pos) == u.id:
                        del occ1[pos]
                    occ1[path[0]] = u.id
                continue

            # ---------- ARCHER ----------
            if u.kind == 'archer':
                if in_range_objs:
                    # flee adjacent knight if hp low and not killing it
                    if rname != 'retreat' and near_enemy is not None and near_enemy.kind == 'knight' and nd_enemy <= 1 and u.hp <= 34:
                        # try flee to cell with larger enemy dist, near allies
                        def flee_sc(cell):
                            dd = min((dist(cell, e.pos) for e in e_units), default=9)
                            return -dd * 20 + nearest_ally_dist(cell, u.id) * 3 + threat_at(cell, 'archer') * 0.5
                        cands = [(flee_sc(nb), nb) for nb in pnb(pos) if valid_dest(nb) and can_enter1(nb, u.id)]
                        if cands:
                            cands.sort(key=lambda t: t[0])
                            if -min(dist(cands[0][1], e.pos) for e in e_units) * 20 < -nd_enemy * 20:
                                nb = cands[0][1]
                                c.step(u, [nb])
                                planned[u.id] = [nb]; reserved1.add(nb)
                                if occ1.get(pos) == u.id: del occ1[pos]
                                occ1[nb] = u.id
                                continue
                    do_stay_attack(u, in_range_objs)
                    continue
                if rname == 'holy':
                    si = role[1]
                    if edist_cells(pos, obs.holy[si].cells) <= 2:
                        continue
                    gf_goal = f_holy[si]
                    def arch_sc(cell, gf_goal=gf_goal):
                        sc = gf_goal[idx[cell]] * 10
                        tg = threat_at(cell, 'archer')
                        if tg >= u.hp: sc += 150
                        elif tg > 0: sc += tg * 0.7
                        if f_enemy[idx[cell]] <= 1: sc += 50
                        return sc
                    cur = arch_sc(pos)
                    cands = [(arch_sc(nb), nb) for nb in pnb(pos) if valid_dest(nb) and can_enter1(nb, u.id)]
                    if cands:
                        cands.sort(key=lambda t: t[0])
                        if cands[0][0] < cur:
                            nb = cands[0][1]
                            c.step(u, [nb]); planned[u.id] = [nb]; reserved1.add(nb)
                            if occ1.get(pos) == u.id: del occ1[pos]
                            occ1[nb] = u.id
                    continue
                if rname == 'retreat':
                    gf_goal = get_medic_field() if any(x.kind == 'medic' for x in my_units) else f_mybase
                    pick_move1(u, lambda cell: gf_goal[idx[cell]] * 10 + threat_at(cell, 'archer') * 0.8, gf_goal, True)
                    # issue step if planned (pick_move1 only planned, need emit)
                    if u.id in planned:
                        c.step(u, planned[u.id])
                    continue
                if rname == 'rally' and rally_field is not None:
                    gf_goal = rally_field
                    pick_move1(u, lambda cell: gf_goal[idx[cell]] * 10 + threat_at(cell, 'archer') * 0.8, gf_goal, True)
                    if u.id in planned:
                        c.step(u, planned[u.id])
                    continue
                # main/defend archer
                if e_units:
                    def arch_sc2(cell):
                        fe = f_enemy_combat[idx[cell]]
                        sc = abs(fe - 3) * 18
                        if melee_front_fe < 90 and fe < melee_front_fe - 1:
                            sc += (melee_front_fe - 1 - fe) * 30  # never outrun the melee screen
                        sc += f_enbase[idx[cell]] * 0.6
                        sc += defense_pen(cell, 'archer')
                        tg = threat_at(cell, 'archer')
                        if tg >= u.hp: sc += 140
                        elif tg > 0: sc += tg * 0.6
                        na = nearest_ally_dist(cell, u.id)
                        if na > 3: sc += (na - 3) * 14
                        if idx[cell] in self.swamp_idx: sc += 6
                        sc += crowd_pen(cell)
                        return sc
                    cur = arch_sc2(pos)
                    cands = [(arch_sc2(nb), nb) for nb in pnb(pos) if valid_dest(nb) and can_enter1(nb, u.id)]
                    if cands:
                        cands.sort(key=lambda t: t[0])
                        if cands[0][0] < cur - 0.5:
                            nb = cands[0][1]
                            c.step(u, [nb]); planned[u.id] = [nb]; reserved1.add(nb)
                            if occ1.get(pos) == u.id: del occ1[pos]
                            occ1[nb] = u.id
                    continue
                else:
                    gf_goal = goal_field_for(u, role)
                    if not push_ready and not defense_emergency and gf_goal is f_enbase and f_enbase[jpos] <= advance_cap:
                        continue
                    def arch_sc3(cell):
                        sc = gf_goal[idx[cell]] * 10 + crowd_pen(cell)
                        na = nearest_ally_dist(cell, u.id)
                        if na > 4: sc += (na - 4) * 7
                        return sc
                    cur = arch_sc3(pos)
                    cands = [(arch_sc3(nb), nb) for nb in pnb(pos) if valid_dest(nb) and can_enter1(nb, u.id)]
                    if cands:
                        cands.sort(key=lambda t: t[0])
                        if cands[0][0] < cur:
                            nb = cands[0][1]
                            c.step(u, [nb]); planned[u.id] = [nb]; reserved1.add(nb)
                            if occ1.get(pos) == u.id: del occ1[pos]
                            occ1[nb] = u.id
                    continue

            # ---------- generic move1: spear/shield/sapper/others ----------
            # sapper building focus when in range handled in stay
            if in_range_objs and rname != 'retreat':
                if u.kind == 'sapper':
                    btargets = [t for t in in_range_objs if getattr(t, 'building', False)]
                    if btargets:
                        do_stay_attack(u, in_range_objs)
                        continue
                    # if a building is within 2 steps path, prefer moving to it over shooting units with 8dmg
                    # check enemy buildings edist <=2
                    near_b = None
                    for b in e_buildings:
                        if edist_cells(pos, getattr(b, 'cells', [b.pos])) <= 2:
                            near_b = b; break
                    if near_b is not None and rname == 'main':
                        pass  # fall through to move
                    else:
                        do_stay_attack(u, in_range_objs)
                        continue
                else:
                    do_stay_attack(u, in_range_objs)
                    continue

            if rname == 'holy':
                si = role[1]
                if edist_cells(pos, obs.holy[si].cells) <= 2:
                    continue
                gf_goal = f_holy[si]
            elif rname == 'retreat':
                gf_goal = get_medic_field() if any(x.kind == 'medic' for x in my_units) else f_mybase
            elif rname == 'defend':
                gf_goal = f_enemy_combat
            else:
                gf_goal = goal_field_for(u, role)
                ac = advance_cap
                if u.kind == 'shield':
                    ac = max(4, advance_cap - 2)
                elif u.kind == 'spear' and enemy_archers >= 2:
                    ac = advance_cap + 3
                if rname == 'main' and not push_ready and not defense_emergency and gf_goal is f_enbase and f_enbase[jpos] <= ac:
                    continue

            def gen_score(cell, gf_goal=gf_goal, u=u, rname=rname):
                sc = gf_goal[idx[cell]] * 10
                if u.kind == 'shield' and rname == 'main':
                    sc -= 14  # shields form the front line, stay ahead of our archers
                tg = threat_at(cell, u.kind)
                if tg >= u.hp:
                    sc += 120 if rname != 'retreat' else 200
                elif tg > 0:
                    if u.kind == 'shield':
                        sc += tg * 0.2
                    elif u.kind == 'spear':
                        sc += tg * (0.85 if enemy_archers >= 2 else 0.35)
                    else:
                        sc += tg * 0.6
                if idx[cell] in self.swamp_idx:
                    sc += 5
                sc += defense_pen(cell, u.kind)
                na = nearest_ally_dist(cell, u.id)
                if u.kind in ('spear', 'shield', 'sapper') and na > 6:
                    sc += (na - 6) * 5
                sc += crowd_pen(cell)
                sc += ((idx[g.norm(pos)] * 31 + idx[g.norm(cell)] * 17) % 10) * 0.12 + idx[g.norm(cell)] * 0.0004
                return sc

            cur_sc = gen_score(pos)
            gf0 = gf_goal[jpos] if jpos >= 0 else INF
            cands = []
            for nb in pnb(pos):
                if not valid_dest(nb) or not can_enter1(nb, u.id):
                    continue
                cands.append((gen_score(nb), nb))
            if not cands:
                continue
            cands.sort(key=lambda t: t[0])
            for sc, nb in cands:
                if gf_goal[idx[nb]] < gf0 or gf0 >= INF:
                    c.step(u, [nb])
                    planned[u.id] = [nb]; reserved1.add(nb)
                    if occ1.get(pos) == u.id: del occ1[pos]
                    occ1[nb] = u.id
                    break
                # if sapper moving to building adjacent (gf to enemy includes building, gf improves usually)
                if u.kind == 'sapper' and gf_goal[idx[nb]] == gf0:
                    # sideways toward building hex?
                    pass
            continue

        return c
