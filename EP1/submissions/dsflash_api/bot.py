from arena_sdk import *
from collections import deque, Counter
import heapq


VALUE = {'spear': 45, 'shield': 50, 'archer': 65, 'knight': 85, 'ballista': 95,
         'scout': 25, 'medic': 70, 'sapper': 60}
BLD_PRIORITY = {'base': 0, 'castle': 1, 'tower': 2, 'barracks': 3, 'workshop': 4,
                'collector': 5, 'beacon': 6}
LARGE = ('base', 'barracks', 'castle', 'workshop')


class Bot:
    def setup(self, game):
        self.g = game
        self.me = game.me
        self.enemy = game.enemy
        self.theme = game.theme
        self.my_base = tuple(game.my_base)
        self.enemy_base = tuple(game.enemy_base)
        self.dir_q = self.enemy_base[0] - self.my_base[0]
        self.dir_r = self.enemy_base[1] - self.my_base[1]
        self.my_base_cells = [tuple(c) for c in game.my_base_cells]
        self.enemy_base_cells = [tuple(c) for c in game.enemy_base_cells]
        self.cells = list(game.cells)
        self.cellset = game.cellset
        self.obstacles = set(game.obstacles)
        self.swamps = set(game.swamps)
        self.ore_set = set(game.ore_cells)
        self.holy_cells = set(game.holy_cells)
        self.holy_sites = [[tuple(c) for c in s] for s in game.holy_sites]
        self.walkable = {c for c in self.cells if c not in self.obstacles and c not in self.ore_set}
        self.nb = {c: [n for n in neighbors(c) if n in self.walkable] for c in self.walkable}
        self.ore_pos = [tuple(c) for c in game.ore_cells]
        order_ore = sorted(range(len(self.ore_pos)), key=lambda i: (dist(self.ore_pos[i], self.my_base), self.ore_pos[i]))
        self.home_ores = set(order_ore[:2])
        self.enemy_home_ores = set(order_ore[-2:])
        self.units_info = game.UNITS
        self.buildings_info = game.BUILDINGS
        self.damage_tbl = game.DAMAGE
        self.blocked_cells = set(self.my_base_cells) | set(self.enemy_base_cells)
        self.known_enemy_blds = {}
        self._cache_sig = None
        self._static_cache = {}
        self._dyn_cache = {}
        self._dyn_budget = 30
        self._dyn_new = 0
        self.prev_base_hp = 1000
        self.attack_state = False
        self.defend_timer = 0
        self.was_defended = False
        self.counter_flag = False
        self._round_spots = {}
        self._round_colspots = None
        self._extra_blocked = set()
        self._last_trained = None
        self.army_target_hid = None
        self.scout_targets = {}
        self.saving_upgrade = False
        self.sapper_phase = False
        self.sapper_assault = False
        self.staging_cell = None
        if self.theme in ('plain', 'swamp'):
            seen = set(self.my_base_cells)
            dq = deque(self.my_base_cells)
            while dq:
                cc = dq.popleft()
                for nn in self.nb.get(cc, ()):
                    if nn not in seen:
                        seen.add(nn)
                        dq.append(nn)
            best = None
            best_key = None
            for c in seen:
                d = min(dist(c, x) for x in self.enemy_base_cells)
                if 7 <= d <= 8:
                    ld = (c[0] - self.my_base[0]) * self.dir_r - (c[1] - self.my_base[1]) * self.dir_q
                    key = (dist(c, self.my_base) + (0 if ld <= -30 else 10), self.g.norm(c))
                    if best_key is None or key < best_key:
                        best_key = key
                        best = c
            self.staging_cell = best

    # ------------------------------------------------------------------ fields
    def _compute_field(self, sources, mode):
        blocked = self.blocked_cells
        srcset = set(sources)
        if mode == 'walk':
            d = {}
            dq = deque()
            for s in sources:
                if s in self.cellset:
                    d[s] = 0
                    dq.append(s)
            nb = self.nb
            while dq:
                c = dq.popleft()
                nd = d[c] + 1
                for n in nb.get(c, ()):
                    if n not in d and (n not in blocked or n in srcset):
                        d[n] = nd
                        dq.append(n)
            return d
        else:
            d = {}
            pq = []
            for s in sources:
                if s in self.cellset:
                    d[s] = 0
                    heapq.heappush(pq, (0, s))
            nb = self.nb
            sw = self.swamps
            while pq:
                dc, c = heapq.heappop(pq)
                if d.get(c) != dc:
                    continue
                w = 2 if c in sw else 1
                nd = dc + w
                for n in nb.get(c, ()):
                    if n in blocked and n not in srcset:
                        continue
                    old = d.get(n)
                    if old is None or nd < old:
                        d[n] = nd
                        heapq.heappush(pq, (nd, n))
            return d

    def _threat_field(self, sources, enemy_units):
        key = (tuple(sources), 'threat')
        cache = getattr(self, '_threat_cache', None)
        if cache is not None:
            f = cache.get(key)
            if f is not None:
                return f
        else:
            cache = self._threat_cache = {}
        danger = getattr(self, '_danger_cache', None)
        if danger is None or getattr(self, '_danger_n', -1) != len(enemy_units):
            danger = set()
            for e in enemy_units:
                for c in cells_within(e.pos, 3):
                    danger.add(c)
            self._danger_cache = danger
            self._danger_n = len(enemy_units)
        blocked = self.blocked_cells
        srcset = set(sources)
        d = {}
        pq = []
        for s in sources:
            if s in self.cellset:
                d[s] = 0
                heapq.heappush(pq, (0, s))
        nb = self.nb
        while pq:
            dc, c = heapq.heappop(pq)
            if d.get(c) != dc:
                continue
            for n in nb.get(c, ()):
                if n in blocked and n not in srcset:
                    continue
                nd = dc + 1 + (60 if n in danger else 0)
                old = d.get(n)
                if old is None or nd < old:
                    d[n] = nd
                    heapq.heappush(pq, (nd, n))
        cache[key] = d
        return d

    def _compute_sap_field(self, sources):
        blocked = self.blocked_cells
        srcset = set(sources)
        d = {}
        pq = []
        for s in sources:
            if s in self.cellset:
                d[s] = 0
                heapq.heappush(pq, (0, s))
        nb = self.nb
        while pq:
            dc, c = heapq.heappop(pq)
            if d.get(c) != dc:
                continue
            for n in nb.get(c, ()):
                if n in blocked and n not in srcset:
                    continue
                ld = (n[0] - self.my_base[0]) * self.dir_r - (n[1] - self.my_base[1]) * self.dir_q
                w = 1 + (18 if ld > -140 else 0)
                nd = dc + w
                old = d.get(n)
                if old is None or nd < old:
                    d[n] = nd
                    heapq.heappush(pq, (nd, n))
        return d

    def _sap_field(self, sources, tag):
        key = (tag, 'sap')
        f = self._static_cache.get(key)
        if f is not None:
            return f
        src = tuple(sorted(set(tuple(c) for c in sources)))
        f = self._compute_sap_field(src)
        self._static_cache[key] = f
        return f

    def _field(self, sources, mode='walk', tag=None):
        src = tuple(sorted(set(tuple(c) for c in sources)))
        if tag is not None:
            key = (tag, mode)
            f = self._static_cache.get(key)
            if f is not None:
                return f
            f = self._compute_field(src, mode)
            self._static_cache[key] = f
            return f
        key = (src, mode)
        f = self._dyn_cache.get(key)
        if f is not None:
            return f
        if self._dyn_new >= self._dyn_budget:
            return None
        self._dyn_new += 1
        f = self._compute_field(src, mode)
        self._dyn_cache[key] = f
        if len(self._dyn_cache) > 140:
            self._dyn_cache.clear()
        return f

    def _refresh_sig(self):
        sig = hash(frozenset(self.blocked_cells))
        if sig != self._cache_sig:
            self._cache_sig = sig
            self._static_cache = {}
            self._dyn_cache = {}

    def _static_field(self, sources, mode, tag):
        return self._field(sources, mode, tag)

    # ------------------------------------------------------------------ geometry helpers
    @staticmethod
    def _edist(cell, e):
        cs = getattr(e, 'cells', None)
        if cs:
            if len(cs) == 1:
                return dist(cell, cs[0])
            return min(dist(cell, x) for x in cs)
        return dist(cell, e.pos)

    def _edist_cells(self, cell, cells):
        if len(cells) == 1:
            return dist(cell, cells[0])
        return min(dist(cell, x) for x in cells)

    # ------------------------------------------------------------------ main
    def act(self, obs):
        self.obs = obs
        self.rnd = obs.round
        # update blocked cells from observation (remember seen enemy buildings)
        vis_b = {}
        for e in obs.enemies:
            if e.building:
                vis_b[e.id] = e.cells
                self.known_enemy_blds[e.id] = e.cells
        ls_ids = {e.id for e in obs.last_seen}
        for bid in list(self.known_enemy_blds):
            if bid not in vis_b and bid not in ls_ids:
                del self.known_enemy_blds[bid]
        blocked = set(self.my_base_cells) | set(self.enemy_base_cells)
        for b in obs.buildings:
            blocked.update(b.cells)
        for cells in self.known_enemy_blds.values():
            blocked.update(cells)
        self.blocked_cells = blocked
        self._refresh_sig()
        self._round_spots = {}
        self._round_colspots = None
        self._extra_blocked = set()
        self._threat_cache = {}
        self._danger_cache = None
        self._danger_n = -1
        c = Commands()
        self._macro(obs, c)
        if self._extra_blocked:
            self.blocked_cells.update(self._extra_blocked)
            self._refresh_sig()
        self._dyn_new = 0
        self._units(obs, c)
        return c

    # ------------------------------------------------------------------ macro
    def _placement_ok(self, kind, cell, planned):
        r = 1 if kind in LARGE else 0
        for k, cell2 in planned:
            r2 = 1 if k in LARGE else 0
            gap = dist(cell, cell2) - r - r2
            if gap <= 0:
                return False
            if (r or r2) and gap <= 1:
                return False
        return True

    def _spots(self, kind, near=None):
        key = (kind, near)
        sp = self._round_spots.get(key)
        if sp is None:
            sp = self.obs.build_spots(kind, near=near, limit=40)
            self._round_spots[key] = sp
        return sp

    def _place_simple(self, kind, planned, cr, near=None, extra_filter=None, choose_key=None):
        cost = self.buildings_info[kind]['cost']
        if cr[0] < cost:
            return None
        spots = self._spots(kind, near)
        best = None
        best_key = None
        for cell in spots:
            if not self._placement_ok(kind, cell, planned):
                continue
            if extra_filter is not None and not extra_filter(cell):
                continue
            if choose_key is not None:
                k = choose_key(cell)
                if best_key is None or k < best_key:
                    best_key = k
                    best = cell
            else:
                best = cell
                break
        if best is None:
            return None
        self._cmd.build(kind, best)
        planned.append((kind, best))
        cr[0] -= cost
        for cc in self.g.build_cells(kind, best):
            self._extra_blocked.add(cc)
        return best

    def _pick_collector(self, planned, planned_ores, allowed_ores=None, cr=None, prefer_home=True):
        if self._round_colspots is None:
            self._round_colspots = self.obs.collector_spots()
        best = None
        best_key = None
        for cell, ore in self._round_colspots:
            if ore.id in planned_ores:
                continue
            if allowed_ores is not None and ore.id not in allowed_ores:
                continue
            if not self._placement_ok('collector', cell, planned):
                continue
            home = ore.id in self.home_ores
            if prefer_home:
                if home:
                    key = (0, dist(cell, self.enemy_base), dist(cell, self.my_base), ore.id, self.g.norm(cell))
                else:
                    key = (1, dist(cell, self.my_base), dist(cell, self.enemy_base), ore.id, self.g.norm(cell))
            else:
                key = (dist(cell, self.my_base), 0 if home else 1, ore.id, self.g.norm(cell))
            if best_key is None or key < best_key:
                best_key = key
                best = (cell, ore)
        return best

    def _build_collector(self, planned, planned_ores, cr, allowed_ores=None, prefer_home=True):
        if cr[0] < 65:
            return None
        spot = self._pick_collector(planned, planned_ores, allowed_ores=allowed_ores, cr=cr, prefer_home=prefer_home)
        if spot is None:
            return None
        cell, ore = spot
        self._cmd.build('collector', cell, ore=ore.id)
        planned.append(('collector', cell))
        planned_ores.add(ore.id)
        cr[0] -= 65
        self._extra_blocked.add(cell)
        return cell

    def _has_free_collector_spot(self, planned_ores):
        if self._round_colspots is None:
            self._round_colspots = self.obs.collector_spots()
        for cell, ore in self._round_colspots:
            if ore.id in planned_ores:
                continue
            if ore.id in self.home_ores:
                continue
            if ore.collector_owner is not None:
                continue
            if self._placement_ok('collector', cell, []):
                return True
        return False

    def _macro(self, obs, c):
        self._cmd = c
        g = self.g
        rnd = obs.round
        theme = self.theme
        me = self.me
        cr = [obs.crystal]
        planned = []
        planned_ores = set()
        blds = obs.buildings
        trainers = [b for b in blds if b.kind in ('barracks', 'castle')]
        collectors = [b for b in blds if b.kind == 'collector']
        towers = [b for b in blds if b.kind == 'tower']
        castles = [b for b in blds if b.kind == 'castle']
        workshops = [b for b in blds if b.kind == 'workshop']
        my_col_ores = set(getattr(b, 'ore', None) for b in collectors)
        n_trainers = len(trainers)
        upgraded = obs.upgraded
        upgrading = obs.upgrade_left is not None

        if False and self.theme in ('plain', 'swamp') and rnd >= 13:
            self.sapper_phase = True

        # 0. seed first barracks if none
        if n_trainers == 0 and not any(k == 'barracks' for k, _ in planned):
            self._place_simple('barracks', planned, cr)

        # 1. home collectors first
        while len((my_col_ores | planned_ores) & self.home_ores) < 2 and cr[0] >= 65:
            if self._build_collector(planned, planned_ores, cr, allowed_ores=self.home_ores) is None:
                break

        # 2. upgrade decision / saving
        issued_upgrade = False
        upgrading_now = upgrading
        if not upgraded and not upgrading and theme in ('plain', 'swamp', 'guild'):
            min_up = 24 if theme == 'guild' else 30
            home_ok = len((my_col_ores | planned_ores) & self.home_ores) >= 2
            if cr[0] >= 320 and rnd >= min_up and home_ok and n_trainers >= 2:
                c.upgrade()
                cr[0] -= 320
                issued_upgrade = True
                upgrading_now = True
                self.saving_upgrade = False
            else:
                if False and not self.saving_upgrade:
                    if theme == 'guild':
                        if rnd >= 32 and obs.pop >= 10 and n_trainers >= 2:
                            self.saving_upgrade = True
                    else:
                        if rnd >= 55 and obs.pop >= 10 and n_trainers >= 2:
                            self.saving_upgrade = True
                if self.saving_upgrade:
                    return

        # 3. infrastructure goals
        def pick_goal():
            # returns (kind, cost, allow_reserve)
            army_now = obs.pop
            cap_now = obs.pop_cap
            if not upgraded:
                n_col_all = len(collectors) + sum(1 for k, _ in planned if k == 'collector')
                if rnd >= 15 and n_col_all < 5 and cr[0] >= 65 and self._has_free_collector_spot(planned_ores):
                    return ('collector', 65, False)
                if n_trainers < 2 and rnd >= 14:
                    return ('barracks', 60, True)
                if n_trainers < 4 and army_now >= cap_now - 5:
                    return ('barracks', 60, True)
                if not towers and cr[0] >= 110 and rnd >= 30:
                    return ('tower', 110, False)
                return None
            if theme == 'bastion':
                if n_trainers < 3 and rnd >= 18:
                    return ('barracks', 60, True)
                if n_trainers < 4 and (rnd >= 35 or army_now >= cap_now - 5):
                    return ('barracks', 60, True)
                if not workshops and rnd >= 30 and cr[0] >= 115:
                    return ('workshop', 115, False)
                if len(castles) < 2 and rnd >= 70 and cr[0] >= 240:
                    return ('castle', 240, False)
                return None
            # non-bastion post-upgrade
            if n_trainers < 3:
                return ('barracks', 60, True)
            if n_trainers < 4 and (rnd >= 90 or army_now >= cap_now - 5):
                return ('barracks', 60, True)
            if not workshops and trainers and cr[0] >= 115:
                return ('workshop', 115, False)
            if len(castles) < 1 and rnd >= 80 and cr[0] >= 240:
                return ('castle', 240, False)
            return None

        reserve = 0
        for _ in range(4):
            goal = pick_goal()
            if goal is None:
                break
            kind, cost, allow_reserve = goal
            if cr[0] < cost:
                if allow_reserve:
                    reserve = cost
                break
            built = None
            if kind == 'barracks':
                near = None
                if theme == 'guild' and workshops:
                    near = workshops[0].pos
                built = self._place_simple('barracks', planned, cr, near=near)
            elif kind == 'collector':
                built = self._build_collector(planned, planned_ores, cr)
            elif kind == 'tower':
                built = self._place_simple('tower', planned, cr, near=self.my_base)
            elif kind == 'workshop':
                tr = min(trainers, key=lambda b: dist(b.pos, self.my_base))
                built = self._place_simple('workshop', planned, cr, near=tr.pos)
            elif kind == 'castle':
                built = self._place_simple('castle', planned, cr, near=self.my_base)
            if built is None:
                if allow_reserve:
                    reserve = 0
                break

        # 4. training (tier2 only once upgrade is complete)
        self._train_units(obs, c, cr, trainers, upgraded, False, planned, reserve)

        # 5. neutral collectors from leftover surplus
        n_col_all = len(collectors) + sum(1 for k, _ in planned if k == 'collector')
        target_col = 8 if rnd < 180 else 12
        if reserve == 0:
            extra = 0
            while n_col_all < target_col and cr[0] >= 65 and extra < 2:
                if self._build_collector(planned, planned_ores, cr) is None:
                    break
                n_col_all += 1
                extra += 1

    def _train_units(self, obs, c, cr, trainers, upgraded, upgrading_now, planned, reserve=0):
        if not trainers:
            return
        done = [b for b in trainers if b.build_left == 0]
        if not done:
            return
        counts = Counter(u.kind for u in obs.units)
        for b in trainers:
            for q in getattr(b, 'queue', []):
                counts[q[0]] += 1
        pop = obs.pop
        cap = obs.pop_cap
        qlen = {b.id: len(getattr(b, 'queue', [])) for b in trainers}
        tier2 = upgraded or upgrading_now

        if tier2:
            target_frac = {'knight': 0.38, 'archer': 0.22, 'ballista': 0.10, 'sapper': 0.08,
                           'spear': 0.06, 'shield': 0.07, 'medic': 0.09}
        else:
            target_frac = {'shield': 0.28, 'archer': 0.64, 'medic': 0.06, 'spear': 0.02}

        def choose_kind():
            mil_total = sum(counts.get(k, 0) for k in target_frac)
            # early scouts, replace a fallen scout while sites remain
            if obs.round <= 110:
                sc = counts.get('scout', 0)
                if sc == 0 and self.theme != 'guild':
                    return 'scout'
            if False and self.theme in ('plain', 'swamp') and self.sapper_phase:
                if counts.get('sapper', 0) < 3:
                    return 'sapper'
            best = None
            best_def = None
            for kind, frac in target_frac.items():
                if self.units_info[kind].get('tier2') and not tier2:
                    continue
                want = frac * (mil_total + 1)
                deficit = want - counts.get(kind, 0)
                if kind == 'ballista' and counts.get(kind, 0) >= max(1, 0.2 * mil_total):
                    deficit -= 1.0
                if best_def is None or deficit > best_def:
                    best_def = deficit
                    best = kind
            return best

        loops = 0
        while pop < cap and loops < 40:
            loops += 1
            kind = choose_kind()
            if kind is None:
                break
            cost = self.units_info[kind]['cost']
            if cr[0] < cost or cr[0] - cost < reserve:
                break
            best_b = None
            best_t = None
            for b in done:
                if qlen[b.id] >= 1:
                    continue
                tt = obs.train_time(b, kind)
                key = (tt, qlen[b.id], b.id)
                if best_t is None or key < best_t:
                    best_t = key
                    best_b = b
            if best_b is None:
                break
            c.train(best_b, kind)
            cr[0] -= cost
            qlen[best_b.id] += 1
            counts[kind] += 1
            pop += 1

    # ------------------------------------------------------------------ units
    def _units(self, obs, c):
        me = self.me
        enemy_units = [e for e in obs.enemies if not e.building]
        enemy_blds = [e for e in obs.enemies if e.building]
        enemy_base_vis = None
        for e in enemy_blds:
            if e.kind == 'base':
                enemy_base_vis = e
                break
        my_base_hp = obs.base.hp if obs.base else 0
        base_hurt = my_base_hp < self.prev_base_hp
        self.prev_base_hp = my_base_hp
        near_base = [e for e in enemy_units if dist(e.pos, self.my_base) <= 13]
        near_bld = [e for e in enemy_units if any(self._edist(e.pos, b) <= 4 for b in obs.buildings if b.kind != 'base')]
        defend_mode = bool(near_base or near_bld or base_hurt)
        if defend_mode:
            self.was_defended = True
        elif self.was_defended:
            self.was_defended = False
            self.counter_flag = True
        def_pool = near_base + [e for e in near_bld if e not in near_base]
        if not def_pool and defend_mode:
            def_pool = enemy_units
        self.defend_mode = defend_mode

        mil_units = [u for u in obs.units if u.kind not in ('scout', 'medic')]
        mil_count = len(mil_units)
        if self.theme in ('plain', 'swamp'):
            cond = (mil_count >= 2) or (self.counter_flag and mil_count >= 2) or (obs.round >= 70)
        elif self.theme == 'guild':
            cond = (mil_count >= 6) or (self.counter_flag and mil_count >= 4) or (obs.round >= 28) or (obs.upgraded and mil_count >= 5)
        else:
            cond = (mil_count >= 10) or (self.counter_flag and mil_count >= 4) or (obs.round >= 35)
        if cond:
            self.attack_state = True
        if self.attack_state and mil_count <= 1:
            self.attack_state = False
        # while saving for / during upgrade, hold ground on defense
        if self.saving_upgrade or (obs.upgrade_left is not None and not obs.upgraded):
            attack_mode = False
        else:
            attack_mode = self.attack_state
        self.counter_flag = False

        # main army pushes directly toward the enemy base
        self.army_cells = None
        self.army_hid = None

        # fields
        F_eb_walk = self._static_field(self.enemy_base_cells, 'walk', 'enemy_base')
        F_eb_fast = self._static_field(self.enemy_base_cells, 'fast', 'enemy_base_f')
        F_mb_walk = self._static_field(self.my_base_cells, 'walk', 'my_base')

        # occupancy
        enemy_occ = set(e.pos for e in enemy_units)
        own_occ = set(u.pos for u in obs.units)
        self._enemy_occ = enemy_occ
        self._own_occ = own_occ

        intents = {}  # uid -> dict
        stay_ids = {}
        # scouts
        self._decide_scouts(obs, c, intents, enemy_units, enemy_blds, defend_mode, attack_mode, F_eb_fast, F_mb_walk)
        # medics
        self._decide_medics(obs, c, intents)
        # others
        for u in obs.units:
            if u.kind == 'scout' or u.kind == 'medic':
                continue
            if u.kind == 'ballista':
                self._decide_ballista(obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                                      defend_mode, attack_mode, def_pool, F_eb_walk, F_mb_walk)
            elif u.kind == 'knight':
                self._decide_knight(obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                                    defend_mode, attack_mode, def_pool, F_eb_fast, F_mb_walk)
            elif u.kind == 'archer':
                self._decide_archer(obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                                    defend_mode, attack_mode, def_pool, F_eb_walk, F_mb_walk)
            elif u.kind == 'sapper':
                self._decide_sapper(obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                                    defend_mode, attack_mode, def_pool, F_eb_walk, F_mb_walk)
            else:  # spear / shield
                self._decide_melee(obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                                   defend_mode, attack_mode, def_pool, F_eb_walk, F_mb_walk)

        # execute intents: stay attacks/hold first, then movers sorted
        movers = []
        for u in obs.units:
            it = intents.get(u.id)
            if it is None:
                continue
            if it['move']:
                movers.append((u, it))
            else:
                if it.get('attack') is not None:
                    c.attack(u, it['attack'])
                elif it.get('hold'):
                    c.hold(u)
        movers.sort(key=lambda x: (x[1].get('sortF', 999), x[0].id))
        occ_final = set(own_occ)
        for u, it in movers:
            if 'path' in it:
                ok_path = []
                for p in it['path']:
                    if p in occ_final or p in enemy_occ or p in self.blocked_cells:
                        break
                    ok_path.append(p)
                if ok_path:
                    occ_final.discard(u.pos)
                    occ_final.update(ok_path)
                    c.step(u, ok_path)
                continue
            F = it['field']
            if F is None:
                continue
            max_steps = it.get('steps', self.units_info[u.kind]['move'])
            stop_fn = it.get('stop')
            tgt = it.get('attack')
            path = self._plan_path(u, F, max_steps, stop_fn, occ_final, enemy_occ)
            if path:
                c.step(u, path)
                if tgt is not None:
                    c.attack(u, tgt)
            else:
                # stayed
                if tgt is not None:
                    c.attack(u, tgt)
                elif it.get('hold', True):
                    c.hold(u)

    def _plan_path(self, u, F, max_steps, stop_fn, occ_final, enemy_occ):
        cur = u.pos
        if cur in occ_final:
            occ_final.discard(cur)
        if stop_fn is not None and stop_fn(cur):
            occ_final.add(cur)
            return []
        path = []
        pos = cur
        blocked = self.blocked_cells
        nb = self.nb
        for step in range(max_steps):
            if stop_fn is not None and stop_fn(pos):
                break
            Fcur = F.get(pos, 10**9)
            best = None
            best_key = None
            for n in nb.get(pos, ()):
                if n in blocked or n in enemy_occ or n in occ_final:
                    continue
                Fn = F.get(n)
                if Fn is None or Fn >= Fcur:
                    continue
                line_d = abs((n[0] - self.my_base[0]) * self.dir_r - (n[1] - self.my_base[1]) * self.dir_q)
                key = (Fn, line_d, self.g.norm(n))
                if best_key is None or key < best_key:
                    best_key = key
                    best = n
            if best is None:
                break
            path.append(best)
            pos = best
            if pos in self.swamps and step < max_steps - 1:
                break
        if path:
            for p in path:
                occ_final.add(p)
        else:
            occ_final.add(cur)
        return path

    # ------------------------------------------------------------------ unit helpers
    @staticmethod
    def _in(cell, e):
        return dist(cell, e.pos)

    def _best_unit_target(self, u, cands):
        best = None
        best_s = None
        att = u.kind
        for e in cands:
            dmg = self.damage_tbl[att][e.kind]
            kill = e.hp <= dmg
            misses = e.hp <= 0
            score = VALUE.get(e.kind, 40) + (60 if kill else 0) + dmg * 1.2
            if e.kind in ('archer', 'ballista', 'medic', 'sapper') and att == 'knight':
                score += 20
            if best_s is None or score > best_s:
                best_s = score
                best = e
        return best

    def _best_bld_target(self, cands):
        best = None
        best_s = None
        for e in cands:
            s = (-BLD_PRIORITY.get(e.kind, 9), e.hp, self.g.norm(e.pos))
            if best_s is None or s < best_s:
                best_s = s
                best = e
        return best

    def _dyn_target_field(self, e, mode):
        return self._field((e.pos,), mode, None)

    def _army_field(self, mode):
        if not self.army_cells:
            return None
        return self._static_field(self.army_cells, mode, ('army_site', self.army_hid, mode))

    def _army_stop(self, radius=2):
        cells = self.army_cells
        return lambda cell: min(dist(cell, x) for x in cells) <= radius

    def _def_target(self, u, def_pool):
        if not def_pool:
            return None
        return min(def_pool, key=lambda e: (dist(u.pos, e.pos), VALUE.get(e.kind, 0) * -0.01, e.id))

    def _flee(self, u, enemies, intents):
        # choose a reachable 2-step destination that maximizes distance from enemies
        occ = self.blocked_cells
        frontier = {u.pos: []}
        seen = {u.pos}
        for _ in range(2):
            nxt = {}
            for pos, path in frontier.items():
                for n in self.nb.get(pos, ()):
                    if n in seen or n in occ:
                        continue
                    seen.add(n)
                    nxt[n] = path + [n]
            if not nxt:
                break
            frontier = nxt
        best = None
        best_key = None
        for pos, path in frontier.items():
            if not path:
                continue
            dmin = min(dist(pos, e.pos) for e in enemies)
            key = (-dmin, dist(pos, self.my_base), self.g.norm(pos))
            if best_key is None or key < best_key:
                best_key = key
                best = path
        if best:
            intents[u.id] = dict(move=True, field=None, steps=len(best))
            # store explicit path via special marker handled in execute
            intents[u.id]['path'] = best
        else:
            intents[u.id] = dict(move=False, hold=False)

    # ------------------------------------------------------------------ scouts
    def _decide_scouts(self, obs, c, intents, enemy_units, enemy_blds, defend_mode, attack_mode, F_eb_fast, F_mb_walk):
        scouts = [u for u in obs.units if u.kind == 'scout']
        if not scouts:
            return
        site_info = {}
        for h in obs.holy:
            cells = [tuple(x) for x in h.cells]
            site_info[h.id] = (h.holder, h.progress, cells)
        live_ids = {u.id for u in scouts}
        for uid in list(self.scout_targets):
            if uid not in live_ids:
                del self.scout_targets[uid]
        used = set()
        assigned = {}
        for u in scouts:
            # retreat from enemy combat units if unsupported and not actively capturing
            close_enemy = [e for e in enemy_units if ((e.kind != 'scout' and dist(u.pos, e.pos) <= 5)
                                                      or (e.kind == 'scout' and dist(u.pos, e.pos) <= 2))]
            close_friend = [a for a in obs.units if a.id != u.id and a.kind not in ('scout', 'medic')
                            and dist(u.pos, a.pos) <= 4]
            if close_enemy and not close_friend:
                self._flee(u, close_enemy, intents)
                continue
            cur = self.scout_targets.get(u.id)
            cur_ok = False
            if cur is not None and cur in site_info and cur not in used:
                holder, prog, cells = site_info[cur]
                if holder == self.me:
                    cur_ok = True
                elif holder == self.enemy and prog <= -10:
                    cur_ok = False
                else:
                    cur_ok = True
            if not cur_ok:
                cands = []
                for hid, (holder, prog, cells) in site_info.items():
                    if hid in used:
                        continue
                    if holder == self.enemy and prog <= -10:
                        continue
                    d = min(dist(u.pos, x) for x in cells)
                    signed = (cells[0][0] - self.my_base[0]) * self.dir_r - (cells[0][1] - self.my_base[1]) * self.dir_q
                    if holder != self.me:
                        cands.append((0, signed, d, hid))
                    else:
                        cands.append((1, 0, d, hid))
                if cands:
                    _, _, _, cur = min(cands)
                    self.scout_targets[u.id] = cur
                else:
                    cur = None
            if cur is not None:
                assigned[u.id] = cur
                used.add(cur)
        for u in scouts:
            if u.id in intents:
                continue
            hid = assigned.get(u.id)
            if hid is not None:
                holder, prog, cells = site_info[hid]
                dnow = min(dist(u.pos, x) for x in cells)
                if dnow <= 2:
                    intents[u.id] = dict(move=False, hold=False)
                    continue
                F = self._static_field(cells, 'fast', ('holy', hid, 'fast'))
                intents[u.id] = dict(move=True, field=F, steps=2,
                                     stop=lambda cell, cells=cells: min(dist(cell, x) for x in cells) <= 2,
                                     sortF=F.get(u.pos, 999))
            else:
                intents[u.id] = dict(move=False, hold=False)

    # ------------------------------------------------------------------ medics
    def _decide_medics(self, obs, c, intents):
        medics = [u for u in obs.units if u.kind == 'medic']
        if not medics:
            return
        allies = [a for a in obs.units if a.kind not in ('medic', 'ballista')]
        for m in medics:
            wounded = False
            for a in allies:
                if a.hp < self.units_info[a.kind]['hp'] and dist(m.pos, a.pos) <= 2:
                    wounded = True
                    break
            if wounded:
                intents[m.id] = dict(move=False, hold=False)
                continue
            near_allies = [a for a in obs.units if a.kind != 'medic' and dist(m.pos, a.pos) <= 2]
            if near_allies:
                intents[m.id] = dict(move=False, hold=False)
                continue
            cands = [a for a in obs.units if a.kind != 'medic']
            if not cands:
                intents[m.id] = dict(move=False, hold=False)
                continue
            tgt = min(cands, key=lambda a: (dist(m.pos, a.pos), a.id))
            F = self._dyn_target_field(tgt, 'walk')
            if F is None:
                intents[m.id] = dict(move=False, hold=False)
                continue
            intents[m.id] = dict(move=True, field=F, steps=1,
                                 stop=lambda cell, tpos=tgt.pos: dist(cell, tpos) <= 2,
                                 sortF=F.get(m.pos, 999))

    # ------------------------------------------------------------------ ballista
    def _decide_ballista(self, obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                         defend_mode, attack_mode, def_pool, F_eb_walk, F_mb_walk):
        rng = 6
        b_in = [e for e in enemy_blds if self._edist(u.pos, e) <= rng]
        u_in = [e for e in enemy_units if dist(u.pos, e.pos) <= rng]
        if u.can_fire and (b_in or u_in):
            if b_in:
                bt = self._best_bld_target(b_in)
                intents[u.id] = dict(move=False, attack=bt.id)
            else:
                intents[u.id] = dict(move=False, hold=True)
            return
        if not u.can_fire:
            # setting up: stay, keep building target if visible
            if b_in:
                bt = self._best_bld_target(b_in)
                intents[u.id] = dict(move=False, attack=bt.id)
            else:
                intents[u.id] = dict(move=False, hold=False)
            return
        # can fire, no target in range
        if not attack_mode:
            # hold position while gathering / defending
            intents[u.id] = dict(move=False, hold=False)
            return
        if attack_mode and self.army_cells:
            F = self._army_field('walk')
            if F is not None:
                intents[u.id] = dict(move=True, field=F, steps=1, stop=self._army_stop(4),
                                     sortF=F.get(u.pos, 999))
                return
        # push toward enemy base to find a firing spot
        F = F_eb_walk
        base_vis_now = enemy_base_vis is not None
        def stop(cell, ev=enemy_units, bv=base_vis_now, now=u.pos):
            f = F.get(cell, 999)
            if f <= 4:
                return True
            if bv and f <= 6:
                return True
            for e in ev:
                if dist(cell, e.pos) <= 6 and dist(e.pos, now) <= 11:
                    return True
            return False
        intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))

    # ------------------------------------------------------------------ knight
    def _decide_knight(self, obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                       defend_mode, attack_mode, def_pool, F_eb_fast, F_mb_walk):
        # gather reachable combat targets
        cand_units = []
        for e in enemy_units:
            d = dist(u.pos, e.pos)
            if d <= 3:
                dmg = self.damage_tbl['knight'][e.kind]
                kill = e.hp <= dmg
                score = VALUE.get(e.kind, 40) + (80 if kill else 0) + (25 if dmg >= 51 else 0) - 6 * d
                if defend_mode and e in def_pool:
                    score += 15
                cand_units.append((score, e))
        cand_blds = []
        if attack_mode or defend_mode:
            for e in enemy_blds:
                d = self._edist(u.pos, e)
                if d <= 3:
                    base_pri = {'base': 95, 'castle': 60, 'tower': 55, 'barracks': 40, 'workshop': 35,
                                'collector': 30, 'beacon': 15}.get(e.kind, 20)
                    score = base_pri + (50 if e.hp <= 34 else 0) - 3 * d
                    cand_blds.append((score, e))
        best_score = None
        best_t = None
        best_is_bld = False
        for s, e in cand_units:
            if best_score is None or s > best_score:
                best_score = s
                best_t = e
                best_is_bld = False
        for s, e in cand_blds:
            if best_score is None or s > best_score:
                best_score = s
                best_t = e
                best_is_bld = True

        if best_t is not None:
            if best_is_bld:
                tgt_cells = best_t.cells
                tgt_id = best_t.id
                stop = lambda cell, cs=tgt_cells: self._edist_cells(cell, cs) <= 1
                dnow = self._edist(u.pos, best_t)
                F = self._static_field(self.enemy_base_cells, 'fast', 'enemy_base_f') if best_t.kind == 'base' else self._dyn_target_field(best_t, 'fast')
            else:
                tpos = best_t.pos
                tgt_id = best_t.id
                stop = lambda cell, tp=tpos: dist(cell, tp) <= 1
                dnow = dist(u.pos, best_t.pos)
                F = self._dyn_target_field(best_t, 'fast')
            if dnow <= 1:
                intents[u.id] = dict(move=False, attack=tgt_id)
                return
            # move up to 2 toward target, charge if adjacent at end
            if F is None:
                F = F_eb_fast
                stop = lambda cell: self._edist_cells(cell, self.enemy_base_cells) <= 1
            intents[u.id] = dict(move=True, field=F, steps=2, stop=stop, attack=tgt_id,
                                 sortF=F.get(u.pos, 999))
            # if target is enemy unit but F is base field fallback, still set attack? target unknown maybe; ok
            return

        # no reachable target
        if defend_mode:
            e = self._def_target(u, def_pool)
            if e is None:
                intents[u.id] = dict(move=False, hold=False)
                return
            F = self._dyn_target_field(e, 'fast')
            if F is None:
                intents[u.id] = dict(move=False, hold=False)
                return
            stop = lambda cell, tp=e.pos: dist(cell, tp) <= 1
            intents[u.id] = dict(move=True, field=F, steps=2, stop=stop, attack=e.id,
                                 sortF=F.get(u.pos, 999))
            return
        if attack_mode:
            if self.army_cells:
                F = self._army_field('fast')
                if F is not None:
                    intents[u.id] = dict(move=True, field=F, steps=2, stop=self._army_stop(2),
                                         sortF=F.get(u.pos, 999))
                    return
            F = F_eb_fast
            stop = lambda cell: self._edist_cells(cell, self.enemy_base_cells) <= 1
            intents[u.id] = dict(move=True, field=F, steps=2, stop=stop,
                                 sortF=F.get(u.pos, 999))
            return
        # build phase: hold
        intents[u.id] = dict(move=False, hold=True)

    # ------------------------------------------------------------------ archer
    def _decide_archer(self, obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                       defend_mode, attack_mode, def_pool, F_eb_walk, F_mb_walk):
        rng = 3
        u_in = [e for e in enemy_units if dist(u.pos, e.pos) <= rng]
        b_in = [e for e in enemy_blds if self._edist(u.pos, e) <= rng]
        if u_in:
            intents[u.id] = dict(move=False, hold=True)
            return
        if b_in:
            t = self._best_bld_target(b_in)
            intents[u.id] = dict(move=False, attack=t.id)
            return
        # no target in range: decide movement
        if defend_mode:
            e = self._def_target(u, def_pool)
            if e is None:
                intents[u.id] = dict(move=False, hold=False)
                return
            F = self._dyn_target_field(e, 'walk')
            if F is None:
                intents[u.id] = dict(move=False, hold=False)
                return
            stop = lambda cell, tp=e.pos: dist(cell, tp) <= 3
            intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))
            return
        if attack_mode:
            # prefer nearby visible enemy unit
            near_e = [e for e in enemy_units if dist(u.pos, e.pos) <= 9]
            if near_e:
                e = min(near_e, key=lambda x: (dist(u.pos, x.pos), VALUE.get(x.kind, 0) * -0.01))
                F = self._dyn_target_field(e, 'walk')
                if F is not None:
                    stop = lambda cell, tp=e.pos: dist(cell, tp) <= 3
                    intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))
                    return
            if self.army_cells:
                F = self._army_field('walk')
                if F is not None:
                    intents[u.id] = dict(move=True, field=F, steps=1, stop=self._army_stop(2),
                                         sortF=F.get(u.pos, 999))
                    return
            F = F_eb_walk
            stop = lambda cell: self._edist_cells(cell, self.enemy_base_cells) <= 3
            intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))
            return
        intents[u.id] = dict(move=False, hold=True)

    # ------------------------------------------------------------------ sapper
    def _decide_sapper(self, obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                       defend_mode, attack_mode, def_pool, F_eb_walk, F_mb_walk):
        if self.theme in ('plain', 'swamp') and self.sapper_phase and self.staging_cell is not None:
            adj_b = [e for e in enemy_blds if self._edist(u.pos, e) <= 1]
            base_adj = [e for e in adj_b if e.kind == 'base']
            if base_adj:
                intents[u.id] = dict(move=False, attack=base_adj[0].id)
                return
            if not self.sapper_assault:
                staging = self.staging_cell
                if dist(u.pos, staging) <= 1:
                    sappers = [s for s in obs.units if s.kind == 'sapper']
                    at_stage = [s for s in sappers if dist(s.pos, staging) <= 2]
                    queued_sap = sum(1 for b in obs.buildings if b.kind in ('barracks', 'castle')
                                     for q in getattr(b, 'queue', []) if q[0] == 'sapper')
                    if len(at_stage) >= 3 or (len(at_stage) == len(sappers) and queued_sap == 0 and len(at_stage) >= 2):
                        self.sapper_assault = True
                    else:
                        intents[u.id] = dict(move=False, hold=False)
                        return
                else:
                    F = self._threat_field([staging], enemy_units)
                    intents[u.id] = dict(move=True, field=F, steps=1,
                                         stop=lambda cell, sc=staging: dist(cell, sc) <= 1,
                                         sortF=F.get(u.pos, 999))
                    return
            Fb = self._threat_field(self.enemy_base_cells, enemy_units)
            stopb = lambda cell: self._edist_cells(cell, self.enemy_base_cells) <= 1
            intents[u.id] = dict(move=True, field=Fb, steps=1, stop=stopb,
                                 sortF=Fb.get(u.pos, 999))
            return
        adj_b = [e for e in enemy_blds if self._edist(u.pos, e) <= 1]
        adj_u = [e for e in enemy_units if dist(u.pos, e.pos) <= 1]
        if adj_b:
            t = self._best_bld_target(adj_b)
            intents[u.id] = dict(move=False, attack=t.id)
            return
        if defend_mode and adj_u:
            intents[u.id] = dict(move=False, hold=True)
            return
        if defend_mode:
            e = self._def_target(u, def_pool)
            if e is None:
                intents[u.id] = dict(move=False, hold=False)
                return
            F = self._dyn_target_field(e, 'walk')
            if F is None:
                intents[u.id] = dict(move=False, hold=False)
                return
            stop = lambda cell, tp=e.pos: dist(cell, tp) <= 1
            intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))
            return
        if attack_mode:
            if self.army_cells:
                F = self._army_field('walk')
                if F is not None:
                    intents[u.id] = dict(move=True, field=F, steps=1, stop=self._army_stop(2),
                                         sortF=F.get(u.pos, 999))
                    return
            F = F_eb_walk
            stop = lambda cell: self._edist_cells(cell, self.enemy_base_cells) <= 1
            intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))
            return
        intents[u.id] = dict(move=False, hold=True)

    # ------------------------------------------------------------------ spear / shield
    def _decide_melee(self, obs, u, intents, enemy_units, enemy_blds, enemy_base_vis,
                      defend_mode, attack_mode, def_pool, F_eb_walk, F_mb_walk):
        adj_b = [e for e in enemy_blds if self._edist(u.pos, e) <= 1]
        adj_u = [e for e in enemy_units if dist(u.pos, e.pos) <= 1]
        if adj_b or adj_u:
            # base first
            base_adj = [e for e in adj_b if e.kind == 'base']
            if base_adj:
                intents[u.id] = dict(move=False, attack=base_adj[0].id)
                return
            if adj_u:
                intents[u.id] = dict(move=False, hold=True)
                return
            t = self._best_bld_target(adj_b)
            intents[u.id] = dict(move=False, attack=t.id)
            return
        if defend_mode:
            e = self._def_target(u, def_pool)
            if e is None:
                intents[u.id] = dict(move=False, hold=False)
                return
            F = self._dyn_target_field(e, 'walk')
            if F is None:
                intents[u.id] = dict(move=False, hold=False)
                return
            stop = lambda cell, tp=e.pos: dist(cell, tp) <= 1
            intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))
            return
        if attack_mode:
            near_e = [e for e in enemy_units if dist(u.pos, e.pos) <= 7]
            if near_e:
                e = min(near_e, key=lambda x: (dist(u.pos, x.pos), x.id))
                F = self._dyn_target_field(e, 'walk')
                if F is not None:
                    stop = lambda cell, tp=e.pos: dist(cell, tp) <= 1
                    intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))
                    return
            if self.army_cells:
                F = self._army_field('walk')
                if F is not None:
                    intents[u.id] = dict(move=True, field=F, steps=1, stop=self._army_stop(2),
                                         sortF=F.get(u.pos, 999))
                    return
            F = F_eb_walk
            stop = lambda cell: self._edist_cells(cell, self.enemy_base_cells) <= 1
            intents[u.id] = dict(move=True, field=F, steps=1, stop=stop, sortF=F.get(u.pos, 999))
            return
        intents[u.id] = dict(move=False, hold=True)
