from arena_sdk import *
from collections import deque
import traceback

PRE_KINDS = ('spear', 'shield', 'archer')
POST_KINDS = ('spear', 'shield', 'archer', 'knight', 'ballista')
ALL_UNITS = ('spear', 'shield', 'archer', 'knight', 'ballista', 'scout', 'medic', 'sapper')
MOVE = {'scout': 2}
RALLY_R = 5
ENGAGE_R = 8
UP_ROUND = 30
UP_ARMY = 99
UP_COST = 320
HOLY_SCOUTS = 0
ECON_ARMY = 6
EXP_ARMY = 10
EXP_MAX = 4
ATK_ARMY = 12
ATK_RATIO = 1.3
RETREAT_RATIO = 0.7
BARRACKS_INC = 14
SHARP = 2.0
RALLY_HOLY = 1
GUARD = 1
MEDIC_DIV = 8
DEF_BASE = 1
BASE_THREAT = 8
LOCAL_K = 0
BAR_NEAR_C = 0


class Bot:
    def setup(self, game):
        self.game = game
        self.passable = {c for c in game.cells if game.walkable(c)}
        self.nb = {c: [n for n in neighbors(c) if n in self.passable] for c in self.passable}
        self.my_cells = list(game.my_base_cells)
        self.en_cells = list(game.enemy_base_cells)
        self.mode = 'defend'
        self.key = None
        self.bcells = set(self.en_cells)
        self.blocked = set()
        self.hf = {}
        self.guard = {}
        home = self.bfs(self.my_cells, set())
        self.field_e0 = self.bfs(self.en_cells, set())
        ring = [c for c, d in home.items() if d == RALLY_R and c in self.field_e0]
        self.rally = min(ring, key=lambda c: (self.field_e0[c], c)) if ring else game.my_base
        self.rally_b = self.rally
        self.rally_c = self.rally
        if RALLY_HOLY:
            sites = [s[0] for s in game.holy_sites if s[0] in self.field_e0 and s[0] in home]
            if sites:
                self.rally_c = min(sites, key=lambda s: (home[s] + self.field_e0[s], s))
        self.static_b = self.bfs([self.rally_b], set())
        self.static_c = self.bfs([self.rally_c], set())
        self.field_e = self.field_e0
        self.field_rb = self.static_b
        self.field_rc = self.static_c

    def bfs(self, sources, blocked):
        d = {}
        q = deque()
        for s in sources:
            if s not in d:
                d[s] = 0
                q.append(s)
        nb = self.nb
        while q:
            c = q.popleft()
            k = d[c] + 1
            for n in nb.get(c, ()):
                if n not in d and n not in blocked:
                    d[n] = k
                    q.append(n)
        return d

    def safe(self, fn, *args):
        try:
            return fn(*args)
        except Exception:
            traceback.print_exc()
            return None

    def act(self, obs):
        c = Commands()
        self.safe(self.update_fields, obs)
        res = self.safe(self.economy, obs, c)
        if res is None:
            res = (obs.crystal, 0)
        budget, reserve = res
        self.safe(self.train, obs, c, budget, reserve)
        self.safe(self.command_army, obs, c)
        if obs.round % 25 == 0:
            c.think(f'r{obs.round} mode={self.mode} cr={obs.crystal} inc={obs.income} pop={obs.pop}/{obs.pop_cap}')
        return c

    def update_fields(self, obs):
        bc = set(self.en_cells)
        for b in obs.buildings:
            bc.update(b.cells)
        for e in obs.enemies:
            if e.building:
                bc.update(e.cells)
        for e in obs.last_seen:
            if e.building:
                bc.update(e.cells)
        self.bcells = bc
        key = frozenset(bc)
        if key != self.key:
            self.key = key
            self.blocked = bc - set(self.en_cells)
            self.field_e = self.bfs(self.en_cells, self.blocked)
            self.field_rb = self.bfs([self.rally_b], self.blocked)
            self.field_rc = self.bfs([self.rally_c], self.blocked)
            self.hf = {}

    def hfield(self, si, cell):
        if si not in self.hf:
            self.hf[si] = self.bfs([cell], self.blocked)
        return self.hf[si]

    def economy(self, obs, c):
        real = obs.crystal
        obs.crystal = 10 ** 6
        try:
            return self.economy_inner(obs, c, real)
        finally:
            obs.crystal = real

    def economy_inner(self, obs, c, real):
        g = self.game
        budget, reserve = real, 0
        n_col = sum(1 for b in obs.buildings if b.kind == 'collector')
        n_bar = sum(1 for b in obs.buildings if b.kind == 'barracks')
        n_bea = sum(1 for b in obs.buildings if b.kind == 'beacon')
        pend_bea = any(b.kind == 'beacon' and b.build_left > 0 for b in obs.buildings)
        n_army = sum(1 for u in obs.units if u.kind != 'medic')
        econ_ok = n_army >= ECON_ARMY or obs.round < 30
        if n_col < 8:
            used_ore, used_cell = set(), set()
            spots = sorted(obs.collector_spots(), key=lambda s: (dist(s[1].pos, g.my_base), s[0]))
            for cell, ore in spots:
                if len(used_ore) >= 2 or ore.id in used_ore or cell in used_cell:
                    continue
                if budget < 65:
                    if econ_ok:
                        reserve = max(reserve, 65)
                    break
                c.build('collector', cell, ore=ore)
                used_ore.add(ore.id)
                used_cell.add(cell)
                n_col += 1
                budget -= 65
                if n_col >= 8:
                    break
        target = 2 if obs.income < BARRACKS_INC else (3 if obs.income < 20 else 4)
        if obs.round >= 100:
            target += 1
        if n_bar < target and budget >= 60:
            near = self.rally_c if BAR_NEAR_C else g.my_base
            spots = obs.build_spots('barracks', near=near, limit=1)
            if spots:
                c.build('barracks', spots[0])
                budget -= 60
        if obs.round >= 20 and not pend_bea and n_bea < EXP_MAX and n_army >= EXP_ARMY:
            spot = self.expand_spot(obs)
            if spot is not None:
                if budget >= 55:
                    c.build('beacon', spot)
                    budget -= 55
                elif econ_ok:
                    reserve = max(reserve, 55)
        if not obs.upgraded and obs.upgrade_left is None and obs.round >= UP_ROUND:
            if budget >= UP_COST:
                c.upgrade()
                budget -= UP_COST
            elif n_army >= UP_ARMY:
                reserve = max(reserve, UP_COST)
        return budget, reserve

    def expand_spot(self, obs):
        g = self.game
        cands = [o for o in obs.ores
                 if o.collector_owner is None and (o.left is None or o.left > 0)
                 and dist(o.pos, g.enemy_base) > 9 and dist(o.pos, g.my_base) >= 6
                 and not any(b.kind == 'collector' and dist(b.pos, o.pos) == 1 for b in obs.buildings)]
        cands.sort(key=lambda o: dist(o.pos, g.my_base))
        for o in cands[:3]:
            if any(obs.can_build('collector', n)[0] for n in neighbors(o.pos)):
                continue
            spots = obs.build_spots('beacon', near=o.pos, limit=1)
            if spots:
                return spots[0]
        return None

    def train(self, obs, c, budget, reserve):
        g = self.game
        cnt = {}
        for u in obs.units:
            cnt[u.kind] = cnt.get(u.kind, 0) + 1
        for b in obs.buildings:
            for kind, _ in (getattr(b, 'queue', None) or []):
                cnt[kind] = cnt.get(kind, 0) + 1
        pop = obs.pop
        for b in obs.trainers(done=True):
            if len(b.queue) >= 2:
                continue
            if pop + 1 > obs.pop_cap:
                break
            kind = self.choose(obs, cnt)
            cost = g.UNITS[kind]['cost']
            if budget - cost < reserve:
                break
            ok, _ = obs.can_train(b, kind)
            if not ok:
                continue
            c.train(b, kind)
            budget -= cost
            pop += 1
            cnt[kind] = cnt.get(kind, 0) + 1

    def choose(self, obs, cnt):
        g = self.game
        n_all = sum(cnt.values())
        unowned = sum(1 for h in obs.holy if h.holder != obs.me)
        if cnt.get('scout', 0) < min(unowned, HOLY_SCOUTS) and 8 <= obs.round < 100:
            return 'scout'
        if n_all >= 8 and cnt.get('medic', 0) < n_all // MEDIC_DIV:
            return 'medic'
        ec = {}
        for e in obs.enemy_units():
            ec[e.kind] = ec.get(e.kind, 0) + 1
        kinds = POST_KINDS if obs.upgraded else PRE_KINDS
        val = {}
        for k in kinds:
            ev = vv = 0.0
            for ek in ALL_UNITS:
                n = ec.get(ek, 0) + 1.0
                ev += n * g.damage(k, ek) / g.UNITS[ek]['hp']
                vv += n * g.damage(ek, k) / g.UNITS[k]['hp']
            val[k] = (ev + 0.1) / (vv + 1.0) / g.UNITS[k]['cost']
        mean = sum(val.values()) / len(val)
        return min(kinds, key=lambda k: ((cnt.get(k, 0) + 1) / (0.05 + val[k] / mean) ** SHARP, g.UNITS[k]['cost']))

    def power(self, kind, hp):
        u = self.game.UNITS[kind]
        return u['cost'] * hp / u['hp']

    def advance(self, c, movers, field, static, goal, occupied):
        todo = []
        for u in movers:
            f = field if u.pos in field else static
            if u.pos in f:
                todo.append((f[u.pos], u, f))
        todo.sort(key=lambda t: t[0])
        for _, u, f in todo:
            pos = u.pos
            path = []
            for _ in range(MOVE.get(u.kind, 1)):
                dc = f[pos]
                best = None
                for n in self.nb.get(pos, ()):
                    dn = f.get(n)
                    if dn is None or dn >= dc or n in occupied:
                        continue
                    k = (dn, dist(n, goal))
                    if best is None or k < best[0]:
                        best = (k, n)
                if best is None:
                    break
                pos = best[1]
                path.append(pos)
            if path:
                c.step(u, path)
                occupied.discard(u.pos)
                occupied.add(path[-1])

    def local_ok(self, combat, en, target):
        if LOCAL_K <= 0:
            return True
        ours = sum(1 for v in combat if dist(v.pos, target.pos) <= 5)
        theirs = sum(1 for e in en if dist(e.pos, target.pos) <= 5)
        return ours >= LOCAL_K * theirs

    def greedy(self, c, u, tgt, occupied):
        d0 = dist(u.pos, tgt)
        best = None
        for n in self.nb.get(u.pos, ()):
            if n in occupied:
                continue
            dn = dist(n, tgt)
            if dn < d0 and (best is None or dn < best[0]):
                best = (dn, n)
        if best is None:
            return False
        c.step(u, [best[1]])
        occupied.discard(u.pos)
        occupied.add(best[1])
        return True

    def assign_guards(self, obs, combat):
        self.guard = {uid: si for uid, si in self.guard.items()
                      if any(u.id == uid for u in combat) and obs.holy[si].holder != obs.me}
        if not GUARD:
            self.guard = {}
            return
        assigned = set(self.guard.values())
        en = obs.enemy_units()
        for i, h in enumerate(obs.holy):
            if i in assigned or h.holder == obs.me:
                continue
            cell = h.cells[0]
            if sum(1 for e in en if dist(e.pos, cell) <= 4) >= 3:
                continue
            free = [u for u in combat if u.id not in self.guard and u.kind != 'medic']
            if not free:
                break
            u = min(free, key=lambda u: (u.kind != 'scout', dist(u.pos, cell)))
            self.guard[u.id] = i
            assigned.add(i)

    def command_army(self, obs, c):
        g = self.game
        combat = [u for u in obs.units if u.kind != 'medic']
        en = obs.enemy_units()
        my_pow = sum(self.power(u.kind, u.hp) for u in combat)
        en_pow = sum(self.power(e.kind, e.hp) for e in en)
        if self.mode == 'defend':
            if len(combat) >= ATK_ARMY and my_pow >= ATK_RATIO * en_pow:
                self.mode = 'attack'
        elif my_pow < RETREAT_RATIO * en_pow:
            self.mode = 'defend'
        if self.mode == 'attack':
            field, static, goal = self.field_e, self.field_e0, g.enemy_base
        elif DEF_BASE and any(dist(e.pos, g.my_base) <= BASE_THREAT for e in en):
            field, static, goal = self.field_rb, self.static_b, self.rally_b
        else:
            field, static, goal = self.field_rc, self.static_c, self.rally_c
        occupied = set(self.bcells) | {e.pos for e in en} | {u.pos for u in obs.units}
        self.assign_guards(obs, combat)
        by_site = {}
        for u in combat:
            si = self.guard.get(u.id)
            if si is None or u.in_range:
                continue
            cell = obs.holy[si].cells[0]
            if dist(u.pos, cell) <= 1:
                continue
            by_site.setdefault(si, []).append(u)
        for si, us in by_site.items():
            cell = obs.holy[si].cells[0]
            f = self.hfield(si, cell)
            self.advance(c, us, f, f, cell, occupied)
        movers = []
        for u in sorted(combat, key=lambda u: min((dist(u.pos, e.pos) for e in en), default=99)):
            if u.in_range or u.id in self.guard:
                continue
            near = min(en, key=lambda e: dist(u.pos, e.pos), default=None)
            if near is not None and dist(u.pos, near.pos) <= ENGAGE_R and self.local_ok(combat, en, near) \
                    and self.greedy(c, u, near.pos, occupied):
                continue
            movers.append(u)
        for m in obs.units:
            if m.kind != 'medic':
                continue
            hurt = any(v.hp < g.UNITS[v.kind]['hp'] and dist(v.pos, m.pos) <= 2 for v in combat)
            near = min((dist(v.pos, m.pos) for v in combat), default=99)
            if not hurt and near > 2:
                movers.append(m)
        self.advance(c, movers, field, static, goal, occupied)
