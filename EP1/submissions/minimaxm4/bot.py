"""Epic AI war bot: economy first, tech into knights, wave attacks, holy-site control."""
from collections import deque, Counter
from arena_sdk import *

INF = 10 ** 9
ARMY = ('spear', 'shield', 'archer', 'knight')
SIEGE = ('sapper', 'ballista')
STRENGTH = dict(spear=38, shield=42, archer=33, knight=134, ballista=60, scout=18, medic=15, sapper=30)


def toward(c, t, n):
    for _ in range(n):
        best = min(neighbors(c), key=lambda x: (dist(x, t), x))
        c = best
    return c


class Bot:
    def setup(self, game):
        g = self.g = game
        self.cells = list(g.cells)
        self.idx = {c: i for i, c in enumerate(self.cells)}
        self.N = len(self.cells)
        self.adj = [[self.idx[n] for n in neighbors(c) if n in self.idx and g.walkable(n)] for c in self.cells]
        self.swamp = [c in g.swamps for c in self.cells]
        self.my_bcells = [self.idx[c] for c in g.my_base_cells]
        self.en_bcells = [self.idx[c] for c in g.enemy_base_cells]
        self.sites = [[self.idx[c] for c in s] for s in g.holy_sites]
        self.zone = []
        for s in g.holy_sites:
            z = set()
            for c in s:
                for x in cells_within(c, 2):
                    j = self.idx.get(x)
                    if j is not None:
                        z.add(j)
            self.zone.append(z)
        best = None
        for k, s in enumerate(self.sites):
            c0 = self.cells[s[0]]
            d = abs(dist(c0, g.my_base) - dist(c0, g.enemy_base))
            if best is None or d < best[0]:
                best = (d, k)
        self.stage_site = best[1] if best else None
        self.fields = {}
        self.launched = set()
        self.last_launch = -999
        self.prev_base_hp = None
        self.defend_until = 0
        self.en_count = Counter()
        self.rush = False
        self.rush_round = -999
        self.garrison = set()
        best = None
        for k, s in enumerate(self.sites):
            d = dist(self.cells[s[0]], g.my_base)
            if best is None or d < best[0]:
                best = (d, k)
        self.flank_site = best[1] if best else None

    # ------------------------------------------------------------------ pathing
    def _bfs(self, sources, scost, extra=None):
        adj, swamp, bset = self.adj, self.swamp, self.bset
        if extra:
            bset = bset | extra
        d = [INF] * self.N
        if scost <= 1:
            q = deque()
            for s in sources:
                if d[s] == INF:
                    d[s] = 0
                    q.append(s)
            while q:
                i = q.popleft()
                di = d[i] + 1
                for j in adj[i]:
                    if d[j] == INF and j not in bset:
                        d[j] = di
                        q.append(j)
            return d
        maxd = 160
        buckets = [[] for _ in range(maxd)]
        for s in sources:
            if d[s] == INF:
                d[s] = 0
                buckets[0].append(s)
        for dd in range(maxd):
            b = buckets[dd]
            if not b:
                continue
            for i in b:
                if d[i] != dd:
                    continue
                for j in adj[i]:
                    if j in bset:
                        continue
                    nd = dd + (scost if swamp[j] else 1)
                    if nd < d[j] and nd < maxd:
                        d[j] = nd
                        buckets[nd].append(j)
        return d

    def field(self, key, sources, fast=False, extra=None):
        k = (key, fast)
        f = self.fields.get(k)
        if f is None:
            f = self.fields[k] = self._bfs(list(sources), 3 if fast else 1, extra)
        return f

    # ------------------------------------------------------------------ main
    def act(self, obs):
        c = Commands()
        self.fields = {}
        idx = self.idx
        self.bset = set(self.my_bcells) | set(self.en_bcells)
        for b in obs.buildings:
            for x in b.cells:
                self.bset.add(idx[x])
        self.eunits = obs.enemy_units()
        self.ebuild = obs.enemy_buildings()
        for e in self.ebuild:
            for x in e.cells:
                self.bset.add(idx[x])
        for e in obs.last_seen:
            if e.building:
                for x in e.cells:
                    self.bset.add(idx[x])
        self.eupos = {idx[e.pos]: e for e in self.eunits}
        self.en_count = Counter(e.kind for e in self.eunits)
        for e in obs.last_seen:
            if not e.building and obs.round - e.round <= 40:
                self.en_count[e.kind] += 1
        self.free_sites = sum(1 for h in obs.holy if not (h.holder == obs.me and h.progress >= 10))
        try:
            self.economy(obs, c)
        except Exception as ex:           # never let build logic kill the turn
            print('economy error', repr(ex))
        self.military(obs, c)
        return c

    # ------------------------------------------------------------------ economy
    def economy(self, obs, c):
        g = self.g
        U, B = g.UNITS, g.BUILDINGS
        real = obs.crystal
        obs.crystal = 10 ** 7               # let the SDK planners ignore money
        money = real
        bs = obs.buildings
        cnt = Counter(b.kind for b in bs)
        mb, eb = g.my_base, g.enemy_base
        rnd = obs.round
        ncol, nbar, ntow = cnt['collector'], cnt['barracks'], cnt['tower']
        ncas, nws = cnt['castle'], cnt['workshop']
        army_n = sum(1 for u in obs.units if u.kind in ARMY)
        near_str = sum(STRENGTH[e.kind] for e in self.eunits if dist(e.pos, mb) <= 9)
        my_str = sum(STRENGTH[u.kind] for u in obs.units if u.kind in ARMY + SIEGE)
        for b in bs:
            if b.kind in ('tower', 'castle') and b.build_left == 0:
                my_str += 100 if b.kind == 'tower' else 250
        threat = near_str > 0.6 * my_str
        reserve = 0
        placed = []

        def ok_spot(kind, cell):
            ok, _ = obs.can_build(kind, cell)
            if not ok:
                return False
            cells = g.build_cells(kind, cell)
            r = 1 if len(cells) > 1 else 0
            for pk, pc, pcells in placed:
                if any(x in pcells for x in cells):
                    return False
                rs = r + (1 if len(pcells) > 1 else 0)
                d = dist(cell, pc) - rs
                if d <= 0 or (rs and d == 1):
                    return False
            return True

        def buy(kind, cell, ore=None):
            nonlocal money
            cost = B[kind]['cost']
            if money < cost:
                return False
            c.build(kind, cell, ore)
            money -= cost
            placed.append((kind, tuple(cell), set(g.build_cells(kind, cell))))
            return True

        def find(kind, near, limit=25, cond=None):
            for cell in obs.build_spots(kind, near, limit):
                if (cond is None or cond(cell)) and ok_spot(kind, cell):
                    return cell
            return None

        def want(cost, full):
            nonlocal reserve
            reserve = max(reserve, cost if full else min(cost, money // 2))

        tech = not obs.upgraded                 # before / during the upgrade: essentials only
        saving = (tech and obs.upgrade_left is None and ncol >= 2
                  and ((rnd >= 100 and army_n >= 10) or rnd >= 130))
        if saving and threat:
            saving = False
        if saving and money >= 320:
            c.upgrade()
            money -= 320
            saving = False
        elif saving:
            want(320, True)
        open_ = obs.upgraded or not saving     # optional buildings allowed
        early = open_ and (rnd >= 60 or army_n >= 12)

        # 1) first barracks
        if nbar == 0:
            cell = find('barracks', toward(mb, eb, 4))
            if cell and money >= 60:
                buy('barracks', cell)
                nbar += 1
            else:
                want(60, True)

        # 1b) more production: a second barracks early (doubles output), a third only when money piles up
        if open_ and nbar + ncas < 5 and ((nbar == 1 and rnd >= 14) or (nbar == 2 and money >= 150)):
            cell = find('barracks', mb, 40, lambda x: dist(x, mb) <= 6)
            if cell and money >= 60:
                buy('barracks', cell)
                nbar += 1
            else:
                want(60, nbar == 1)

        # 1c) workshop: -2 training rounds for every barracks next to it (later: units come first)
        if open_ and nws == 0 and rnd >= 70 and nbar >= 1:
            b0 = min((b for b in bs if b.kind == 'barracks' and b.build_left == 0),
                     key=lambda b: dist(b.pos, mb), default=None)
            if b0 is not None:
                cell = find('workshop', b0.pos, 40, lambda x: 4 <= dist(x, b0.pos) <= 5)
                if cell and money >= 115:
                    buy('workshop', cell)
                else:
                    want(115, False)

        # 2) collectors on free ores on my side (army first, then economy)
        need_army = (0, 0, 0, 5, 7, 10, 12)
        spots = obs.collector_spots()
        spots = [(cell, o) for cell, o in spots if dist(cell, mb) <= dist(cell, eb) + 2 or rnd > 150]
        spots.sort(key=lambda s: dist(s[0], mb))
        taken = set()
        for cell, o in spots:
            if o.id in taken:
                continue
            if (money < B['collector']['cost'] or (not open_ and ncol >= 2)
                    or (not early and ncol >= 2) or army_n < need_army[min(ncol, 6)]):
                if ncol < 2:
                    want(B['collector']['cost'], True)
                elif early and ncol < 6 and army_n >= need_army[min(ncol, 6)]:
                    want(B['collector']['cost'], False)
                break
            buy('collector', cell, o)
            taken.add(o.id)
            ncol += 1

        # 3) population
        if not saving and obs.pop_cap - obs.pop <= 1 and obs.pop >= 8 and nbar + ncas < 6:
            cell = find('barracks', mb, 40, lambda x: dist(x, mb) <= 6)
            if cell and money >= 60:
                buy('barracks', cell)
                nbar += 1
            else:
                want(60, True)

        # 4) towers
        if early and ntow == 0:
            cell = find('tower', toward(mb, eb, 4), 25, lambda x: 3 <= dist(x, mb) <= 5)
            if cell and money >= 110:
                buy('tower', cell)
            else:
                want(110, False)
        elif early and ntow == 1 and rnd >= 90 and army_n >= 14:
            cell = find('tower', toward(mb, eb, 5), 25, lambda x: 3 <= dist(x, mb) <= 6)
            if cell and money >= 110:
                buy('tower', cell)
            else:
                want(110, False)

        # 5) outpost barracks next to a free ore I cannot reach yet
        have = {o.id for _, o in spots} | taken
        covered = set()
        for b in bs:
            reach = 6 if b.kind != 'base' else 5
            for o in obs.ores:
                if dist(b.pos, o.pos) <= reach:
                    covered.add(o.id)
        cand = [o for o in obs.ores if o.id not in have and o.id not in covered and o.collector_owner is None
                and (o.left is None or o.left > 0) and dist(o.pos, mb) < dist(o.pos, eb)]
        cand.sort(key=lambda o: dist(o.pos, mb))
        if (open_ and cand and ncol < (4 if tech else 6) and nbar >= 1
                and (army_n >= 8 or dist(cand[0].pos, mb) <= 5)):
            if money >= 60:
                o = cand[0]
                for cell in neighbors(o.pos):
                    if g.terrain(cell) != 'open':
                        continue
                    b = find('barracks', cell, 6, lambda x: 3 <= dist(x, cell) <= 5)
                    if b:
                        buy('barracks', b)
                        nbar += 1
                        break
            else:
                want(60, False)

        # 6) castle
        if obs.upgraded and ncas == 0:
            cell = find('castle', toward(mb, eb, 4), 30, lambda x: dist(x, mb) <= 7)
            if cell and money >= 240:
                buy('castle', cell)
            else:
                want(240, False)

        # 8) more towers late
        if obs.upgraded and ntow < 3 and rnd >= 120 and money >= 250:
            cell = find('tower', toward(mb, eb, 5), 25, lambda x: 3 <= dist(x, mb) <= 7)
            if cell:
                buy('tower', cell)

        obs.crystal = real

        # ---- training
        budget = money - reserve
        counts = Counter(u.kind for u in obs.units)
        trainers = [b for b in bs if b.kind in ('barracks', 'castle') and b.build_left == 0]
        for b in trainers:
            for k, _ in b.queue:
                counts[k] += 1
        pop = obs.pop
        for b in trainers:
            qmax = 3 if b.kind == 'barracks' else 4
            n = 0
            while len(b.queue) + n < qmax and pop < obs.pop_cap:
                kind = self.pick_unit(obs, counts)
                cost = U[kind]['cost']
                if budget < cost and not (self.rush and kind == 'sapper'):
                    break
                if money < cost:
                    break
                c.train(b, kind)
                budget -= cost
                money -= cost
                pop += 1
                counts[kind] += 1
                n += 1

    def pick_unit(self, obs, counts):
        en = self.en_count
        up = obs.upgraded
        army = sum(counts[k] for k in ARMY)
        if self.rush and counts['sapper'] < 5:
            return 'sapper'
        if self.free_sites and counts['scout'] < 1 and obs.round < 260 and army >= 2:
            return 'scout'
        if up:
            w = dict(knight=4.0, shield=1.5, archer=1.6, spear=0.8, sapper=1.3, ballista=0.7)
        else:
            w = dict(spear=1.0, shield=1.5, archer=3.0)
        if army >= 8 and counts['medic'] * 10 < army:
            w['medic'] = 1.2
        w['spear'] = w.get('spear', 0) + 0.9 * en['knight'] + 0.4 * en['scout']
        w['shield'] = w.get('shield', 0) + 0.7 * en['archer'] + 0.4 * en['ballista']
        w['archer'] = w.get('archer', 0) + 0.7 * en['spear'] + 0.7 * en['sapper']
        if up:
            w['knight'] += 0.7 * (en['archer'] + en['shield']) + 0.4 * en['ballista']
        best, bv = None, -1.0
        for k, wk in w.items():
            v = wk / (1.0 + counts[k])
            if v > bv:
                best, bv = k, v
        return best

    # ------------------------------------------------------------------ military
    def pick_site(self, u, obs):
        """scouts: take the site nearest to my base and keep it garrisoned."""
        return self.flank_site

    def choose_target(self, u, inr_u, inr_b, mode, focus_base):
        k = u.kind
        ebase = next((e for e in inr_b if e.kind == 'base'), None)
        if k in SIEGE:
            if ebase is not None and mode == 'A':
                return ebase
            if inr_b:
                return min(inr_b, key=lambda e: (e.kind == 'base', e.hp))
            return min(inr_u, key=lambda e: e.hp) if inr_u else None
        if ebase is not None and mode == 'A' and k != 'archer' and (focus_base or not inr_u):
            return ebase
        if inr_u:
            return min(inr_u, key=lambda e: (e.hp, -self.g.UNITS[e.kind]['cost']))
        if inr_b:
            return min(inr_b, key=lambda e: (e.kind == 'base' and mode != 'A', e.hp))
        return None

    def military(self, obs, c):
        g = self.g
        idx, cells, adj = self.idx, self.cells, self.adj
        U = g.UNITS
        mine = obs.units
        if not mine:
            return
        by_id = obs.by_id
        eu, eupos, eb = self.eunits, self.eupos, self.ebuild
        mb = g.my_base
        rnd = obs.round
        preset = g.theme in ('bastion', 'guild')

        danger = set()
        for e in list(eb) + [x for x in obs.last_seen if x.building]:
            if e.kind in ('tower', 'castle') and e.get('build_left', 0) == 0:
                for y in cells_within(e.pos, 6 if e.kind == 'castle' else 5):
                    j = idx.get(y)
                    if j is not None:
                        danger.add(j)

        army = [u for u in mine if u.kind in ARMY]
        my_val = sum(STRENGTH[u.kind] for u in mine if u.kind in ARMY + SIEGE)
        en_val = sum(STRENGTH[e.kind] for e in eu)
        known_def = [x for x in list(eb) + list(obs.last_seen)
                     if x.building and x.kind in ('tower', 'castle') and x.get('build_left', 0) == 0]
        est_en = (en_val + sum(STRENGTH[e.kind] for e in obs.last_seen
                               if not e.building and rnd - e.round <= 40)
                  + sum(100 if x.kind == 'tower' else 250 for x in known_def))
        en_known = en_val + sum(STRENGTH[e.kind] for e in obs.last_seen
                                if not e.building and rnd - e.round <= 25)
        near_home = [e for e in eu if dist(e.pos, mb) <= 10]
        close_home = [e for e in eu if dist(e.pos, mb) <= 7]
        base = obs.base
        if base is not None:
            if self.prev_base_hp is not None and base.hp < self.prev_base_hp:
                self.defend_until = rnd + 12
            self.prev_base_hp = base.hp
        defend = bool(near_home) or rnd <= self.defend_until

        # ---- waves
        home_guard = set()
        if army:
            k = max(2, len(army) // 5)
            for u in sorted(army, key=lambda u: (dist(u.pos, mb), u.id))[:k]:
                home_guard.add(u.id)
        # early game: spread the first units over the holy sites ("split to capture"), like the strong bots do
        site_assign = {}
        late = rnd >= 300 and sum(1 for h in obs.holy if h.holder == 1 - obs.me) > sum(1 for h in obs.holy if h.holder == obs.me)
        if (rnd < 50 or late) and self.free_sites > 0:
            cnt_k = {}
            for u in mine:
                if u.kind == 'scout' and self.flank_site is not None:
                    cnt_k[self.flank_site] = cnt_k.get(self.flank_site, 0) + 1
            for u in sorted(army, key=lambda u: u.id):
                if u.id in home_guard or u.id in self.launched:
                    continue
                best = None
                for h in obs.holy:
                    if h.holder == obs.me and h.progress >= 10:
                        continue
                    c0 = self.cells[self.sites[h.id][0]]
                    if not late and dist(c0, mb) > dist(c0, g.enemy_base) + 3:
                        continue
                    key = (cnt_k.get(h.id, 0), dist(u.pos, c0))
                    if best is None or key < best[0]:
                        best = (key, h.id)
                if best is not None:
                    site_assign[u.id] = best[1]
                    cnt_k[best[1]] = cnt_k.get(best[1], 0) + 1
        self.launched &= {u.id for u in mine}
        reserves = [u for u in army if u.id not in self.launched and u.id not in home_guard]
        ebase = next((e for e in eb if e.kind == 'base'), None)
        ebase_hp = ebase.hp if ebase is not None else 1200
        attacking = bool(self.launched)
        if reserves and not defend:
            val = sum(STRENGTH[u.kind] for u in reserves)
            n = len(reserves)
            launch = False
            if ebase_hp < 400:
                launch = True
            elif attacking and n >= 2 and val >= max(200, est_en * 0.6):
                launch = True
            elif preset and n >= 4 and val >= max(150, est_en * 0.9):
                launch = True
            elif n >= 6 and val >= max(300, est_en * 1.1, rnd * 4.0):
                launch = True
            elif rnd >= 220 and n >= 4 and val >= 160:
                launch = True
            if launch:
                self.launched |= {u.id for u in reserves}
                self.last_launch = rnd
                attacking = True
        retreat = False
        stage = self.stage_site
        center_ok = True
        stage_zone = self.zone[stage] if center_ok else None

        # ---- sapper backdoor: the enemy army is on my half of the map, so its base is empty
        sappers = [u for u in mine if u.kind == 'sapper']
        if not self.rush and False and rnd >= 25 and sum(1 for e in eu if dist(e.pos, mb) < dist(e.pos, g.enemy_base)) >= 5:
            self.rush = True
            self.rush_round = rnd
        elif self.rush and not sappers and rnd - self.rush_round > 45:
            self.rush = False
        go = self.rush and (len(sappers) >= 3 or rnd - self.rush_round >= 25)
        stealth = None

        siege = 0
        if ebase is not None:
            for u in mine:
                if ebase.id in u.in_range:
                    siege += g.damage(u.kind, 'base')
        focus_base = ebase is not None and ebase.hp <= siege * 5

        stays = set()
        movers = []
        for u in mine:
            i = idx[u.pos]
            k = u.kind
            if k == 'medic':
                hurt = None
                tgt, bd = None, 10
                for a in mine:
                    if a.id == u.id or a.kind in ('medic', 'ballista') or a.hp >= U[a.kind]['hp']:
                        continue
                    d = dist(a.pos, u.pos)
                    if d <= 2:
                        hurt = a
                        break
                    if d < bd:
                        bd, tgt = d, a
                if hurt is not None:
                    stays.add(i)
                    continue
                if tgt is None:
                    bd = 10 ** 9
                    for a in mine:
                        if a.id == u.id or a.kind in ('medic', 'scout', 'ballista'):
                            continue
                        d = dist(a.pos, u.pos)
                        if d < bd:
                            bd, tgt = d, a
                if tgt is not None and bd > 2:
                    movers.append((bd, u, None, idx[tgt.pos]))
                else:
                    stays.add(i)
                continue

            if k == 'scout':
                site = self.pick_site(u, obs)
                if site is not None:
                    if i in self.zone[site]:
                        stays.add(i)
                    else:
                        movers.append((0, u, self.field(('site', site), self.sites[site], True), None))
                    continue

            rush_sapper = k == 'sapper' and go
            if rush_sapper:
                mode = 'A'
            elif defend and (dist(u.pos, mb) <= 30 or u.id not in self.launched):
                mode = 'D'
            elif u.id in site_assign:
                mode = 'G'
            elif u.id in self.launched:
                mode = 'A'
            elif k in ARMY:
                mode = 'H' if u.id in home_guard else 'S'
            else:
                mode = 'A' if (attacking and k == 'medic') else 'S'
            inr = [by_id[t] for t in u.in_range if t in by_id]
            if rush_sapper:
                inr = [e for e in inr if e.building]
            if inr:
                inr_u = [e for e in inr if not e.building]
                inr_b = [e for e in inr if e.building]
                tgt = self.choose_target(u, inr_u, inr_b, mode, focus_base)
                if tgt is not None and tgt.id != u.target:
                    c.attack(u, tgt)
                stays.add(i)
                continue

            fast = k in ('knight', 'scout')
            ne, nd = None, 10 ** 9
            for e in eu:
                d = dist(u.pos, e.pos)
                if d < nd:
                    nd, ne = d, e
            if k == 'ballista' and mode != 'A' and nd <= 8:
                stays.add(i)
                continue

            if mode == 'D':
                if near_home:
                    f = self.field('def', [idx[e.pos] for e in near_home], fast)
                else:
                    f = self.field('home', self.my_bcells, fast)
            elif mode == 'G':
                gs = site_assign[u.id]
                if i in self.zone[gs]:
                    if ne is not None and nd <= 4 and idx[ne.pos] not in danger:
                        f = self.field('enemy', eupos, fast)
                        movers.append((f[i], u, f, None))
                    else:
                        stays.add(i)
                    continue
                f = self.field(('site', gs), self.sites[gs], fast)
                movers.append((f[i], u, f, None))
                continue
            elif mode == 'A':
                if rush_sapper:
                    if stealth is None:
                        stealth = set()
                        for e in eu:
                            for x in cells_within(e.pos, 1):
                                j = idx.get(x)
                                if j is not None:
                                    stealth.add(j)
                    f = self.field('stealth', self.en_bcells, False, stealth)
                    if f[i] >= INF:
                        f = self.field('base', self.en_bcells, fast)
                else:
                    f = self.field('base', self.en_bcells, fast)
                    if ne is not None and nd <= 6:
                        f = self.field('enemy', eupos, fast)
            else:   # 'H' / 'S': hold the centre site, or wait at home near the towers
                if stage_zone is not None and u.id not in home_guard:
                    if i in stage_zone:
                        if ne is not None and nd <= 5 and idx[ne.pos] not in danger:
                            f = self.field('enemy', eupos, fast)
                            movers.append((f[i], u, f, None))
                        else:
                            stays.add(i)
                        continue
                    f = self.field('stage', self.sites[stage], fast)
                    if ne is not None and nd <= 5 and idx[ne.pos] not in danger:
                        f = self.field('enemy', eupos, fast)
                    movers.append((f[i], u, f, None))
                    continue
                if dist(u.pos, mb) <= 5:
                    if ne is not None and nd <= 4 and dist(ne.pos, mb) <= 7 and idx[ne.pos] not in danger:
                        f = self.field('enemy', eupos, fast)
                        movers.append((f[i], u, f, None))
                    else:
                        stays.add(i)
                    continue
                f = self.field('home', self.my_bcells, fast)
                if ne is not None and nd <= 5 and dist(ne.pos, mb) <= 8 and idx[ne.pos] not in danger:
                    f = self.field('enemy', eupos, fast)
            movers.append((f[i], u, f, None))

        fixed = set(self.bset) | set(eupos) | stays
        reserved = set()
        movers.sort(key=lambda m: (m[0], m[1].id))
        for prio, u, f, pt in movers:
            i = idx[u.pos]
            mv = U[u.kind]['move']
            if f is not None:
                cur = f[i]
                if cur >= INF:
                    continue
                val = f.__getitem__
            else:
                cur = dist(cells[i], cells[pt])
                val = lambda j: dist(cells[j], cells[pt])
            best, bv = None, INF
            for j in adj[i]:
                if j in fixed or j in reserved:
                    continue
                v = val(j)
                if v < bv:
                    best, bv = j, v
            if best is None or bv >= cur:
                continue
            path = [best]
            reserved.add(best)
            if mv == 2 and not self.swamp[best]:
                b2, v2 = None, INF
                for j in adj[best]:
                    if j in fixed or j in reserved or j == i:
                        continue
                    v = val(j)
                    if v < v2:
                        b2, v2 = j, v
                if b2 is not None and v2 < bv:
                    path.append(b2)
                    reserved.add(b2)
            c.step(u, [cells[j] for j in path])

        c.think('r%d val %d en %d est %d launched %d def %d col %d' % (
            rnd, my_val, en_val, est_en, len(self.launched), int(defend),
            sum(1 for b in obs.buildings if b.kind == 'collector')))
