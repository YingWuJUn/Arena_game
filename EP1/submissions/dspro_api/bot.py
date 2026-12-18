"""史诗AI战争模拟器 bot —— v16 最终版
策略概要：
- 流场寻路：每回合对敌基地/己方基地做 BFS，单位走最陡下降；骑士/斥候两格步；弩炮绝不进入敌方建筑5格内。
- 宏观：兵营(后方)→采集场x2→二兵营(前方延伸建造范围, guild 靠工坊)→采集场3-4(有位置才攒钱)→
  弓手海(弓.70/盾.20+医师+侦察兵)→r100升级→骑士/弩炮/城堡/工坊→三兵营。哨塔只在敌人到门口才建。
- 战争节奏：在家集结成团，实力占优或弩炮>=3 才整团出击；敌人在基地附近就家门口作战；
  bastion 守城堡线攒 4+ 弩炮再反推。
- 微操：集火分配(按可击杀贪心)、弩炮/工兵拆家、骑士冲锋选软目标、伤兵撤退、医师跟伤员、
  侦察兵避开敌人占圣地(2只按 id 轮转不同圣地)。
"""
from arena_sdk import *
from collections import deque
import time


class Bot:
    def setup(self, game):
        g = self.game = game
        cs = g.cells
        self.cellset = g.cellset
        self.nbrs = {c: [n for n in neighbors(c) if n in g.cellset] for c in cs}
        self.static_block = g.obstacles | g.ore_set
        self.ebc = set(g.enemy_base_cells)
        self.mbc = set(g.my_base_cells)
        self.swamps = g.swamps
        U = g.UNITS
        self.ucost = {k: U[k]['cost'] for k in U}
        self.uhp = {k: U[k]['hp'] for k in U}
        self.fwd = min(g.my_base_cells, key=lambda c: dist(c, g.enemy_base))
        self.bwd = max(g.my_base_cells, key=lambda c: dist(c, g.enemy_base))
        cand = [c for c in g.cells if 4 <= dist(c, g.my_base) <= 5 and g.walkable(c)]
        self.fwd2 = min(cand, key=lambda c: dist(c, g.enemy_base), default=self.fwd)
        cand3 = [c for c in g.cells if 8 <= dist(c, g.my_base) <= 9 and g.walkable(c)]
        self.fwd3 = min(cand3, key=lambda c: dist(c, g.enemy_base), default=self.fwd2)
        self.D0 = self.bfs(self.ebc, self.static_block).get(g.my_base, 999)
        th = g.theme
        self.push_th = {'plain': 380, 'swamp': 420, 'guild': 400, 'bastion': 0}[th]
        self.push_r = {'plain': 260, 'swamp': 260, 'guild': 240, 'bastion': 150}[th]
        self.attack_mode = False
        self.hold_forward = th == 'bastion'
        self.fwd_rally_flow = None
        self.ws_pos = None
        if g.opening:
            row = g.opening[self.game.me]
            for kind, pos in row.get('pieces', []):
                if kind == 'workshop':
                    self.ws_pos = tuple(pos)
                if kind == 'castle':
                    self.fwd_rally_flow = self.bfs({tuple(pos)}, self.static_block)
        self.defending = False
        self.site_d = [self.bfs(set(s), self.static_block) for s in g.holy_sites]
        self.rat1 = {'spear': .00, 'shield': .20, 'archer': .70, 'scout': .04, 'medic': .10, 'sapper': .02}
        self.rat2 = {'knight': .22, 'ballista': .18, 'shield': .16, 'archer': .16, 'spear': .10,
                     'sapper': .07, 'medic': .07, 'scout': .03}
        self.my_val = 0
        self.enemy_val = 0
        self.en_near_val = 0
        self.n_ball = 0
        self.n_knight = 0
        self.beacon_ever = False
        self.ws_ever = False
        self.scouts_ever = 0

    # ---------------------------------------------------------------- pathing
    def bfs(self, goals, blocked):
        d = {}
        dq = deque()
        for s in goals:
            d[s] = 0
            dq.append(s)
        nbrs = self.nbrs
        while dq:
            c = dq.popleft()
            nd = d[c] + 1
            for n in nbrs[c]:
                if n not in d and n not in blocked:
                    d[n] = nd
                    dq.append(n)
        return d

    def _pick(self, pos, D, blocked, reserved, occ, danger, dw):
        g = self.game
        dcur = D.get(pos, 9999)
        best = None
        for n in self.nbrs[pos]:
            if n in blocked or n in reserved or n in occ:
                continue
            d = D.get(n, 9999)
            if d >= dcur:
                continue
            score = d + (1.2 if dw and n in danger else 0.0) + (0.4 if n in g.swamps else 0.0)
            key = (score, g.norm(n), n)
            if best is None or key < best[0]:
                best = (key, n)
        return best[1] if best else None

    def _toward(self, pos, tgt, blocked, reserved, occ, danger, dw):
        g = self.game
        dcur = dist(pos, tgt)
        best = None
        for n in self.nbrs[pos]:
            if n in blocked or n in reserved or n in occ:
                continue
            d = dist(n, tgt)
            if d >= dcur:
                continue
            score = d + (1.2 if dw and n in danger else 0.0) + (0.4 if n in g.swamps else 0.0)
            key = (score, g.norm(n), n)
            if best is None or key < best[0]:
                best = (key, n)
        return best[1] if best else None

    def _huddle(self, pos, Dh, blocked, reserved, occ, danger, en_units):
        g = self.game
        dcur = Dh.get(pos, 9999)
        best = None
        for n in self.nbrs[pos]:
            if n in blocked or n in reserved or n in occ:
                continue
            d = Dh.get(n, 9999)
            if d > dcur:
                continue
            denemy = min((dist(n, e.pos) for e in en_units), default=99)
            score = (d, -denemy + (0.5 if n in danger else 0.0), g.norm(n))
            key = (score, n)
            if best is None or key < best[0]:
                best = (key, n)
        return best[1] if best else None

    # ---------------------------------------------------------------- act
    def act(self, obs):
        t0 = time.perf_counter()
        c = Commands()
        g = self.game
        units = obs.units
        blocked = set(self.static_block)
        for b in obs.buildings:
            blocked.update(b.cells)
        for e in obs.enemies:
            if e.building:
                blocked.update(e.cells)
        for e in obs.last_seen:
            if e.building:
                blocked.update(e.cells)
        Df = self.bfs(self.ebc, blocked)
        Dh = self.bfs(self.mbc, blocked)
        en_units = obs.enemy_units()
        en_cells = {e.pos for e in en_units}
        danger = set()
        for e in en_units:
            if e.kind in ('spear', 'shield', 'knight', 'sapper', 'scout'):
                danger.update(self.nbrs[e.pos])
        bcs = g.my_base_cells
        self.my_val = sum(self.ucost[u.kind] for u in units)
        self.enemy_val = sum(self.ucost[e.kind] for e in en_units)
        self.n_ball = sum(1 for u in units if u.kind == 'ballista')
        self.n_knight = sum(1 for u in units if u.kind == 'knight')
        en_near = [e for e in en_units if min(dist(e.pos, b) for b in bcs) <= 16]
        self.en_near_val = sum(self.ucost[e.kind] for e in en_near)
        self.en_min_d = min((min(dist(e.pos, b) for b in bcs) for e in en_near), default=99)
        if self.en_near_val >= 80 and self.en_near_val > self.my_val * 0.45:
            self.defending = True
        elif self.en_near_val == 0:
            self.defending = False
        eff_val = self.my_val + self.n_ball * 60 + self.n_knight * 20
        stronger = eff_val >= self.enemy_val + 40
        if self.game.theme == 'bastion':
            siege_ready = self.n_ball >= 4 and obs.round >= 30
        else:
            siege_ready = self.n_ball >= 3 or (self.n_ball >= 2 and obs.round >= 50)
        if self.attack_mode:
            if self.enemy_val > eff_val + 250:
                self.attack_mode = False
        else:
            if (stronger or siege_ready) and self.my_val >= self.push_th:
                self.attack_mode = True
            elif obs.round >= self.push_r:
                self.attack_mode = True
        for e in obs.enemies:
            if e.kind == 'base' and e.hp <= 300:
                self.attack_mode = True
        self.macro(obs, c, en_near)
        self.unit_orders(obs, c, Df, Dh, blocked, en_units, en_cells, danger, t0)
        c.think(f"{'ATK' if self.attack_mode else 'hold'}{' DEF' if self.defending else ''} "
                f"v={self.my_val}/{self.enemy_val} b={self.n_ball}")
        return c

    # ---------------------------------------------------------------- macro
    def macro(self, obs, c, en_near):
        g = self.game
        cry = obs.crystal
        r = obs.round
        bld = obs.buildings
        n_bar = sum(1 for b in bld if b.kind == 'barracks')
        n_col = sum(1 for b in bld if b.kind == 'collector')
        n_tower = sum(1 for b in bld if b.kind == 'tower')
        n_castle = sum(1 for b in bld if b.kind == 'castle')
        n_ws = sum(1 for b in bld if b.kind == 'workshop')
        # --- builds, in priority order (each before training)
        if n_bar == 0 and cry >= 60:
            spots = obs.build_spots('barracks', near=self.bwd, limit=3)
            if spots:
                c.build('barracks', spots[0])
                cry -= 60
        if n_col < 2 and cry >= 65:
            pairs = obs.collector_spots()
            if pairs:
                pairs.sort(key=lambda p: min(dist(p[0], b) for b in g.my_base_cells))
                c.build('collector', pairs[0][0], ore=pairs[0][1])
                cry -= 65
        if n_bar < 2 and r >= 10 and cry >= 60:
            near = self.ws_pos if self.ws_pos else self.fwd2
            spots = obs.build_spots('barracks', near=near, limit=3)
            if spots:
                c.build('barracks', spots[0])
                cry -= 60
        if self.en_min_d <= 8 and n_tower == 0 and cry >= 110:
            near = min(g.my_base_cells, key=lambda c: dist(c, en_near[0].pos))
            spots = obs.build_spots('tower', near=near, limit=3)
            if spots:
                c.build('tower', spots[0])
                cry -= 110
        elif self.game.theme == 'bastion' and n_tower < 2 and r >= 15 and cry >= 110:
            spots = obs.build_spots('tower', near=self.fwd2, limit=3)
            if spots:
                c.build('tower', spots[0])
                cry -= 110
        if not obs.upgraded and obs.upgrade_left is None and cry >= 420 and r >= 100:
            c.upgrade()
            cry -= 320
        # collectors 3+ (only if a spot is actually reachable)
        pairs34 = None
        if n_col < 6 and r >= 22:
            pairs34 = obs.collector_spots()
            if pairs34 and cry >= 65:
                pairs34.sort(key=lambda p: min(dist(p[0], b) for b in g.my_base_cells))
                c.build('collector', pairs34[0][0], ore=pairs34[0][1])
                cry -= 65
            elif not pairs34 and r >= 45 and not self.beacon_ever:
                n_beacon = sum(1 for b in bld if b.kind == 'beacon')
                if n_beacon == 0 and cry >= 100:
                    spots = obs.build_spots('beacon', near=self.fwd3, limit=3)
                    if spots:
                        c.build('beacon', spots[0])
                        cry -= 55
                        self.beacon_ever = True
        # --- reserve for the next urgent goal
        reserve = 0
        if n_bar < 2 and r >= 10:
            reserve = 60
        elif n_col < 2:
            reserve = 65
        elif self.en_min_d <= 8 and n_tower == 0:
            reserve = 110
        elif pairs34:
            reserve = 65
        elif not obs.upgraded and obs.upgrade_left is None and r >= 100 and self.en_min_d > 6:
            reserve = 420
        elif not obs.upgraded and obs.upgrade_left is None and r >= 130 and \
                self.my_val >= self.en_near_val + 150:
            reserve = 420
        cry -= self.train_units(obs, c, cry, reserve)
        # --- late buildings
        if obs.upgraded:
            if n_castle == 0 and cry >= 240:
                spots = obs.build_spots('castle', near=self.fwd, limit=3)
                if spots:
                    c.build('castle', spots[0])
                    cry -= 240
            if n_ws == 0 and not self.ws_ever and cry >= 115 and r >= 110:
                near = self.bwd
                for b in obs.my_buildings('barracks', done=True):
                    near = b.pos
                    break
                spots = obs.build_spots('workshop', near=near, limit=3)
                if spots:
                    c.build('workshop', spots[0])
                    cry -= 115
                    self.ws_ever = True
        if obs.pop_cap - obs.pop <= 2 and cry >= 60 and n_bar < 3:
            spots = obs.build_spots('barracks', near=(self.ws_pos or self.bwd), limit=3)
            if spots:
                c.build('barracks', spots[0])
                cry -= 60
        if n_bar < 3 and r >= 35 and cry >= 60 and obs.pop >= 14:
            spots = obs.build_spots('barracks', near=(self.ws_pos or self.bwd), limit=3)
            if spots:
                c.build('barracks', spots[0])
                cry -= 60
        if self.attack_mode and cry >= 200 and n_tower < 2 and r >= 80:
            spots = obs.build_spots('tower', near=self.fwd, limit=3)
            if spots:
                c.build('tower', spots[0])
                cry -= 110

    def train_units(self, obs, c, cry, reserve=0):
        trainers = obs.trainers(done=True)
        if not trainers:
            return 0
        counts = {}
        for u in obs.units:
            counts[u.kind] = counts.get(u.kind, 0) + 1
        for b in trainers:
            for kind, _ in b.queue:
                counts[kind] = counts.get(kind, 0) + 1
        pop = obs.pop
        cap = obs.pop_cap
        t2 = obs.upgraded
        ratios = self.rat2 if t2 else self.rat1
        spent = 0

        def deficits(total):
            out = []
            for kind, w in ratios.items():
                if not t2 and kind in ('knight', 'ballista'):
                    continue
                if kind == 'scout':
                    if counts.get('scout', 0) >= (3 if obs.round >= 280 else (2 if 40 <= obs.round < 150 else 1)):
                        continue
                    if self.en_min_d <= 10 and counts.get('scout', 0) >= 1:
                        continue
                    if self.scouts_ever >= 4:
                        continue
                if kind == 'medic' and counts.get('medic', 0) >= 2 + total // 12:
                    continue
                if kind == 'sapper':
                    if not self.attack_mode and obs.round < 100:
                        continue
                    if counts.get('sapper', 0) >= 1 + total // 8:
                        continue
                deficit = w * total - counts.get(kind, 0)
                if kind == 'scout' and counts.get('scout', 0) == 0 and total >= 1:
                    deficit += 10.0
                if kind == 'scout' and counts.get('scout', 0) == 1 and total >= 6:
                    deficit += 4.0
                if t2 and kind == 'ballista':
                    want = 6 if self.game.theme == 'bastion' else 4
                    if counts.get('ballista', 0) < want:
                        deficit += 3.0
                out.append((deficit, kind, self.ucost[kind]))
            out.sort(key=lambda x: -x[0])
            return out

        for b in trainers:
            while len(b.queue) < 2 and pop < cap:
                total = sum(counts.values()) + 1
                ds = deficits(total)
                if not ds:
                    break
                best = ds[0]
                eff_reserve = max(0, reserve - 30)
                afford = [d for d in ds if d[2] <= cry - spent - eff_reserve]
                if not afford:
                    break
                # save for the most wanted kind when it is clearly better
                if best[0] - afford[0][0] > 0.5:
                    break
                kind = afford[0][1]
                c.train(b, kind)
                spent += self.ucost[kind]
                if kind == 'scout':
                    self.scouts_ever += 1
                pop += 1
                counts[kind] = counts.get(kind, 0) + 1
        return spent

    # ---------------------------------------------------------------- units
    def should_retreat(self, u):
        maxhp = self.uhp[u.kind]
        if u.hp < maxhp * 0.35 and u.threat > 0:
            return True
        if u.threat >= u.hp * 0.7 and u.hp < maxhp * 0.7:
            return True
        if u.kind == 'ballista' and u.threat >= 40:
            return True
        return False

    def unit_orders(self, obs, c, Df, Dh, blocked, en_units, en_cells, danger, t0):
        g = self.game
        units = obs.units
        base_e = None
        for e in obs.enemies:
            if e.kind == 'base':
                base_e = e
        attackers = [u for u in units if u.kind != 'medic' and u.in_range and u.can_fire]
        assign = {}
        if en_units:
            avail = {u.id for u in attackers}
            for e in sorted(en_units, key=lambda e: (0 if e.kind == 'ballista' else 1, e.hp,
                                                     -self.ucost[e.kind])):
                if not avail:
                    break
                cands = [u for u in attackers if u.id in avail and e.id in u.in_range]
                if not cands:
                    continue
                cands.sort(key=lambda u: -g.damage(u.kind, e.kind))
                need = e.hp
                for u in cands:
                    if need <= 0:
                        break
                    assign[u.id] = e
                    avail.discard(u.id)
                    need -= g.damage(u.kind, e.kind)
        for u in attackers:
            t = assign.get(u.id)
            if t is not None:
                if u.target != t.id:
                    c.attack(u, t)
            elif base_e is not None and base_e.hp <= 400 and base_e.id in u.in_range:
                if u.target != base_e.id:
                    c.attack(u, base_e)
        for u in units:
            if u.kind == 'ballista' and u.in_range and u.can_fire:
                t = None
                if base_e is not None and base_e.id in u.in_range:
                    t = base_e
                else:
                    bs = [e for e in obs.enemies if e.building and e.id in u.in_range]
                    if bs:
                        t = min(bs, key=lambda e: e.hp)
                if t is not None and u.target != t.id:
                    c.attack(u, t)
            elif u.kind == 'sapper' and base_e is not None and base_e.id in u.in_range:
                if u.target != base_e.id:
                    c.attack(u, base_e)
        for u in units:
            if u.kind == 'knight':
                cands = [e for e in en_units if dist(u.pos, e.pos) <= 3]
                if cands:
                    t = min(cands, key=lambda e: (0 if e.kind in ('archer', 'medic', 'ballista') else 1,
                                                  e.hp))
                    if u.target != t.id:
                        c.attack(u, t)
        stay = set()
        movers = []
        for u in units:
            if u.kind == 'medic':
                continue
            if u.in_range and not self.should_retreat(u):
                stay.add(u.pos)
            else:
                movers.append(u)
        reserved = set()
        occ = stay | en_cells
        prio = {'shield': 0, 'knight': 1, 'spear': 2, 'sapper': 3, 'scout': 4, 'archer': 5, 'ballista': 6}
        movers.sort(key=lambda u: (prio.get(u.kind, 9), u.id))
        for u in movers:
            if time.perf_counter() - t0 > 0.038:
                break
            path = self.plan_move(u, obs, Df, Dh, blocked, reserved, occ, danger, en_units)
            if path:
                for p in path:
                    reserved.add(p)
                c.step(u, path)
        for u in units:
            if u.kind != 'medic':
                continue
            if time.perf_counter() - t0 > 0.042:
                break
            path = self.medic_move(u, obs, Df, blocked, reserved, occ, danger)
            if path:
                for p in path:
                    reserved.add(p)
                c.step(u, path)

    def plan_move(self, u, obs, Df, Dh, blocked, reserved, occ, danger, en_units):
        g = self.game
        kind = u.kind
        pos = u.pos
        if kind == 'scout':
            return self.scout_move(u, obs, Df, blocked, reserved, occ, danger, en_units)
        if kind == 'ballista':
            blds = [e for e in obs.enemies if e.building]
            if not blds:
                blds = [e for e in obs.last_seen if e.building]
            if en_units:
                t = min(en_units, key=lambda e: dist(pos, e.pos))
                if dist(pos, t.pos) > 6:
                    n = self._toward(pos, t.pos, blocked, reserved, occ, danger, 1)
                    if n is not None and not any(edist(n, e) <= 5 for e in blds):
                        return [n]
                return []
            if self.hold_forward and not self.attack_mode:
                return []
            d = Df.get(pos, 999)
            if d <= 4:
                return []
            n = self._pick(pos, Df, blocked, reserved, occ, danger, 1)
            if n is None:
                return []
            if any(edist(n, e) <= 5 for e in blds):
                return []
            return [n]
        bcs = g.my_base_cells
        d = Df.get(pos, 999)
        dh = Dh.get(pos, 999)
        # ---- 1) retreat if wounded & threatened
        if self.should_retreat(u):
            if dh <= 2:
                return []
            n = self._pick(pos, Dh, blocked, reserved, occ, danger, 0)
            return [n] if n else []
        # ---- 2) enemy near my base: fight on home turf (tower + spawns help)
        en_at = [e for e in en_units if min(dist(e.pos, b) for b in bcs) <= 10]
        en_ball = [e for e in en_units if min(dist(e.pos, b) for b in bcs) <= 14 and e.kind == 'ballista']
        if en_at or en_ball:
            t = min(en_units, key=lambda e: (min(dist(e.pos, b) for b in bcs), e.hp))
            n = self._toward(pos, t.pos, blocked, reserved, occ, danger, 0)
            return [n] if n else []
        # ---- 3) attacking army: full march
        if self.attack_mode:
            if d <= 1:
                return []
            n = self._pick(pos, Df, blocked, reserved, occ, danger, 0)
            if n is None:
                return []
            path = [n]
            if kind in ('knight', 'scout') and n not in g.swamps:
                n2 = self._pick(n, Df, blocked, reserved | {n}, occ, danger, 0)
                if n2 is not None:
                    path.append(n2)
            return path
        # ---- 4) hold at home (mass up); bastion holds its forward line instead
        if self.hold_forward:
            if self.fwd_rally_flow is not None:
                fr = self.fwd_rally_flow.get(pos, 999)
                if fr <= 2:
                    return []
                n = self._pick(pos, self.fwd_rally_flow, blocked, reserved, occ, danger, 0)
                return [n] if n else []
            return []
        if dh <= 2:
            return []
        n = self._pick(pos, Dh, blocked, reserved, occ, danger, 0)
        return [n] if n else []

    def scout_move(self, u, obs, Df, blocked, reserved, occ, danger, en_units):
        g = self.game
        pos = u.pos
        if u.hp < 40:
            n = self._toward(pos, g.my_base, blocked, reserved, occ, danger, 0)
            return [n] if n else []
        sites = obs.holy
        targets = []
        for s in sites:
            if s.progress >= 10:
                continue
            cells = s.cells
            if any(dist(e.pos, cc) <= 6 for cc in cells for e in en_units):
                continue
            targets.append(s)
        if targets:
            scouts = sorted([w for w in obs.units if w.kind == 'scout'], key=lambda w: w.id)
            idx = scouts.index(u) if u in scouts else 0
            targets.sort(key=lambda s: (0 if s.progress < 0 else 1,
                                        self.site_d[s.id].get(pos, 999), s.id))
            s = targets[idx % len(targets)]
            Ds = self.site_d[s.id]
            dmin = Ds.get(pos, 999)
            if dmin <= 2:
                # contested? fight if we can win, else relocate
                foes = [e for e in en_units if min(dist(e.pos, cc) for cc in s.cells) <= 3]
                if foes:
                    if len(foes) == 1 and foes[0].hp <= u.hp and u.hp >= 50:
                        return []  # stand and fight for the site
                    nxt = targets[(idx + 1) % len(targets)]
                    if nxt is not s:
                        n1 = self._pick(pos, self.site_d[nxt.id], blocked, reserved, occ, danger, 1)
                        if n1 is None:
                            return []
                        path = [n1]
                        if n1 not in g.swamps:
                            n2 = self._pick(n1, self.site_d[nxt.id],
                                            blocked, reserved | {n1}, occ, danger, 1)
                            if n2 is not None:
                                path.append(n2)
                        return path
                return []
            n1 = self._pick(pos, Ds, blocked, reserved, occ, danger, 1)
            if n1 is None:
                return []
            path = [n1]
            if n1 not in g.swamps:
                n2 = self._pick(n1, Ds, blocked, reserved | {n1}, occ, danger, 1)
                if n2 is not None:
                    path.append(n2)
            return path
        if self.attack_mode:
            n = self._pick(pos, Df, blocked, reserved, occ, danger, 1)
            return [n] if n else []
        return []

    def medic_move(self, u, obs, Df, blocked, reserved, occ, danger):
        g = self.game
        pos = u.pos
        wounded = [w for w in obs.units
                   if w.kind not in ('medic', 'ballista') and w.hp < self.uhp[w.kind]]
        if wounded:
            t = min(wounded, key=lambda w: (dist(pos, w.pos), w.id))
            if dist(pos, t.pos) <= 2:
                return []
            n = self._toward(pos, t.pos, blocked, reserved, occ, danger, 1)
            return [n] if n else []
        if self.attack_mode:
            n = self._pick(pos, Df, blocked, reserved, occ, danger, 1)
            return [n] if n else []
        return []
