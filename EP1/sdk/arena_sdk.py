"""史诗AI战争模拟器 bot SDK.  `from arena_sdk import *`

Coordinates are axial hex (q, r) tuples. dist(a, b) is the hex distance.
Your bot.py defines:

    class Bot:
        def setup(self, game):      # GameInfo, called once (2 s budget together with round 1)
            ...
        def act(self, obs):         # Obs, called every round (50 ms)
            c = Commands()
            ...
            return c                # or a plain list of command dicts

There is no engine pathfinding: move a unit with step(unit, cell) one neighbouring cell per round
(a knight or scout may be given two cells). Steps last one round only. attack(unit, target) is persistent: the unit
shoots that target whenever it is in range (and otherwise auto-attacks the weakest enemy in range).
Commands.to_list() drops attack orders that equal the unit's current target, so re-sending is harmless.
"""
from collections import defaultdict, deque

DIRS = ((1, 0), (1, -1), (0, -1), (-1, 0), (-1, 1), (0, 1))

UNIT_KINDS = ('spear', 'shield', 'archer', 'knight', 'ballista', 'scout', 'medic', 'sapper')
BUILDING_KINDS = ('base', 'barracks', 'collector', 'tower', 'beacon', 'castle', 'workshop')


def dist(a, b):
    dq, dr = a[0] - b[0], a[1] - b[1]
    return (abs(dq) + abs(dr) + abs(dq + dr)) // 2


def neighbors(c):
    return [(c[0] + a, c[1] + b) for a, b in DIRS]


def cells_within(c, radius):
    q0, r0 = c
    out = []
    for dq in range(-radius, radius + 1):
        for dr in range(max(-radius, -dq - radius), min(radius, -dq + radius) + 1):
            out.append((q0 + dq, r0 + dr))
    return out


def ring(c, radius):
    return [x for x in cells_within(c, radius) if dist(c, x) == radius]


def edist(c, e):
    """hex distance from cell c to an entity, measured to its nearest cell."""
    cells = getattr(e, 'cells', None) or [e.pos]
    return min(dist(c, x) for x in cells)


class E:
    """a unit, building, enemy, ore or holy site. Fields as in the observation; pos is a tuple."""

    def __init__(self, d, **extra):
        self.__dict__.update(d)
        self.__dict__.update(extra)
        if 'pos' in d:
            self.pos = tuple(d['pos'])
        if 'cells' in d and d['cells'] and isinstance(d['cells'][0], (list, tuple)):
            self.cells = [tuple(c) for c in d['cells']]
        elif 'pos' in d:
            self.cells = [self.pos]       # every unit / building lists the cells it covers; large buildings cover 7

    def __repr__(self):
        return f"E({self.__dict__})"

    def get(self, k, default=None):
        return self.__dict__.get(k, default)


class GameInfo:
    """static facts, available in setup() and as obs.game."""

    def __init__(self, init):
        self.me = init['me']
        self.enemy = 1 - self.me
        m = init['map']
        self.W, self.H = m['W'], m['H']
        self.theme = m['theme']
        self.cells = [(q, r) for r in range(self.H) for q in range(-(r // 2), -(r // 2) + self.W)]
        self.cellset = set(self.cells)
        self.obstacles = {tuple(c) for c in m['obstacles']}
        self.swamps = {tuple(c) for c in m['swamps']}
        self.ore_cells = [tuple(c) for c in m['ores']]
        self.ore_set = set(self.ore_cells)
        self.holy_sites = [[tuple(c) for c in s] for s in m['holy']]
        self.holy_cells = {c for s in self.holy_sites for c in s}
        self.my_base = tuple(init['my_base'])
        self.enemy_base = tuple(init['enemy_base'])
        bc = m.get('base_cells') or [[b] for b in m['bases']]
        self.opening = m.get('opening')
        self.my_base_cells = [tuple(c) for c in bc[self.me]]          # center + first ring
        self.enemy_base_cells = [tuple(c) for c in bc[self.enemy]]
        self.rules = init['rules']
        self.UNITS = self.rules['UNITS']
        self.BUILDINGS = self.rules['BUILDINGS']
        self.DAMAGE = self.rules['DAMAGE']
        self._fields = {}

    def inside(self, c):
        return c in self.cellset

    def norm(self, c):
        """cell as player 0 would see it (point mirror for player 1): use it to break ties the same way on both sides"""
        if self.me == 0:
            return c
        return (self.W - 1 - (self.H // 2 - 1) - c[0], self.H - 1 - c[1])

    def build_cells(self, kind, cell):
        center = tuple(cell)
        return [center, *neighbors(center)] if self.BUILDINGS[kind].get('footprint_radius') else [center]

    def terrain(self, c):
        if c not in self.cellset:
            return None
        if c in self.obstacles:
            return 'obstacle'
        if c in self.ore_set:
            return 'ore'
        if c in self.swamps:
            return 'swamp'
        return 'open'

    def walkable(self, c):
        """terrain only (buildings and units not considered)."""
        return c in self.cellset and c not in self.obstacles and c not in self.ore_set

    def damage(self, attacker_kind, defender_kind):
        """damage table lookup. defender may be any building kind."""
        d = 'building' if defender_kind in BUILDING_KINDS else defender_kind
        return self.DAMAGE[attacker_kind][d]


class UnitIndex:
    """bucketed spatial index for fast 'who is near this cell' queries."""

    def __init__(self, entities, bucket=4):
        self.b = bucket
        self.grid = defaultdict(list)
        for e in entities:
            self.grid[(e.pos[0] // bucket, e.pos[1] // bucket)].append(e)

    def near(self, cell, radius):
        b = self.b
        out = []
        q0, r0 = cell[0] // b, cell[1] // b
        k = radius // b + 1
        for i in range(q0 - k, q0 + k + 1):
            for j in range(r0 - k, r0 + k + 1):
                for e in self.grid.get((i, j), ()):
                    if dist(cell, e.pos) <= radius:
                        out.append(e)
        return out


class Obs:
    """one round's observation. See RULES.md for every field."""

    def __init__(self, d, game):
        self.raw = d
        self.game = game
        self.round = d['round']
        self.me = d['me']
        self.crystal = d['crystal']
        self.income = d['income']
        self.pop = d['pop']
        self.pop_cap = d['pop_cap']
        self.upgraded = d['upgraded']
        self.upgrade_left = d['upgrade_left']
        self.units = [E(u) for u in d['units']]
        self.buildings = [E(b) for b in d['buildings']]
        self.enemies = [E(e) for e in d['enemies']]
        self.last_seen = [E(e) for e in d['last_seen']]
        for e in self.last_seen:
            if e.kind == 'base':
                e.cells = self.game.enemy_base_cells[:]
            elif e.building:
                e.cells = self.game.build_cells(e.kind, e.pos)
        self.ores = [E(o) for o in d['ores']]
        self.holy = [E(h, cells=[tuple(c) for c in h['cells']]) for h in d['holy']]
        self.results = d['results']
        self.by_id = {e.id: e for e in self.units + self.buildings + self.enemies}
        self._occ = None
        self._eidx = None

    # ---- convenience lists
    def my_units(self, kind=None):
        return [u for u in self.units if kind is None or u.kind == kind]

    def my_buildings(self, kind=None, done=None):
        return [b for b in self.buildings if (kind is None or b.kind == kind)
                and (done is None or (b.build_left == 0) == done)]

    @property
    def base(self):
        for b in self.buildings:
            if b.kind == 'base':
                return b
        return None

    def enemy_units(self):
        return [e for e in self.enemies if not e.building]

    def enemy_buildings(self):
        return [e for e in self.enemies if e.building]

    def failed(self):
        """last round's commands that failed, with reasons."""
        return [r for r in self.results if not r.get('ok')]

    @property
    def enemy_index(self):
        if self._eidx is None:
            self._eidx = UnitIndex(self.enemy_units())
        return self._eidx

    def occupied(self):
        """cells currently holding a unit or building you can see (yours + visible enemies)."""
        if self._occ is None:
            self._occ = {c for e in self.units + self.buildings + self.enemies for c in e.cells}
        return self._occ

    # ---- planner checks (mirror the engine's rules; hidden enemy buildings can still make a build fail)
    def can_afford(self, kind):
        g = self.game
        cost = g.UNITS[kind]['cost'] if kind in g.UNITS else g.BUILDINGS[kind]['cost']
        return self.crystal >= cost

    def train_time(self, barracks, kind):
        duration = self.game.UNITS[kind]['train']
        if getattr(barracks, 'accelerated', False):
            w = self.game.BUILDINGS['workshop']
            duration = min(duration, max(w['min_train'], duration - w['train_bonus']))
        speed = self.game.BUILDINGS[barracks.kind].get('train_speed', 1)
        pending = getattr(barracks, 'pending_work', 0)
        return (pending + duration + speed - 1) // speed - (pending + speed - 1) // speed

    def trainers(self, done=None):
        return [b for b in self.my_buildings(done=done)
                if b.kind in self.game.rules.get('TRAINERS', ['barracks'])]

    def can_train(self, barracks, kind):
        g = self.game
        if kind not in g.UNITS:
            return False, 'bad_kind'
        if barracks.kind not in g.rules.get('TRAINERS', ['barracks']):
            return False, 'not_barracks'
        if barracks.build_left > 0:
            return False, 'barracks_under_construction'
        if g.UNITS[kind]['tier2'] and not self.upgraded:
            return False, 'needs_upgrade'
        if len(barracks.queue) >= g.rules['QUEUE_MAX']:
            return False, 'queue_full'
        if self.pop + 1 > self.pop_cap:
            return False, 'population_cap'
        if not self.can_afford(kind):
            return False, 'not_enough_crystal'
        return True, None

    def can_build(self, kind, cell):
        g = self.game
        if kind not in g.BUILDINGS or kind == 'base':
            return False, 'bad_kind'
        if g.BUILDINGS[kind].get('tier2') and not self.upgraded:
            return False, 'needs_upgrade'
        cell = tuple(cell)
        cells = g.build_cells(kind, cell)
        radius = int(len(cells) > 1)
        for c in cells:
            t = g.terrain(c)
            if t != 'open':
                return False, t or 'outside_map'
            if c in g.holy_cells:
                return False, 'holy_site'
            if c in self.occupied():
                return False, 'cell_occupied'
        if any((radius or len(b.cells)>1) and edist(cell,b)<=radius+1 for b in self.buildings):
            return False, 'building_clearance'
        if not any(edist(cell, b) <= g.rules['BUILD_RADIUS'] for b in self.buildings if b.build_left == 0):
            return False, 'too_far_from_own_buildings'
        known = list(g.enemy_base_cells) + [c for e in self.enemy_buildings() for c in e.cells] + \
                [c for e in self.last_seen if e.building and e.kind != 'base' for c in e.cells]
        if any(dist(cell, p) - radius <= g.rules['ENEMY_BUILDING_EXCLUSION'] for p in known):
            return False, 'too_close_to_enemy_building'
        if not self.can_afford(kind):
            return False, 'not_enough_crystal'
        if kind == 'collector' and not self.free_ores_adjacent(cell):
            return False, 'no_free_ore_adjacent'
        return True, None

    def free_ores_adjacent(self, cell):
        out = []
        for o in self.ores:
            if dist(o.pos, cell) == 1 and o.collector_owner is None and (o.left is None or o.left > 0):
                out.append(o)
        return out

    def build_spots(self, kind, near=None, limit=None):
        """all cells where `kind` can be built now, nearest to `near` (default: your base) first."""
        g = self.game
        near = tuple(near) if near else (self.base.pos if self.base else g.my_base)
        cand = set()
        for b in self.buildings:
            if b.build_left == 0:      # only finished buildings extend the build area
                for c in b.cells:
                    cand.update(cells_within(c, g.rules['BUILD_RADIUS']))
        # ties: closer to the enemy base first, then a side-neutral order (same choice for both seats)
        cand = sorted(cand, key=lambda c: (dist(c, near), dist(c, g.enemy_base), g.norm(c)))
        out = []
        for c in cand:
            if self.can_build(kind, c)[0]:
                out.append(c)
                if limit and len(out) >= limit:
                    break
        return out

    def collector_spots(self):
        """(cell, ore) pairs where a collector can be built now."""
        out = []
        for o in self.ores:
            if o.collector_owner is not None or (o.left is not None and o.left <= 0):
                continue
            for n in neighbors(o.pos):
                if self.can_build('collector', n)[0]:
                    out.append((n, o))
        return out


class Commands:
    """collects commands. Per unit: one step and one attack/hold (the last one wins)."""

    def __init__(self):
        self.orders = {}
        self.other = []
        self.thought = None

    def step(self, unit, cells):
        """move one neighbouring cell this round; a knight or scout may get a list of two cells [c1, c2]."""
        if cells and isinstance(cells[0], int):
            cells = [cells]
        self.orders[('step', _id(unit))] = dict(op='step', id=_id(unit), to=[list(c) for c in cells])

    def attack(self, unit, target):
        """persistent: shoot this target whenever it is in range. Does NOT walk towards it."""
        self.orders[('attack', _id(unit))] = dict(op='attack', id=_id(unit), target=_id(target))

    def hold(self, unit):
        """forget the attack target and cancel this round's step."""
        self.orders.pop(('step', _id(unit)), None)
        self.orders[('attack', _id(unit))] = dict(op='hold', id=_id(unit))

    def build(self, kind, at, ore=None):
        c = dict(op='build', kind=kind, at=list(at))
        if ore is not None:
            c['ore'] = _id(ore)
        self.other.append(c)

    def train(self, barracks, kind):
        self.other.append(dict(op='train', building=_id(barracks), kind=kind))

    def cancel_train(self, barracks):
        self.other.append(dict(op='cancel_train', building=_id(barracks)))

    def upgrade(self):
        self.other.append(dict(op='upgrade'))

    def think(self, text):
        """one short line shown in the replay (max 200 chars)."""
        self.thought = str(text)[:200]

    def to_list(self, obs=None):
        out = []
        for (kind, uid), c in self.orders.items():
            if obs is not None and kind == 'attack':
                u = obs.by_id.get(uid)
                if u is not None and hasattr(u, 'target'):
                    if c['op'] == 'hold' and u.target is None:
                        continue
                    if c['op'] == 'attack' and u.target == c['target']:
                        continue
            out.append(c)
        out += self.other
        if self.thought:
            out.append(dict(op='think', text=self.thought))
        return out


def _id(x):
    return x if isinstance(x, int) else x.id


__all__ = ['DIRS', 'UNIT_KINDS', 'BUILDING_KINDS', 'dist', 'edist', 'neighbors', 'cells_within', 'ring', 'E',
           'GameInfo', 'UnitIndex', 'Obs', 'Commands']
