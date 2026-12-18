from arena_sdk import *
from collections import deque, defaultdict
import time
import traceback

DEBUG = False
INF = 10 ** 6
FIGHT_KINDS = ('spear', 'shield', 'archer', 'knight', 'ballista', 'sapper')
ATK = {'spear': 14, 'shield': 10, 'archer': 12, 'knight': 34, 'ballista': 28, 'sapper': 8, 'scout': 6, 'medic': 0}


class Bot:
    # ------------------------------------------------------------------ setup
    def setup(self, game):
        self.game = game
        self.me = game.me
        self.cellset = game.cellset
        self.blocked_static = set(game.obstacles) | set(game.ore_set)
        self.swamp = set(game.swamps)
        self.nbrs = {}
        for c in game.cells:
            self.nbrs[c] = [n for n in neighbors(c) if n in self.cellset and n not in self.blocked_static]
        self.mybase = game.my_base
        self.enbase = game.enemy_base
        self.bcells = set(game.my_base_cells) | set(game.enemy_base_cells)
        self.bver = 0
        self.fcache = {}
        self.D_me = self.bfs(game.my_base_cells, blocked=set())
        self.D_en = self.bfs(game.enemy_base_cells, blocked=set())
        self.UN = game.UNITS
        self.rally = None
        self.upos = {}
        self.en_units = []
        self.en_blds = []
        self.en_upos = set()
        self.home_threat = []
        self.warn = 0
        self.attack_mode = False
        self.attack_size = 12
        self.peak = 0
        self.fails = 0
        self.released = set()
        self.stuck = defaultdict(int)
        self.obj_site = None
        self.retreat_until = 0
        self.thought = ''
        self.go_upgrade = False
        self.saving = False
        self.no_tower_until = 0
        self.no_castle_until = 0
        self.no_barracks_until = 0
        self.big_army = 16
        self.t0 = time.perf_counter()
        self.latch = False
        self.latch_t = 55
        self.latch_n = 7
        self.safe_barracks = True
        self.hold_start = True
        self.use_medic = False
        self.use_sapper = False
        self.retreat_ratio = 0.3
        self.site_round = 240
        self.engaged = {}
        # static ore information
        self.ore_info = {}
        for i, pos in enumerate(game.ore_cells):
            acc = [n for n in neighbors(pos) if game.terrain(n) == 'open']
            dm = min([self.D_me.get(n, INF) for n in acc] or [INF])
            de = min([self.D_en.get(n, INF) for n in acc] or [INF])
            home = dist(pos, self.mybase) <= 6
            safe = home or (dm + 3 <= de and dm <= 22)
            self.ore_info[i] = dict(pos=pos, acc=acc, dm=dm, de=de, home=home, safe=safe)

    # ------------------------------------------------------------------ bfs helpers
    def bfs(self, sources, blocked=None, maxd=INF):
        if blocked is None:
            blocked = self.bcells
        d = {}
        dq = deque()
        for s in sources:
            if s in self.cellset:
                d[s] = 0
                dq.append(s)
        nbrs = self.nbrs
        while dq:
            c = dq.popleft()
            nd = d[c] + 1
            if nd > maxd:
                continue
            for n in nbrs[c]:
                if n not in d and n not in blocked:
                    d[n] = nd
                    dq.append(n)
        return d

    def get_field(self, key, sources):
        e = self.fcache.get(key)
        if e is not None and e[0] == self.bver:
            return e[1]
        d = self.bfs(sources)
        self.fcache[key] = (self.bver, d)
        return d

    # ------------------------------------------------------------------ per-turn prep
    def prep(self, obs):
        g = self.game
        bc = set(g.my_base_cells) | set(g.enemy_base_cells)
        for b in obs.buildings:
            bc.update(b.cells)
        for e in obs.enemies:
            if e.building:
                bc.update(e.cells)
        for e in obs.last_seen:
            if e.building:
                bc.update(e.cells)
        if bc != self.bcells:
            self.bcells = bc
            self.bver += 1
        self.upos = {u.pos: u for u in obs.units}
        self.en_units = [e for e in obs.enemies if not e.building]
        self.en_blds = [e for e in obs.enemies if e.building]
        self.en_upos = {e.pos for e in self.en_units}
        mypos = [b.pos for b in obs.buildings]
        self.home_threat = []
        self.warn = 0
        for e in self.en_units:
            if e.kind in FIGHT_KINDS:
                dmin = min([dist(e.pos, p) for p in mypos] or [99])
                if dmin <= 9:
                    self.home_threat.append(e)
                if dmin <= 16:
                    self.warn += 1
        for r in obs.results:
            if not r.get('ok') and r.get('reason') in ('blocked', 'blocked_second_cell'):
                cid = r['cmd'].get('id')
                if cid is not None:
                    self.stuck[cid] += 1
        if self.rally is None:
            self.pick_rally(obs)
        elif self.rally in self.bcells:
            old = self.rally
            cands = [x for x in cells_within(old, 4) if x in self.cellset and x not in self.bcells
                     and x not in self.blocked_static and x not in self.swamp and self.D_en.get(x) is not None]
            if cands:
                self.rally = min(cands, key=lambda x: (dist(x, old), self.D_en.get(x), x))
            else:
                self.rally = None
                self.pick_rally(obs)

    def pick_rally(self, obs=None):
        base = self.mybase
        best = None
        if obs is not None and self.rally is None:
            # preset maps start with a forward castle / tower: defend next to it
            defs = [b for b in obs.buildings if b.build_left == 0 and b.kind in ('castle', 'tower')
                    and dist(b.pos, base) <= 14]
            if defs:
                a = min(defs, key=lambda b: (self.D_en.get(b.pos, INF), b.id))
                for c in self.cellset:
                    dd = dist(c, a.pos)
                    if dd < 3 or dd > 5 or c in self.bcells or c in self.blocked_static or c in self.swamp:
                        continue
                    de = self.D_en.get(c)
                    if de is None:
                        continue
                    key = (abs(dd - 3), de, c)
                    if best is None or key < best[0]:
                        best = (key, c)
                if best is not None:
                    self.rally = best[1]
                    return
        if obs is not None and self.rally is None and self.hold_start:
            # preset maps (guild) start with an army out in the field: defend where it stands
            fighters = [u for u in obs.units if u.kind in FIGHT_KINDS]
            if len(fighters) >= 4 and sum(dist(u.pos, base) for u in fighters) / len(fighters) >= 8:
                cx = sum(u.pos[0] for u in fighters) / len(fighters)
                cr = sum(u.pos[1] for u in fighters) / len(fighters)
                cen = (int(round(cx)), int(round(cr)))
                for c in self.cellset:
                    if c in self.bcells or c in self.blocked_static or c in self.swamp:
                        continue
                    de = self.D_en.get(c)
                    if de is None:
                        continue
                    key = (dist(c, cen), c)
                    if best is None or key < best[0]:
                        best = (key, c)
                if best is not None:
                    self.rally = best[1]
                    return
        for c in self.cellset:
            dd = dist(c, base)
            if dd < 5 or dd > 9 or c in self.bcells or c in self.blocked_static or c in self.swamp:
                continue
            de = self.D_en.get(c)
            if de is None:
                continue
            key = (abs(dd - 6), de, c)
            if best is None or key < best[0]:
                best = (key, c)
        self.rally = best[1] if best else base

    # ------------------------------------------------------------------ main entry
    def slow(self):
        return time.perf_counter() - self.t0 > 0.022

    def act(self, obs):
        self.t0 = time.perf_counter()
        c = Commands()
        err = None
        try:
            self.prep(obs)
        except Exception:
            err = traceback.format_exc()
            print(err)
        for fn in (self.economy, self.military):
            try:
                fn(obs, c)
            except Exception:
                err = traceback.format_exc()
                print(err)
        if self.thought:
            c.think(self.thought)
        if DEBUG and err:
            raise RuntimeError(err)
        return c

    # ------------------------------------------------------------------ economy
    def conflicts(self, kind, cell, tent):
        """check against buildings placed earlier this turn (SDK can_build does not know them)."""
        big = self.game.BUILDINGS[kind].get('footprint_radius', 0)
        for k2, c2 in tent:
            big2 = self.game.BUILDINGS[k2].get('footprint_radius', 0)
            radii = big + big2
            gap = dist(cell, c2) - radii
            if gap <= 0:
                return True
            if radii and gap == 1:
                return True
        return False

    def coverage(self, obs, spot, done_cells, kind='barracks'):
        """value of a new building at `spot`: safe neutral ores it brings into build range."""
        cells = self.game.build_cells(kind, spot)
        br = self.game.rules['BUILD_RADIUS']
        score = 0.0
        for i, info in self.ore_info.items():
            if info['home'] or not info['safe']:
                continue
            o = obs.ores[i]
            if o.collector_owner is not None or (o.left is not None and o.left <= 0):
                continue
            # already reachable from existing finished buildings?
            if any(dist(a, x) <= br for a in info['acc'] for x in done_cells):
                continue
            if any(dist(a, x) <= br for a in info['acc'] for x in cells):
                score += 1.0 / (1.0 + info['dm'] / 8.0)
        return score

    def economy(self, obs, c):
        g = self.game
        t = obs.round
        cry = obs.crystal
        pop = obs.pop
        cap = obs.pop_cap
        tent = []
        used_ore = set()
        colls = obs.my_buildings('collector')
        trainers_all = obs.trainers()
        trainers_done = obs.trainers(done=True)
        threat = len(self.home_threat)
        n_units = len([u for u in obs.units if u.kind in FIGHT_KINDS])
        done_cells = [x for b in obs.buildings if b.build_left == 0 for x in b.cells]

        def spend(x):
            nonlocal cry
            cry -= x

        towers = obs.my_buildings('tower')
        reserve = 0
        serious = threat >= 3
        n_towers_building = sum(1 for b in towers if b.build_left > 0)

        # ---- A. collectors (cheap, compounding)
        want_coll = 9
        min_def = 0 if t < 20 else (3 if t < 50 else 5)
        if len(colls) < want_coll and (threat < 3 or t < 15):
            spots = obs.collector_spots()
            cand = []
            for cell, ore in spots:
                info = self.ore_info.get(ore.id)
                if info is None:
                    continue
                if not info['home']:
                    if not info['safe'] or n_units < min_def:
                        continue
                cand.append((0 if info['home'] else 1, self.D_me.get(cell, INF), cell, ore))
            cand.sort(key=lambda x: (x[0], x[1], x[2]))
            for pr, dm, cell, ore in cand:
                if ore.id in used_ore:
                    continue
                if len(colls) + len(used_ore) >= want_coll:
                    break
                if self.conflicts('collector', cell, tent):
                    continue
                if cry < 65:
                    if n_units >= 5 and not serious:
                        reserve = max(reserve, 65)
                    break
                if any(dist(cell, e.pos) <= 8 for e in self.home_threat):
                    continue
                c.build('collector', cell, ore=ore.id)
                tent.append(('collector', cell))
                used_ore.add(ore.id)
                spend(65)

        # ---- B. defensive towers near the barracks / rally
        if obs.upgraded or obs.upgrade_left is not None:
            want_tw = 0 if t < 40 else (1 if t < 100 else (2 if t < 160 else 3))
            if cry >= 400:
                want_tw += 1
        else:
            want_tw = 0 if t < 40 else 1
        if (len(towers) < want_tw and n_units >= 5 and n_towers_building == 0 and t >= self.no_tower_until
                and not self.latch):
            if cry >= 110:
                spots = obs.build_spots('tower', near=self.rally, limit=60)
                best = None
                for max_r in (8, 99):
                    for s in spots:
                        if self.conflicts('tower', s, tent):
                            continue
                        if dist(s, self.mybase) > 15 or dist(s, self.rally) > max_r:
                            continue
                        cov = self.coverage(obs, s, done_cells, 'tower')
                        key = (-cov, dist(s, self.rally), s)
                        if best is None or key < best[0]:
                            best = (key, s)
                    if best is not None:
                        break
                if best is not None:
                    c.build('tower', best[1])
                    tent.append(('tower', best[1]))
                    spend(110)
                else:
                    self.no_tower_until = t + 20
            else:
                reserve = max(reserve, 110)

        # ---- C. upgrade (knights, castle, ballista)
        saving = False
        if obs.upgraded or obs.upgrade_left is not None or serious or self.warn >= 2:
            self.latch = False
        elif (not self.latch and t >= self.latch_t and len(colls) >= 2 and n_units >= self.latch_n and self.go_upgrade
              and self.warn == 0):
            self.latch = True
        if self.latch:
            if cry >= g.rules['UPGRADE_COST']:
                c.upgrade()
                spend(g.rules['UPGRADE_COST'])
                self.latch = False
            else:
                saving = True
                reserve = max(reserve, g.rules['UPGRADE_COST'])
        self.saving = saving
        # idle money: when crystal is piling up anyway, tech is free value (knights / ballistas / castle)
        if (not obs.upgraded and obs.upgrade_left is None and not self.latch and t >= 90 and cry >= 420
                and n_units >= 8):
            c.upgrade()
            spend(g.rules['UPGRADE_COST'])

        # ---- C2. castle once upgraded: strong defence, double-speed production, +10 pop
        castles = obs.my_buildings('castle')
        if (obs.upgraded and not castles and n_units >= 8 and not serious and t >= self.no_castle_until):
            if cry >= 240:
                spots = obs.build_spots('castle', near=self.rally, limit=80)
                pick = None
                for max_d in (9, 16):
                    for s in spots:
                        if self.conflicts('castle', s, tent):
                            continue
                        if dist(s, self.mybase) > max_d:
                            continue
                        pick = s
                        break
                    if pick is not None:
                        break
                if pick is not None:
                    c.build('castle', pick)
                    tent.append(('castle', pick))
                    spend(240)
                else:
                    self.no_castle_until = t + 20
            else:
                reserve = max(reserve, 240)

        # ---- D. trainers
        income_est = 5 + 2 * (len(colls) + len(used_ore)) + 2 * sum(1 for h in obs.holy if h.holder == self.me)
        want_tr = 1 + max(0, (income_est - 3) // 5)
        if pop >= cap - 3:
            want_tr += 1
        if cry >= 300 and pop >= cap - 8:
            want_tr = 5
        want_tr = min(5, max(want_tr, 1))
        under_construction = [b for b in trainers_all if b.build_left > 0]
        ws_cells = [x for b in obs.buildings if b.kind == 'workshop' and b.build_left == 0 for x in b.cells]
        if not ws_cells:
            ws_cells = [(-999, -999)]
        if saving and len(trainers_all) >= 1:
            want_tr = len(trainers_all)
        if (len(trainers_all) < want_tr and not under_construction and cry >= 60 and (t >= 2 or not trainers_all)
                and t >= self.no_barracks_until and not self.slow()):
            spots = obs.build_spots('barracks', near=self.mybase, limit=90)
            best = None
            for max_d in (8, 99):
                for s in spots:
                    if self.conflicts('barracks', s, tent):
                        continue
                    if dist(s, self.mybase) > max_d:
                        continue
                    cov = self.coverage(obs, s, done_cells)
                    fp = g.build_cells('barracks', s)
                    accel = 0 if any(dist(x, y) <= 3 for x in fp for y in ws_cells) else 1
                    if len(trainers_all) >= 1 and self.safe_barracks:
                        # later barracks go to the safe side of the base so spawns are out of reach of a camping blob
                        key = (accel, -min(cov, 0.5), -self.D_en.get(s, 0), dist(s, self.mybase), s)
                    else:
                        key = (accel, -cov, dist(s, self.mybase), s)
                    if best is None or key < best[0]:
                        best = (key, s)
                if best is not None:
                    break
            if best is not None:
                c.build('barracks', best[1])
                tent.append(('barracks', best[1]))
                spend(60)
            else:
                self.no_barracks_until = t + 6

        # ---- E. units (keep the reserve for the next big purchase)
        self.train_units(obs, c, cry, trainers_done, reserve if (n_units >= 5 and self.warn == 0) else 0)

    def pick_unit(self, obs, counts):
        w = {'spear': 3.0, 'archer': 2.0, 'shield': 4.0}
        ec = defaultdict(int)
        for e in self.en_units:
            ec[e.kind] += 1
        for e in obs.last_seen:
            if not e.building:
                ec[e.kind] += 1
        tot = sum(ec.values())
        f = (lambda k: ec.get(k, 0) / tot) if tot >= 3 else (lambda k: 0.0)
        if tot >= 3:
            w['shield'] = 3.0 + 6.0 * f('archer') + 1.0 * f('ballista')
            w['spear'] = 3.0 + 3.0 * f('knight') + 1.5 * f('scout') + 1.5 * f('shield')
            w['archer'] = 2.0 + 4.0 * f('spear') + 3.0 * f('sapper') + 2.0 * f('knight')
        if obs.upgraded:
            kw = 5.0 - 4.0 * f('spear') + 2.0 * (f('archer') + f('shield') + f('medic'))
            if obs.pop >= obs.pop_cap - 6:
                kw += 3.0       # near the population cap: quality per pop slot matters
            w['knight'] = max(1.0, min(10.0, kw))
            # ballistas: outrange archers / towers / castles and shred blobs; keep a few behind the front line
            n_army_now = sum(counts.get(k, 0) for k in FIGHT_KINDS)
            max_bal = max(2, min(6, n_army_now // 4))
            if counts.get('ballista', 0) < max_bal:
                w['ballista'] = 4.0 + 2.0 * f('archer') + 1.0 * f('shield')
            if f('knight') > 0.3:
                w['ballista'] = w.get('ballista', 0.0) * 0.5
            w['spear'] = 2.5 + 2.0 * f('knight')
            w['shield'] = 1.5 + 2.0 * f('archer')
            w['archer'] = 1.0 + 4.0 * f('spear')
        n_fight = sum(counts.get(k, 0) for k in FIGHT_KINDS)
        # sappers: 48 damage to buildings, so a few of them melt the base quickly once the army stands next to it
        if self.use_sapper and n_fight >= 10 and counts.get('sapper', 0) < min(4, n_fight // 5):
            w['sapper'] = 3.0
        # a couple of medics sustain the home blob during long skirmishes (12 hp / round each)
        if self.use_medic and n_fight >= 6 and counts.get('medic', 0) < min(3, n_fight // 6):
            w['medic'] = 3.0
        best = None
        for k, wt in w.items():
            if wt <= 0.01:
                continue
            v = (counts.get(k, 0) + 0.5) / wt
            if best is None or v < best[0]:
                best = (v, k)
        return best[1]

    def train_units(self, obs, c, cry, trainers, reserve=0):
        g = self.game
        pop = obs.pop
        cap = obs.pop_cap
        counts = defaultdict(int)
        for u in obs.units:
            counts[u.kind] += 1
        for b in obs.buildings:
            for q in getattr(b, 'queue', []) or []:
                counts[q[0]] += 1
        qt = 1 if cry < 90 else (2 if cry < 220 else 3)
        order = sorted(trainers, key=lambda b: len(b.queue))
        blocked = False
        for tr in order:
            if blocked:
                break
            added = 0
            while len(tr.queue) + added < qt and pop < cap and len(tr.queue) + added < 5:
                kind = self.pick_unit(obs, counts)
                cost = g.UNITS[kind]['cost']
                if cry - cost < reserve:
                    blocked = True
                    break
                if cry < cost:
                    if kind == 'knight' and self.home_threat == []:
                        blocked = True      # save up for the knight
                        break
                    kind = 'spear'
                    cost = g.UNITS[kind]['cost']
                    if cry < cost:
                        break
                c.train(tr, kind)
                cry -= cost
                pop += 1
                added += 1
                counts[kind] += 1
        return cry

    # ------------------------------------------------------------------ movement planner
    def plan_moves(self, c, movers, occ):
        """movers: list of dict(u, F, stop, lateral). occ: cells blocked for movement."""
        claimed = set()
        order = sorted(movers, key=lambda m: (m['F'].get(m['u'].pos, INF), m['u'].id))
        swamp = self.swamp
        nbrs = self.nbrs
        for m in order:
            u = m['u']
            F = m['F']
            p = u.pos
            fp = F.get(p, INF)
            if fp <= m['stop']:
                occ.add(p)
                continue
            best = None
            bkey = None
            for n in nbrs[p]:
                if n in occ or n in claimed or n in self.bcells:
                    continue
                fn = F.get(n)
                if fn is None:
                    continue
                if fn >= fp and not (m.get('lateral') and fn == fp):
                    continue
                key = (fn, n in swamp, sum(1 for q in nbrs[n] if q in occ))
                if bkey is None or key < bkey:
                    bkey = key
                    best = n
            if best is None:
                occ.add(p)
                self.stuck[u.id] += 1
                continue
            path = [best]
            if self.UN[u.kind]['move'] >= 2 and best not in swamp and F.get(best, INF) > m['stop']:
                b2 = None
                k2 = None
                for n in nbrs[best]:
                    if n == p or n in occ or n in claimed or n in self.bcells:
                        continue
                    fn = F.get(n)
                    if fn is None or fn >= F[best]:
                        continue
                    key = (fn, n in swamp)
                    if k2 is None or key < k2:
                        k2 = key
                        b2 = n
                if b2 is not None:
                    path.append(b2)
            for cell in path:
                claimed.add(cell)
            c.step(u, path)
            self.stuck[u.id] = 0

    # ------------------------------------------------------------------ objectives
    def choose_objective(self, obs):
        """returns (kind, field, ref_cells). Holy sites on my half first, then the enemy base."""
        g = self.game
        best = None
        if self.obj_site is not None:
            h = next((x for x in obs.holy if x.id == self.obj_site), None)
            if h is None or h.holder == self.me:
                self.obj_site = None
        if self.obj_site is None and obs.round >= self.site_round:
            for h in obs.holy:
                if h.holder == self.me:
                    continue
                cell = h.cells[0]
                dm = self.D_me.get(cell, INF)
                de = self.D_en.get(cell, INF)
                if dm >= INF or dm > de + 3:
                    continue
                key = (dm, h.id)
                if best is None or key < best[0]:
                    best = (key, h)
            if best is not None:
                self.obj_site = best[1].id
        if self.obj_site is not None:
            h = next(x for x in obs.holy if x.id == self.obj_site)
            return 'site', self.get_field(('site', h.id), h.cells), h
        return 'base', self.get_field('enbase', g.enemy_base_cells), None

    def power(self, units_hp_atk):
        hp = sum(x[0] for x in units_hp_atk)
        atk = sum(x[1] for x in units_hp_atk)
        return hp * atk / 1000.0

    def local_ratio(self, u, obs, en_units, en_def):
        """my local strength / enemy local strength around unit u (units + finished towers / castles)."""
        m_hp = m_atk = 0
        for v in obs.units:
            if v.kind in FIGHT_KINDS and dist(u.pos, v.pos) <= 6:
                m_hp += v.hp
                m_atk += ATK[v.kind]
        for b in obs.buildings:
            if b.build_left == 0 and b.kind in ('tower', 'castle') and dist(u.pos, b.pos) <= 7:
                m_hp += b.hp
                m_atk += 56 if b.kind == 'castle' else 20
        e_hp = e_atk = 0
        for e in en_units:
            if e.kind in FIGHT_KINDS and dist(u.pos, e.pos) <= 8:
                e_hp += e.hp
                e_atk += ATK.get(e.kind, 8)
        for e in en_def:
            if dist(u.pos, e.pos) <= 8:
                e_hp += e.hp
                e_atk += 56 if e.kind == 'castle' else 20
        return (m_hp * m_atk + 1.0) / (e_hp * e_atk + 1.0)

    # ------------------------------------------------------------------ military
    def military(self, obs, c):
        g = self.game
        t = obs.round
        units = obs.units
        if not units:
            return
        byid = obs.by_id
        UN = self.UN
        mybase = self.mybase

        F_en = self.get_field('enbase', g.enemy_base_cells)
        rally = self.rally
        F_ra = self.get_field(('rally', rally), [rally])
        F_hm = self.get_field('home', g.my_base_cells)

        en_units = self.en_units
        en_def = [e for e in self.en_blds if e.kind in ('tower', 'castle') and e.build_left == 0]
        targets = [e for e in en_units if e.kind != 'scout'] + en_def
        targets_atk = [e for e in en_units if e.kind != 'scout']

        army = [u for u in units if u.kind in FIGHT_KINDS]
        n_army = len(army)
        alive = {u.id for u in units}
        self.released &= alive

        # ---------- mode switching
        retreating = t < self.retreat_until
        if not self.attack_mode:
            ready = sum(1 for u in army if F_ra.get(u.pos, INF) <= 10)
            n_kn = sum(1 for u in army if u.kind == 'knight')
            tech_ok = (not self.go_upgrade) or (obs.upgraded and n_kn >= 4) or t >= 200 or n_army >= self.big_army
            eff_size = self.attack_size if t < 300 else min(self.attack_size, 10)
            if (not retreating and t >= 35 and n_army >= eff_size and ready >= 0.6 * n_army and tech_ok):
                self.attack_mode = True
                self.peak = n_army
                self.released = {u.id for u in army}
        else:
            self.peak = max(self.peak, n_army)
            if n_army <= max(4, int(0.35 * self.peak)):
                self.attack_mode = False
                self.released = set()
                self.fails += 1
                self.attack_size = min(40, self.attack_size + 4)
            else:
                # strength check: retreat if clearly outmatched
                rel = [u for u in army if u.id in self.released]
                if rel and en_units:
                    cx = sum(u.pos[0] for u in rel) / len(rel)
                    cr = sum(u.pos[1] for u in rel) / len(rel)
                    cen = (int(round(cx)), int(round(cr)))
                    me_p = self.power([(u.hp, ATK[u.kind]) for u in rel if dist(u.pos, cen) <= 10])
                    en_near = [e for e in en_units if dist(e.pos, cen) <= 10]
                    en_p = self.power([(e.hp, ATK.get(e.kind, 8)) for e in en_near])
                    for e in en_def:
                        if dist(e.pos, cen) <= 9:
                            en_p += self.power([(e.hp, 40 if e.kind == 'castle' else 20)])
                    mind = min([dist(u.pos, e.pos) for u in rel for e in en_near] or [99])
                    if en_near and mind >= 5 and me_p < self.retreat_ratio * en_p:
                        self.attack_mode = False
                        self.released = set()
                        self.retreat_until = t + 15
                        self.attack_size = min(40, max(self.attack_size, n_army + 6))
                        retreating = True

        # emergency: my base is being hit while the army is away -> bring everyone home
        mb = obs.base
        if self.attack_mode and mb is not None and mb.hp < 800 and len(self.home_threat) >= 2:
            far = sorted(dist(u.pos, mybase) for u in army)
            if far and far[len(far) // 2] > 12:
                self.attack_mode = False
                self.released = set()
                self.retreat_until = t + 25
                retreating = True

        # waves: units at home get released together
        if self.attack_mode:
            home = [u for u in army if u.id not in self.released]
            if len(home) >= 4:
                for u in home:
                    self.released.add(u.id)

        obj_kind, F_obj, obj_ref = self.choose_objective(obs)
        rel_units = [u for u in army if u.id in self.released]
        fvals = sorted(F_obj.get(u.pos, INF) for u in rel_units)
        med = fvals[len(fvals) // 2] if fvals else INF
        self.thought = (f'{"ATK" if self.attack_mode else ("RET" if retreating else "RALLY")} army={n_army} '
                        f'obj={obj_kind}{obj_ref.id if obj_ref else ""} thr={len(self.home_threat)} sz={self.attack_size}')

        contact = None
        if self.attack_mode and obj_kind == 'base':
            targets = targets_atk       # an attacking army ignores towers / castles on its way to the base
        if targets:
            srcs = []
            for e in targets:
                srcs.extend(e.cells if e.building else [e.pos])
            contact = self.bfs(srcs, maxd=16)

        occ = set(self.bcells) | set(self.en_upos)
        movers = []
        home_alert = len(self.home_threat) > 0
        for u in units:
            rng = UN[u.kind]['range']
            inr = [byid[i] for i in u.in_range if i in byid]
            uin = [e for e in inr if not e.building]
            din = [e for e in inr if e.building and e.kind in ('tower', 'castle')]
            bin_ = [e for e in inr if e.building and e.kind not in ('tower', 'castle')]
            is_rel = u.id in self.released
            stay = False
            if uin:
                stay = True
            elif din:
                if (self.attack_mode and is_rel and obj_kind == 'base' and u.kind != 'ballista'
                        and self.stuck[u.id] < 3):
                    stay = False        # run past the castle / tower: the base is the target
                else:
                    stay = True
            elif bin_:
                if not self.attack_mode:
                    stay = True
                elif any(e.kind == 'base' for e in bin_) or self.stuck[u.id] >= 2:
                    stay = True
                elif F_en.get(u.pos, INF) <= 3:
                    stay = True
            if u.kind == 'medic':
                stay = False
            if stay:
                occ.add(u.pos)
                if uin:
                    if u.target is not None:
                        c.hold(u)
                elif bin_:
                    pick = None
                    for e in bin_:
                        if e.kind == 'base':
                            pick = e
                            break
                    if pick is None:
                        pick = min(bin_, key=lambda e: e.hp)
                    if u.target != pick.id:
                        c.attack(u, pick)
                continue

            F = None
            stop = rng
            lateral = self.stuck[u.id] >= 2
            aggro = 4
            if self.attack_mode and is_rel:
                aggro = 9
            if retreating:
                aggro = 0
            if home_alert and not is_rel and dist(u.pos, mybase) <= 14:
                aggro = max(aggro, 12)
            if contact is not None and targets and u.kind != 'medic' and aggro > 0:
                nd = min(dist(u.pos, e.pos) for e in targets)
                if nd <= aggro and u.pos in contact:
                    favorable = True
                    if not (self.attack_mode and is_rel):
                        ratio = self.local_ratio(u, obs, en_units, en_def)
                        prev = self.engaged.get(u.id, True)
                        favorable = ratio >= (0.7 if prev else 1.0)
                        self.engaged[u.id] = favorable
                    if favorable:
                        F = contact
                        stop = max(rng, 1) if u.kind != 'ballista' else 5
                    else:
                        # outgunned: pull back towards the base / towers instead of feeding units one by one
                        F = F_hm
                        stop = 3
            if F is None:
                if u.kind == 'medic':
                    if self.attack_mode and is_rel:
                        fu = F_obj.get(u.pos, INF)
                        if fu <= med + 2:
                            continue
                        F = F_obj
                    else:
                        if F_ra.get(u.pos, INF) <= 2:
                            continue
                        F = F_ra
                    stop = 0
                elif self.attack_mode and is_rel and u.kind in FIGHT_KINDS:
                    F = F_obj
                    if obj_kind == 'site':
                        stop = 1
                    else:
                        stop = max(rng, 1) if u.kind != 'ballista' else 5
                    fu = F.get(u.pos, INF)
                    lead = 0 if u.kind == 'ballista' else 5
                    if fu < med - lead and fu > stop and self.stuck[u.id] < 3:
                        occ.add(u.pos)
                        self.stuck[u.id] += 1
                        continue
                else:
                    F = F_ra
                    stop = 2
            if F is None or u.pos not in F:
                occ.add(u.pos)
                continue
            movers.append(dict(u=u, F=F, stop=stop, lateral=lateral))
        self.plan_moves(c, movers, occ)
