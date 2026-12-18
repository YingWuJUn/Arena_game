"""Optional strategy trials. All coordinates below are offset (column, row).
The full opening is serialized to keep frozen maps independent of future generators.
"""
import random

from .hexgrid import Grid, neighbors
from . import rules as R

TRIALS = {          # D86: only these two preset maps are kept
    'bastion': '双城围攻',
    'guild': '边境要塞',
}


def generate_trial(theme, seed):
    from .mapgen import GameMap
    rng = random.Random(f'arena-trial-1/{theme}/{seed}')
    g = Grid(30, 30)
    at = g.from_offset
    mirror = g.mirror
    bases = [at(3, 4), mirror(at(3, 4))]
    terrain = dict.fromkeys(g.cells, '.')
    opening = []
    ores = []
    holy = []
    m = GameMap(g, terrain, bases, ores, holy, theme, seed)
    paired = lambda c: (c, mirror(c))
    # Two rows of fords, a split ridge, or a chain of fortified passes.
    bend = rng.randint(-2, 2)
    for c in g.cells[:450]:
        x, y = g.offset(c)
        v = rng.random()
        tile = '#' if v < .075 else '~' if v < .115 else '.'
        if theme == 'bastion' and y in (12, 13):
            tile = '.' if min(abs(x-k) for k in (5, 14+bend, 24)) <= 1 else '#'
        terrain[c] = terrain[mirror(c)] = tile

    def clear(c, radius):
        for n in g.in_range(c, radius):
            terrain[n] = '.'

    for b in bases:
        clear(b, 5)
    deposits = [(2, 7), (7, 3), (9, 10), (22, 4), (3, 13), (25, 12)]
    if theme == 'bastion':
        deposits[2] = (7, 10)
    for x, y in deposits:
        for c in paired(at(x, y)):
            ores.append(c)
            clear(c, 1)
    # Point reflection has no fixed hex on even-height boards.
    for x, y in [(6, 15), (14, 11)]:
        for c in paired(at(x, y)):
            holy.append((c,))
            clear(c, 1)
    for p in (0, 1):
        assets = []
        assets.append(('barracks', 7, 6))
        if theme == 'guild':
            assets += [('workshop', 11, 5), ('beacon', 10, 9),
                       ('scout', 6, 12), ('shield', 14, 13), ('spear', 13, 13),
                       ('medic', 13, 12), ('sapper', 10, 12), ('archer', 12, 12)]
        if theme == 'bastion':
            assets += [('castle', 10, 10), ('tower', 16, 10), ('ballista', 12, 8),
                       ('ballista', 14, 8), ('shield', 13, 9), ('shield', 12, 9),
                       ('spear', 14, 9), ('archer', 11, 8), ('knight', 16, 8)]
        pieces = []
        for kind, x, y in assets:
            c = paired(at(x, y))[p]
            for n in R.footprint(kind,c):
                terrain[n] = terrain[mirror(n)] = '.'
            pieces.append([kind, list(c)])
        opening.append(dict(pieces=pieces, upgraded=theme == 'bastion',
                            base_hp=R.BUILDINGS['base']['hp'], sites=[]))
    m.opening = opening
    validate(m)
    return m


def validate(m):
    g = m.grid
    occupied = {c for p in range(2) for c in m.base_cells(p)}
    blocked = occupied | set(m.ores) | {c for c in g.cells if m.terrain[c] == '#'}
    sites = {c for s in m.holy for c in s}
    structures = set(occupied)
    clearance = {n for c in occupied for n in neighbors(c)}
    if len(occupied) != 14 or occupied & set(m.ores) or any(m.terrain.get(c) != '.' for c in occupied) or len(m.opening) != 2 or sites & blocked:
        raise ValueError('invalid trial layout')
    claimed = set()
    for row in m.opening:
        if not 0 < row['base_hp'] <= R.BUILDINGS['base']['hp']:
            raise ValueError('invalid base HP')
        for i in row['sites']:
            if i in claimed or i not in range(len(m.holy)):
                raise ValueError('invalid shrine')
            claimed.add(i)
        for kind, pos in row['pieces']:
            c = tuple(pos)
            cells = set(R.footprint(kind, c))
            if cells & (occupied | blocked | sites) or any(m.terrain.get(n) != '.' for n in cells):
                raise ValueError(f'invalid starting position {pos}')
            occupied.update(cells)
            if kind == 'castle' and not row['upgraded']:
                raise ValueError('starting castles require tier two')
            if kind in ('tower', 'barracks', 'castle', 'workshop', 'beacon'):
                ring = {n for v in cells for n in neighbors(v)} if len(cells)>1 else set()
                if cells & clearance or ring & structures:
                    raise ValueError(f'building clearance violation {pos}')
                clearance.update(ring)
                structures.update(cells)
                blocked.update(cells)
            elif kind not in R.UNITS:
                raise ValueError('invalid starting piece')
    # A walkable route between both base perimeters, every deposit and all shrines.
    field = g.bfs([m.holy[0][0]], lambda c: c not in blocked)
    if not sites <= field.keys() or any(not any(n in field for n in neighbors(c))
                                        for c in m.ores) or any(
            not any(n in field for c in m.base_cells(p) for n in neighbors(c)) for p in (0,1)):
        raise ValueError('unreachable objective')


def deploy(game):
    validate(game.map)
    for p, row in enumerate(game.map.opening):
        game.players[p].upgraded = row['upgraded']
        game.buildings[game.base_id[p]].hp = row['base_hp']
        for kind, pos in row['pieces']:
            if kind in R.UNITS:
                game._add_unit(p, kind, tuple(pos))
            else:
                game._add_building(p, kind, tuple(pos)).build_left = 0
        for i in row['sites']:
            game.holy_owner[i] = p
            game.holy_prog[i] = R.HOLY_CAPTURE * (1 - 2*p)
