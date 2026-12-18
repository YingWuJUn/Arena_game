"""Game state and round resolution (plan v0.2, D41-D70).

Round order (D56): commands -> attack -> move (2 sub-steps) -> knight charge -> healing -> production/income -> win check.
The engine does no pathfinding (D75): bots move units one cell at a time with `step`.
Everything is integer and deterministic. Ties are broken in a mirror-symmetric way so that a bot playing
itself on a point-symmetric map gets a mirror-symmetric game.
"""
from collections import defaultdict
from . import rules as R
from .hexgrid import DIRS, dist, behind

DIRS_P = (DIRS, tuple((-a, -b) for a, b in DIRS))
UNIT_KINDS = tuple(R.UNITS)
BUILD_KINDS = tuple(k for k in R.BUILDINGS if k != 'base')


class Unit:
    __slots__ = ('id', 'owner', 'kind', 'pos', 'hp', 'order', 'last_fire', 'moved_round', 'born')

    def __init__(self, id, owner, kind, pos, born):
        self.id, self.owner, self.kind, self.pos = id, owner, kind, pos
        self.hp = R.UNITS[kind]['hp']
        self.order = None          # dict or None (= idle / hold)
        self.last_fire = -99
        self.moved_round = -99
        self.born = born


class Building:
    __slots__ = ('id', 'owner', 'kind', 'pos', 'hp', 'build_left', 'queue', 'ore', 'cells')

    def __init__(self, id, owner, kind, pos, cells=None):
        self.id, self.owner, self.kind, self.pos = id, owner, kind, pos
        self.cells = tuple(cells or R.footprint(kind, pos))
        self.hp = R.BUILDINGS[kind]['hp']
        self.build_left = R.BUILDINGS[kind]['build']
        self.queue = []            # barracks: [[kind, rounds_left], ...]
        self.ore = None            # collector: ore index


class Player:
    __slots__ = ('crystal', 'upgraded', 'upgrade_left', 'last_seen', 'stats', 'results', 'thought', 'income')

    def __init__(self):
        self.crystal = R.START_CRYSTAL
        self.upgraded = False
        self.upgrade_left = None
        self.last_seen = {}        # enemy id -> dict(kind, pos, hp, round, building)
        self.stats = defaultdict(int)
        self.results = []
        self.thought = ''
        self.income = 0


class Game:
    def __init__(self, gmap):
        self.map = gmap
        g = self.g = gmap.grid
        self.t = 0
        self.next_id = 1
        self.units = {}
        self.buildings = {}
        self.players = [Player(), Player()]
        self.ore_left = [R.ORE_AMOUNT] * len(gmap.ores)
        self.ore_index = {c: i for i, c in enumerate(gmap.ores)}
        self.ore_collector = [None] * len(gmap.ores)
        self.holy_cells = {c: i for i, s in enumerate(gmap.holy) for c in s}
        self.holy_owner = [None] * len(gmap.holy)
        self.holy_prog = [0] * len(gmap.holy)   # D81: +HOLY_CAPTURE = player 0's, -HOLY_CAPTURE = player 1's
        self.nb = {c: [n for n in ((c[0] + a, c[1] + b) for a, b in DIRS) if n in g.cellset] for c in g.cells}
        self.static_block = {c for c in g.cells if gmap.terrain[c] == '#'} | set(gmap.ores)
        self.swamp = {c for c in g.cells if gmap.terrain[c] == '~'}
        self.bpos = {}             # cell -> building id
        self.upos = {}             # cell -> unit id
        self.block_ver = 0
        self.range_cache = {}
        self.winner = None         # 0 / 1 / -1 draw
        self.end_reason = None
        self.events = []
        self.base_id = [None, None]
        for p in (0, 1):
            b = self._add_building(p, 'base', gmap.bases[p], gmap.base_cells(p))
            b.build_left = 0
            self.base_id[p] = b.id
        if gmap.opening:
            from .scenarios import deploy
            deploy(self)
        self.vision = [set(), set()]
        self._steps = {}          # this round's step commands: unit id -> [cell, (cell)]
        self._update_vision()

    # ------------------------------------------------------------------ helpers
    def _new_id(self):
        i = self.next_id
        self.next_id += 1
        return i

    def _add_building(self, p, kind, pos, cells=None):
        b = Building(self._new_id(), p, kind, pos, cells)
        self.buildings[b.id] = b
        for c in b.cells:
            self.bpos[c] = b.id
        self.block_ver += 1
        return b

    def _add_unit(self, p, kind, pos):
        u = Unit(self._new_id(), p, kind, pos, self.t)
        self.units[u.id] = u
        self.upos[pos] = u.id
        return u

    def entity(self, eid):
        return self.units.get(eid) or self.buildings.get(eid)

    @staticmethod
    def edist(c, e):
        """hex distance from cell c to an entity (nearest cell of a multi-cell building)"""
        if isinstance(e, Building) and len(e.cells) > 1:
            return min(dist(c, x) for x in e.cells)
        return dist(c, e.pos)

    @staticmethod
    def ecells(e):
        return e.cells if isinstance(e, Building) else (e.pos,)

    def in_range(self, c, r):
        k = (c, r)
        v = self.range_cache.get(k)
        if v is None:
            v = self.range_cache[k] = self.g.in_range(c, r)
        return v

    def passable(self, c):
        return c not in self.static_block and c not in self.bpos

    def norm(self, p, c):
        return c if p == 0 else self.g.mirror(c)

    def pop(self, p):
        n = sum(1 for u in self.units.values() if u.owner == p)
        n += sum(len(b.queue) for b in self.buildings.values() if b.owner == p and b.kind in R.TRAINERS)
        return n

    def pop_cap(self, p):
        nb = sum(1 for b in self.buildings.values() if b.owner == p and b.kind in R.TRAINERS and b.build_left == 0)
        return min(R.POP_MAX, R.POP_BASE + R.POP_PER_BARRACKS * nb)

    @staticmethod
    def queue_view(b):
        # Work is stored at barracks speed. Show turns charged to each order.
        speed = R.BUILDINGS[b.kind].get('train_speed', 1)
        pending = 0
        out = []
        for kind, left in b.queue:
            before = (pending + speed - 1) // speed
            pending += left
            out.append([kind, (pending + speed - 1) // speed - before])
        return out

    def workshop_for(self, barracks):
        cfg = R.BUILDINGS['workshop']
        return next((b for b in self.buildings.values() if b.kind == 'workshop'
                     and b.owner == barracks.owner and not b.build_left
                     and min(self.edist(c, barracks) for c in b.cells) <= cfg['radius']), None)

    def visible(self, p, e):
        return e.owner == p or any(c in self.vision[p] for c in self.ecells(e))

    def _update_vision(self):
        for p in (0, 1):
            v = set()
            for u in self.units.values():
                if u.owner == p:
                    v.update(self.in_range(u.pos, R.UNITS[u.kind]['vision']))
            for b in self.buildings.values():
                if b.owner == p:
                    if b.kind in ('beacon', 'castle') and b.build_left:
                        continue
                    for c in b.cells:
                        v.update(self.in_range(c, R.BUILDINGS[b.kind]['vision']))
            self.vision[p] = v

    def _update_last_seen(self):
        for p in (0, 1):
            ls = self.players[p].last_seen
            vis = self.vision[p]
            for e in list(self.units.values()) + list(self.buildings.values()):
                if e.owner != p and any(c in vis for c in self.ecells(e)):
                    ls[e.id] = dict(kind=e.kind, pos=e.pos, hp=e.hp, round=self.t, building=e.id in self.buildings)
            for eid in list(ls):
                rec = ls[eid]
                e = self.entity(eid)
                if e is None:
                    if any(c in vis for c in R.footprint(rec['kind'], rec['pos'])):
                        del ls[eid]          # seen destroyed / gone
                elif rec['pos'] in vis and e.pos != rec['pos']:
                    del ls[eid]              # moved out of the remembered spot

    # ------------------------------------------------------------------ commands
    def build_check(self, p, kind, cell, extra=()):
        """returns reason string or None. extra holds (kind, center) pairs placed earlier this round."""
        g = self.g
        if kind not in BUILD_KINDS:
            return 'bad_kind'
        if R.BUILDINGS[kind].get('tier2') and not self.players[p].upgraded:
            return 'needs_upgrade'
        cells = R.footprint(kind, cell)
        for c in cells:
            if c not in g.cellset:
                return 'outside_map'
            if self.map.terrain[c] == '#':
                return 'obstacle'
            if self.map.terrain[c] == '~':
                return 'swamp'
            if c in self.ore_index:
                return 'ore_cell'
            if c in self.holy_cells:
                return 'holy_site'
        # only finished buildings extend the build area (D78); same-round placements do not
        own = [b for b in self.buildings.values() if b.owner == p and b.build_left == 0]
        if not any(self.edist(cell, b) <= R.BUILD_RADIUS for b in own):
            return 'too_far_from_own_buildings'
        if R.BUILDINGS[kind]['cost'] > self.players[p].crystal:
            return 'not_enough_crystal'
        if any(c in self.bpos for c in cells):
            return 'cell_has_building'
        if any(c in self.upos for c in cells):
            return 'cell_has_unit'
        # Hex disks have edge distance = center distance minus the two radii.
        radius = R.BUILDINGS[kind].get('footprint_radius', 0)
        for b in self.buildings.values():
            gap = self.edist(cell, b) - radius
            if b.owner != p and gap <= R.ENEMY_BUILDING_EXCLUSION:
                return 'too_close_to_enemy_building'
            if gap <= 1 and (radius or len(b.cells) > 1):
                return 'building_clearance'
        for k, center in extra:
            radii = radius + R.BUILDINGS[k].get('footprint_radius', 0)
            gap = dist(cell, center) - radii
            if gap <= 0:
                return 'cell_has_building'
            if radii and gap == 1:
                return 'building_clearance'
        return None

    def _free_ore_near(self, cell, want=None):
        cands = [self.ore_index[n] for n in self.nb[cell] if n in self.ore_index]
        cands = [i for i in cands if self.ore_collector[i] is None and self.ore_left[i] > 0]
        if want is not None:
            return want if want in cands else None
        return min(cands) if cands else None

    def apply_commands(self, p, cmds):
        pl = self.players[p]
        res = []
        tentative = []   # (kind, cell, ore)
        thought = ''
        if not isinstance(cmds, list):
            cmds = []
        for c in cmds[:400]:
            r = self._apply_one(p, c, tentative)
            if r is not None:
                if r == '__thought__':
                    thought = str(c.get('text', ''))[:200]
                    continue
                res.append(r)
        pl.thought = thought
        return res, tentative

    def _apply_one(self, p, c, tentative):
        pl = self.players[p]
        if not isinstance(c, dict):
            return dict(cmd=c, ok=False, reason='not_a_dict')
        op = c.get('op')
        if op == 'think':
            return '__thought__'

        def fail(reason):
            return dict(cmd=c, ok=False, reason=reason)

        def ok():
            return dict(cmd=c, ok=True)

        try:
            if op in ('move', 'attack_move'):
                return fail('removed_use_step')
            if op in ('step', 'attack', 'hold'):
                u = self.units.get(c.get('id'))
                if u is None or u.owner != p:
                    return fail('no_such_own_unit')
                if op == 'hold':
                    u.order = None
                    self._steps.pop(u.id, None)
                    return ok()
                if op == 'step':
                    to = c.get('to')
                    if to and not isinstance(to[0], (list, tuple)):
                        to = [to]
                    path = [tuple(x) for x in (to or [])]
                    if not path or any(len(x) != 2 for x in path):
                        return fail('malformed')
                    if len(path) > R.UNITS[u.kind]['move']:
                        return fail('too_many_cells')
                    prev = u.pos
                    for cell in path:
                        if dist(prev, cell) != 1:
                            return fail('not_adjacent')
                        if cell not in self.g.cellset:
                            return fail('outside_map')
                        if cell in self.static_block:
                            return fail('obstacle_or_ore')
                        if cell in self.bpos:
                            return fail('building')
                        prev = cell
                    self._steps[u.id] = path
                    return ok()
                if u.kind == 'medic':
                    return fail('non_combatant')
                tid = c.get('target')
                e = self.entity(tid)
                if e is None or e.owner == p:
                    return fail('no_such_enemy')
                if not self.visible(p, e) and tid not in pl.last_seen:
                    return fail('target_unknown')
                u.order = dict(op='attack', target=tid)
                return ok()
            if op == 'train':
                b = self.buildings.get(c.get('building'))
                kind = c.get('kind')
                if b is None or b.owner != p or b.kind not in R.TRAINERS:
                    return fail('no_such_own_barracks')
                if b.build_left > 0:
                    return fail('barracks_under_construction')
                if kind not in R.UNITS:
                    return fail('bad_kind')
                if R.UNITS[kind]['tier2'] and not pl.upgraded:
                    return fail('needs_upgrade')
                if len(b.queue) >= R.QUEUE_MAX:
                    return fail('queue_full')
                if self.pop(p) + 1 > self.pop_cap(p):
                    return fail('population_cap')
                cost = R.UNITS[kind]['cost']
                if pl.crystal < cost:
                    return fail('not_enough_crystal')
                pl.crystal -= cost
                duration = R.UNITS[kind]['train']
                if self.workshop_for(b):
                    cfg = R.BUILDINGS['workshop']
                    duration = min(duration, max(cfg['min_train'], duration - cfg['train_bonus']))
                b.queue.append([kind, duration])
                return ok()
            if op == 'upgrade':
                if pl.upgraded or pl.upgrade_left is not None:
                    return fail('already_upgraded_or_upgrading')
                if pl.crystal < R.UPGRADE_COST:
                    return fail('not_enough_crystal')
                pl.crystal -= R.UPGRADE_COST
                pl.upgrade_left = R.UPGRADE_ROUNDS
                return ok()
            if op == 'build':
                kind = c.get('kind')
                cell = tuple(c.get('at'))
                if len(cell) != 2:
                    return fail('outside_map')
                extra = [x[:2] for x in tentative]
                why = self.build_check(p, kind, cell, extra)
                if why:
                    return fail(why)
                ore = None
                if kind == 'collector':
                    ore = self._free_ore_near(cell, c.get('ore'))
                    if ore is None or any(x[2] == ore for x in tentative):
                        return fail('no_free_ore_adjacent')
                pl.crystal -= R.BUILDINGS[kind]['cost']
                tentative.append((kind, cell, ore, c))
                return ok()
            if op == 'cancel_train':
                b = self.buildings.get(c.get('building'))
                if b is None or b.owner != p or b.kind not in R.TRAINERS or not b.queue:
                    return fail('nothing_to_cancel')
                kind, left = b.queue.pop()
                pl.crystal += R.UNITS[kind]['cost']
                return ok()
            return fail('unknown_op')
        except (TypeError, ValueError, KeyError):
            return fail('malformed')

    def _commit_builds(self, tent):
        """tent[p] = list of tentative placements; cross-player conflicts cancel both (refund)."""
        bad = [set(), set()]
        for i, a in enumerate(tent[0]):
            for j, b in enumerate(tent[1]):
                if any(dist(c, d) <= R.ENEMY_BUILDING_EXCLUSION
                       for c in R.footprint(*a[:2]) for d in R.footprint(*b[:2])):
                    bad[0].add(i)
                    bad[1].add(j)
        for p in (0, 1):
            for i, (kind, cell, ore, cmd) in enumerate(tent[p]):
                if i in bad[p]:
                    self.players[p].crystal += R.BUILDINGS[kind]['cost']
                    for r in self.players[p].results:
                        if r['cmd'] is cmd:
                            r['ok'] = False
                            r['reason'] = 'conflict_with_enemy_placement'
                    continue
                b = self._add_building(p, kind, cell)
                if kind == 'collector':
                    b.ore = ore
                    self.ore_collector[ore] = b.id
                self.events.append(['build', b.id, p, kind, list(cell)])
                self.players[p].stats['buildings'] += 1
                self.players[p].stats['built_' + kind] += 1

    # ------------------------------------------------------------------ combat
    def unit_range(self, u):
        return R.UNITS[u.kind]['range']

    def can_fire(self, u):
        if u.kind == 'medic':
            return False
        if u.kind != 'ballista':
            return True
        return self.t - u.last_fire >= R.BALLISTA_COOLDOWN and u.moved_round < self.t - R.BALLISTA_SETUP

    def enemies_in_range(self, p, pos, rng):
        out = []
        seen = set()
        for c in self.in_range(pos, rng):
            eid = self.upos.get(c) or self.bpos.get(c)
            if eid is not None and eid not in seen:
                seen.add(eid)
                e = self.entity(eid)
                if e.owner != p and self.visible(p, e):
                    out.append(e)
        return out

    def _pick_lowest(self, p, pos, cands):
        return min(cands, key=lambda e: (e.hp, self.edist(pos, e), self.norm(p, e.pos)))

    def _attack_intent(self, u):
        """target entity to attack this round, 'stay' (cannot fire), or None (walking or nothing in range)."""
        if u.kind == 'medic' or u.id in self._steps:
            return None
        rng = self.unit_range(u)
        o = u.order
        if o is not None:
            e = self.entity(o['target'])
            if e is None:
                u.order = None
            elif self.visible(u.owner, e) and self.edist(u.pos, e) <= rng:
                return e if self.can_fire(u) else 'stay'
        cands = self.enemies_in_range(u.owner, u.pos, rng)
        if cands:
            return self._pick_lowest(u.owner, u.pos, cands) if self.can_fire(u) else 'stay'
        return None

    def _deal(self, att_kind, att, e, dmg_acc, events, splash_from=None):
        dmg = R.damage(att_kind, e.kind)
        dmg_acc[e.id] += dmg
        events.append(['hit', att.id, e.id, dmg])
        self.players[att.owner].stats['damage'] += dmg
        if att_kind == 'ballista' and splash_from is not None:
            # D82: enemy units on the 6 cells around the hit cell take BALLISTA_SPLASH_PCT (buildings never)
            hit = min(self.ecells(e), key=lambda c: (dist(splash_from, c), self.norm(att.owner, c)))
            for n in self.nb[hit]:
                sid = self.upos.get(n)
                if sid is None or sid == e.id:
                    continue
                s = self.units[sid]
                if s.owner != att.owner:
                    sd = R.splash(s.kind)
                    dmg_acc[s.id] += sd
                    events.append(['splash', att.id, s.id, sd])
                    self.players[att.owner].stats['damage'] += sd

    def _apply_damage(self, dmg_acc):
        for eid, d in sorted(dmg_acc.items()):
            e = self.entity(eid)
            if e is not None:
                e.hp -= d
        dead = [e for e in list(self.units.values()) + list(self.buildings.values()) if e.hp <= 0]
        for e in dead:
            self._remove(e)

    def _remove(self, e):
        self.events.append(['die', e.id])
        self.players[1 - e.owner].stats['kills'] += 1
        if e.id in self.units:
            del self.units[e.id]
            if self.upos.get(e.pos) == e.id:
                del self.upos[e.pos]
        else:
            del self.buildings[e.id]
            for c in e.cells:
                del self.bpos[c]
            self.block_ver += 1
            if e.kind == 'collector' and e.ore is not None:
                self.ore_collector[e.ore] = None
            if e.kind in R.TRAINERS:   # queued units are lost; no refund
                e.queue = []

    def _attack_phase(self):
        acc = defaultdict(int)
        ev = []
        self._intent = {}
        for u in self.units.values():
            a = self._attack_intent(u)
            self._intent[u.id] = a
            if isinstance(a, (Unit, Building)):
                self._deal(u.kind, u, a, acc, ev, splash_from=u.pos)
                if u.kind == 'ballista':
                    u.last_fire = self.t
        for b in self.buildings.values():
            if b.kind in R.DEFENSES and b.build_left == 0 and R.BUILDINGS[b.kind].get('atk'):
                rng = R.BUILDINGS[b.kind]['range']
                cands, seen = [], set()
                for c in b.cells:
                    for e in self.enemies_in_range(b.owner, c, rng):
                        if e.id in self.units and e.id not in seen:
                            seen.add(e.id)
                            cands.append(e)
                for _ in range(min(len(cands), R.BUILDINGS[b.kind].get('targets', 1))):
                    target = self._pick_lowest(b.owner, b.pos, cands)
                    self._deal(b.kind, b, target, acc, ev)
                    cands.remove(target)
                    if b.kind == 'castle':
                        self.players[b.owner].stats['castle_hits'] += 1
        self.events += ev
        self._apply_damage(acc)

    # ------------------------------------------------------------------ movement
    def _resolve_moves(self, props):
        """props: uid -> target cell. returns set of uids that succeed."""
        # Build orders commit after step validation, before movement.
        active = {uid:tgt for uid,tgt in props.items() if tgt not in self.bpos}
        while True:
            changed = True
            while changed:
                changed = False
                claims = defaultdict(list)
                for uid, tgt in active.items():
                    claims[tgt].append(uid)
                drop = set()
                for uid, tgt in active.items():
                    if len(claims[tgt]) > 1:
                        drop.add(uid)
                        continue
                    occ = self.upos.get(tgt)
                    if occ is not None and occ not in active:
                        drop.add(uid)
                for uid in drop:
                    del active[uid]
                if drop:
                    changed = True
            # cycles
            drop = set()
            seen = set()
            for start in active:
                if start in seen:
                    continue
                path = []
                idx = {}
                cur = start
                while cur is not None and cur in active and cur not in seen and cur not in idx:
                    idx[cur] = len(path)
                    path.append(cur)
                    cur = self.upos.get(active[cur])
                if cur is not None and cur in idx:
                    cyc = path[idx[cur]:]
                    owners = {self.units[x].owner for x in cyc}
                    if len(owners) > 1:
                        drop.update(cyc)
                seen.update(path)
            if not drop:
                return set(active)
            for uid in drop:
                del active[uid]

    def _move_phase(self):
        """execute the bots' step commands. Knights and scouts resolve their 2 cells as 2 sub-steps (D45)."""
        moved, stopped = set(), set()
        for sub in (1, 2):
            props = {}
            for uid, path in self._steps.items():
                u = self.units.get(uid)
                if u is None or len(path) < sub:
                    continue
                if sub == 2 and (uid in stopped or uid not in moved):
                    continue
                props[uid] = path[sub - 1]
            ok = self._resolve_moves(props)
            for uid in ok:
                del self.upos[self.units[uid].pos]
            for uid in ok:
                u = self.units[uid]
                u.pos = props[uid]
                self.upos[u.pos] = uid
                u.moved_round = self.t
                moved.add(uid)
                if u.pos in self.swamp:
                    stopped.add(uid)
            for uid in props:
                if uid not in ok:
                    stopped.add(uid)
                    u = self.units[uid]
                    self.players[u.owner].results.append(
                        dict(cmd=dict(op='step', id=uid, to=[list(props[uid])]), ok=False,
                             reason='blocked' if sub == 1 else 'blocked_second_cell'))
            for uid in props:
                if uid in ok and self.units[uid].pos in self.swamp and len(self._steps[uid]) > sub:
                    u = self.units[uid]
                    self.players[u.owner].results.append(
                        dict(cmd=dict(op='step', id=uid), ok=False, reason='stopped_by_swamp'))
            if ok:
                self.events.append(['move', sub, sorted([uid, list(props[uid])] for uid in ok)])
        self._moved = moved

    def _charge_target(self, u):
        """knight that moved this round: its attack target if adjacent, else the weakest adjacent enemy."""
        o = u.order
        if o is not None:
            e = self.entity(o['target'])
            if e is not None and self.edist(u.pos, e) <= 1:
                return e
        ids = []
        for n in self.nb[u.pos]:
            eid = self.upos.get(n) or self.bpos.get(n)
            if eid is not None and eid not in ids:
                ids.append(eid)
        cands = [self.entity(eid) for eid in ids]
        cands = [e for e in cands if e.owner != u.owner]
        return self._pick_lowest(u.owner, u.pos, cands) if cands else None

    def _charge_phase(self):
        acc = defaultdict(int)
        ev = []
        for uid in sorted(self._moved):
            u = self.units.get(uid)
            if u is None or u.kind != 'knight':
                continue
            e = self._charge_target(u)
            if e is not None:
                dmg = R.damage('knight', e.kind)
                acc[e.id] += dmg
                ev.append(['charge', u.id, e.id, dmg])
                self.players[u.owner].stats['damage'] += dmg
        self.events += ev
        self._apply_damage(acc)

    # ------------------------------------------------------------------ economy
    def _heal_phase(self):
        # Reserve each target once per round in a mirror-stable order.
        cfg = R.UNITS['medic']
        reserved = set()
        medics = (u for u in self.units.values() if u.kind == 'medic' and u.id not in self._steps)
        for m in sorted(medics, key=lambda u: (u.owner, self.norm(u.owner, u.pos))):
            candidates = []
            for cell in self.in_range(m.pos, cfg['heal_radius']):
                u = self.units.get(self.upos.get(cell))
                if not u or u.owner != m.owner or u.id in reserved or u.kind in ('medic', 'ballista'):
                    continue
                missing = R.UNITS[u.kind]['hp'] - u.hp
                if missing > 0:
                    candidates.append((-missing, dist(m.pos, cell), self.norm(m.owner, cell), u.id))
            if candidates:
                deficit, _, _, uid = min(candidates)
                amount = min(-deficit, cfg['heal'])
                reserved.add(uid)
                self.units[uid].hp += amount
                self.players[m.owner].stats['healed_hp'] += amount
                self.events.append(['heal', m.id, uid, amount])

    def _production(self):
        for p in (0, 1):
            self.players[p].income = 0
        for b in sorted(self.buildings.values(), key=lambda b: b.id):
            pl = self.players[b.owner]
            if b.build_left > 0:
                b.build_left -= 1
                if b.build_left == 0:
                    self.events.append(['built', b.id])
                continue
            if b.kind in R.TRAINERS and b.queue:
                q = b.queue[0]
                # Only carry unused work into an existing next order on successful spawn.
                speed = R.BUILDINGS[b.kind].get('train_speed', 1)
                spare = max(0, speed - q[1]) if q[1] else 0
                q[1] = max(0, q[1] - speed)
                if q[1] == 0:
                    cell = self._spawn_cell(b)
                    if cell is not None:
                        b.queue.pop(0)
                        if b.queue and spare:
                            b.queue[0][1] = max(0, b.queue[0][1] - spare)
                        if b.kind == 'castle':
                            pl.stats['castle_trained'] += 1
                        u = self._add_unit(b.owner, q[0], cell)
                        self.events.append(['spawn', u.id, b.owner, u.kind, list(cell)])
                        pl.stats['trained_' + u.kind] += 1
            elif b.kind == 'base':
                pl.crystal += R.BASE_INCOME
                pl.income += R.BASE_INCOME
            elif b.kind == 'collector' and b.ore is not None and self.ore_left[b.ore] > 0:
                amount = min(self.ore_left[b.ore], R.COLLECTOR_INCOME)
                pl.crystal += amount
                pl.income += amount
                self.ore_left[b.ore] -= amount
        for p in (0, 1):
            pl = self.players[p]
            if pl.upgrade_left is not None:
                pl.upgrade_left -= 1
                if pl.upgrade_left <= 0:
                    pl.upgrade_left = None
                    pl.upgraded = True
                    self.events.append(['upgraded', p])
        self._holy()

    def holy_presence(self, i):
        """[player 0 has units within HOLY_RADIUS, player 1 has units within HOLY_RADIUS]"""
        near = [False, False]
        for c in self.map.holy[i]:
            for x in self.in_range(c, R.HOLY_RADIUS):
                uid = self.upos.get(x)
                if uid is not None:
                    near[self.units[uid].owner] = True
        return near

    def _holy(self):
        """D81/D82: a side with units within HOLY_RADIUS of a site and no enemy units there moves the site's
        progress one step its way (first draining the other side's progress). Reaching +-HOLY_CAPTURE captures the
        site; dropping to 0 makes it neutral again. An owned site pays HOLY_INCOME every round until drained, and
        stays owned when its owner walks away."""
        C = R.HOLY_CAPTURE
        for i in range(len(self.map.holy)):
            near = self.holy_presence(i)
            v = self.holy_prog[i]
            if near[0] and not near[1]:
                v = min(C, v + 1)
            elif near[1] and not near[0]:
                v = max(-C, v - 1)
            self.holy_prog[i] = v
            if v == C and self.holy_owner[i] != 0:
                self.holy_owner[i] = 0
                self.events.append(['holy_captured', i, 0])
            elif v == -C and self.holy_owner[i] != 1:
                self.holy_owner[i] = 1
                self.events.append(['holy_captured', i, 1])
            elif v == 0 and self.holy_owner[i] is not None:
                self.events.append(['holy_lost', i, self.holy_owner[i]])
                self.holy_owner[i] = None
            o = self.holy_owner[i]
            if o is not None:          # D82: paid until the enemy drains it back to neutral
                pl = self.players[o]
                pl.crystal += R.HOLY_INCOME
                pl.income += R.HOLY_INCOME
        # D82 holy wrath: from WRATH_ROUND, each site held more than the enemy -> HOLY_DIFF_DMG to the enemy base
        held = [sum(1 for o in self.holy_owner if o == p) for p in (0, 1)]
        for p in (0, 1):
            dmg = R.HOLY_DIFF_DMG * (held[p] - held[1 - p]) if self.t >= R.WRATH_ROUND and held[p] > held[1 - p] else 0
            eb = self.buildings.get(self.base_id[1 - p])
            if dmg and eb is not None:
                eb.hp -= dmg
                self.players[p].stats['damage'] += dmg
                self.events.append(['wrath', p, dmg])
                if eb.hp <= 0:
                    self._remove(eb)

    def _spawn_cell(self, b):
        """free walkable cell nearest to the barracks (walking distance, at most 3), ties -> closer to enemy base."""
        enemy_base = self.map.bases[1 - b.owner]
        frontier, seen = list(b.cells), set(b.cells)
        for d in range(1, 4):
            nxt, best = [], None
            for c in frontier:
                for dq, dr in DIRS_P[b.owner]:
                    n = (c[0] + dq, c[1] + dr)
                    if n in seen or n not in self.g.cellset or not self.passable(n):
                        continue
                    seen.add(n)
                    nxt.append(n)
                    if n not in self.upos:
                        k = (dist(n, enemy_base), self.norm(b.owner, n))
                        if best is None or k < best[0]:
                            best = (k, n)
            if best:
                return best[1]
            frontier = nxt
        return None

    def assets(self, p):
        a = self.players[p].crystal
        a += sum(R.UNITS[u.kind]['cost'] for u in self.units.values() if u.owner == p)
        a += sum(R.BUILDINGS[b.kind]['cost'] for b in self.buildings.values() if b.owner == p)
        a += sum(R.UNITS[k]['cost'] for b in self.buildings.values() if b.owner == p for k, _ in b.queue)
        return a

    def _check_end(self):
        alive = [self.base_id[p] in self.buildings for p in (0, 1)]
        if not all(alive):
            self.winner = -1 if not any(alive) else (0 if alive[0] else 1)
            self.end_reason = 'base_destroyed'
            return
        if self.t >= R.MAX_ROUNDS:
            h = [self.buildings[self.base_id[p]].hp for p in (0, 1)]
            if abs(h[0] - h[1]) >= R.TIEBREAK_BASE_HP:
                self.winner = 0 if h[0] > h[1] else 1
                self.end_reason = 'base_hp'
                return
            a = [self.assets(0), self.assets(1)]
            if abs(a[0] - a[1]) * 100 <= R.TIEBREAK_DRAW_PCT * max(a):
                self.winner = -1
                self.end_reason = 'assets_draw'
            else:
                self.winner = 0 if a[0] > a[1] else 1
                self.end_reason = 'assets'

    # ------------------------------------------------------------------ main step
    def step(self, cmds0, cmds1):
        """advance one round. cmds = list of command dicts (or None on timeout)."""
        self.t += 1
        self.events = []
        self._steps = {}
        tent = [None, None]
        for p, cmds in ((0, cmds0), (1, cmds1)):
            res, tent[p] = self.apply_commands(p, cmds or [])
            self.players[p].results = res
        self._commit_builds(tent)
        self._update_vision()
        self._attack_phase()
        self._move_phase()
        self._charge_phase()
        self._heal_phase()
        self._production()
        self._update_vision()
        self._update_last_seen()
        self._check_end()
        return self.winner is not None

    # ------------------------------------------------------------------ observation
    def init_info(self, p):
        from .rules import public_rules
        m = self.map
        return dict(type='init', me=p, map=m.to_json(), rules=public_rules(),
                    my_base=list(m.bases[p]), enemy_base=list(m.bases[1 - p]))

    def threat_at(self, p, cell, kind, footprint=None):
        """damage that visible enemies could deal to `kind` at `cell` at the start of next round."""
        tot = 0
        for e in self.units.values():
            if e.owner == p or e.pos not in self.vision[p]:
                continue
            s = R.UNITS[e.kind]
            if any(dist(e.pos, c) <= s['range'] + s['move'] for c in (footprint or (cell,))):
                tot += R.damage(e.kind, kind)
        for b in self.buildings.values():
            if kind in R.UNITS and b.owner != p and b.kind in R.DEFENSES and R.BUILDINGS[b.kind].get('atk') and b.build_left == 0 \
                    and self.visible(p, b) \
                    and self.edist(cell, b) <= R.BUILDINGS[b.kind]['range']:
                tot += R.damage(b.kind, kind)
        return tot

    def observe(self, p):
        pl = self.players[p]
        my_units = []
        for u in sorted(self.units.values(), key=lambda u: u.id):
            if u.owner != p:
                continue
            inr = [e.id for e in self.enemies_in_range(p, u.pos, self.unit_range(u))]
            my_units.append(dict(
                id=u.id, kind=u.kind, pos=list(u.pos), hp=u.hp,
                target=u.order['target'] if u.order else None, in_range=inr,
                can_fire=self.can_fire_next(u), threat=self.threat_at(p, u.pos, u.kind)))
        my_bld = []
        for b in sorted(self.buildings.values(), key=lambda b: b.id):
            if b.owner != p:
                continue
            d = dict(id=b.id, kind=b.kind, pos=list(b.pos), hp=b.hp, build_left=b.build_left)
            if len(b.cells) > 1:
                d['cells'] = [list(c) for c in b.cells]
            if b.kind in R.TRAINERS:
                d['queue'] = self.queue_view(b)
                d['pending_work'] = sum(q[1] for q in b.queue)
                d['accelerated'] = self.workshop_for(b) is not None
            if b.kind == 'collector':
                d['ore'] = b.ore
            if b.kind in R.DEFENSES:
                d['threat'] = self.threat_at(p, b.pos, b.kind, b.cells)
            my_bld.append(d)
        enemies = []
        for e in sorted(list(self.units.values()) + list(self.buildings.values()), key=lambda e: e.id):
            if e.owner != p and self.visible(p, e):
                d = dict(id=e.id, kind=e.kind, pos=list(e.pos), hp=e.hp, building=e.id in self.buildings)
                if e.id in self.buildings:
                    d['build_left'] = e.build_left
                    if len(e.cells) > 1:
                        d['cells'] = [list(c) for c in e.cells]
                    if e.kind == 'base':     # D82: scouting the base shows the enemy's tech
                        ep = self.players[e.owner]
                        d['upgraded'] = ep.upgraded
                        d['upgrading'] = ep.upgrade_left is not None
                enemies.append(d)
        vis_ids = {e['id'] for e in enemies}
        last_seen = [dict(id=k, kind=v['kind'], pos=list(v['pos']), hp=v['hp'], round=v['round'],
                          building=v['building'])
                     for k, v in sorted(pl.last_seen.items()) if k not in vis_ids]
        ores = []
        for i, c in enumerate(self.map.ores):
            col = self.ore_collector[i]
            owner = None
            if col is not None:
                cb = self.buildings[col]
                if cb.owner == p or cb.pos in self.vision[p]:
                    owner = cb.owner
            ores.append(dict(id=i, pos=list(c), left=self.ore_left[i] if c in self.vision[p] else None,
                             collector_owner=owner))
        holy = []
        for i, s in enumerate(self.map.holy):
            prog = self.holy_prog[i] if p == 0 else -self.holy_prog[i]   # >0 = towards me
            holy.append(dict(id=i, cells=[list(c) for c in s], holder=self.holy_owner[i],   # D82: always public
                             progress=prog))
        return dict(
            type='round', round=self.t + 1, me=p, crystal=pl.crystal, income=pl.income,
            pop=self.pop(p), pop_cap=self.pop_cap(p), upgraded=pl.upgraded, upgrade_left=pl.upgrade_left,
            units=my_units, buildings=my_bld, enemies=enemies, last_seen=last_seen,
            ores=ores, holy=holy, results=pl.results)

    def can_fire_next(self, u):
        if u.kind == 'medic':
            return False
        if u.kind != 'ballista':
            return True
        t = self.t + 1
        return t - u.last_fire >= R.BALLISTA_COOLDOWN and u.moved_round < t - R.BALLISTA_SETUP

    # ------------------------------------------------------------------ replay
    def snapshot(self):
        return dict(
            t=self.t,
            u=[[u.id, u.owner, u.kind, u.pos[0], u.pos[1], u.hp] for u in sorted(self.units.values(), key=lambda u: u.id)],
            b=[[b.id, b.owner, b.kind, b.pos[0], b.pos[1], b.hp, b.build_left] for b in sorted(self.buildings.values(), key=lambda b: b.id)],
            cr=[self.players[0].crystal, self.players[1].crystal],
            eco=[dict(income=p.income, assets=self.assets(i), pop=self.pop(i), cap=self.pop_cap(i),
                      tech=0 if p.upgraded else p.upgrade_left,
                      blocked=sum(r.get('reason') in ('blocked', 'blocked_second_cell') for r in p.results))
                 for i, p in enumerate(self.players)],
            ore=list(self.ore_left),
            footprints={b.id: [list(c) for c in b.cells] for b in self.buildings.values()
                        if len(b.cells)>1 and b.kind!='base'},
            queues={b.id: self.queue_view(b) for b in self.buildings.values() if b.queue},
            holy=list(self.holy_owner),
            hp=list(self.holy_prog),
            ev=self.events,
            th=[self.players[0].thought, self.players[1].thought])
