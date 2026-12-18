"""Map generation. Contest maps (D86): plain, swamp (generated here) + guild, bastion (preset openings, scenarios.py).
Default (D76): terrain is NOT mirrored; fairness comes from playing every map from both sides. Bases sit in
opposite corners and the economy is kept roughly even (home ores, neutral ore access, holy sites, all measured
in walking distance). symmetric=True gives the old point-symmetric maps (used by the mirror test).
Terrain: '.' open, '#' obstacle (blocks movement, not vision), '~' swamp (stops movement, no building).
Ore cells are impassable features; holy sites are open cells."""
import random
from .hexgrid import Grid, dist, neighbors

THEMES = ('plain', 'swamp')                                # generated terrain
CONTEST_THEMES = ('plain', 'swamp', 'guild', 'bastion')    # D86: the only maps in the contest
THEME_NAMES = {'plain': '平原', 'swamp': '沼泽', 'guild': '边境要塞', 'bastion': '双城围攻'}
HOLY_TOUR_TOL = 2


class GameMap:
    def __init__(self, grid, terrain, bases, ores, holy, theme, seed):
        self.grid, self.terrain, self.bases, self.ores, self.holy = grid, terrain, bases, ores, holy
        self.theme, self.seed = theme, seed
        self.opening = None

    def base_cells(self, p):
        from .rules import footprint
        return footprint('base', self.bases[p])

    def to_json(self):
        return dict(**({"opening": self.opening} if self.opening else {}), W=self.grid.W, H=self.grid.H, theme=self.theme, seed=self.seed,
                    obstacles=[list(c) for c in self.grid.cells if self.terrain[c] == '#'],
                    swamps=[list(c) for c in self.grid.cells if self.terrain[c] == '~'],
                    bases=[list(b) for b in self.bases], ores=[list(o) for o in self.ores],
                    holy=[list(h) for h in self.holy],
                    base_cells=[[list(c) for c in self.base_cells(p)] for p in (0, 1)])

    @staticmethod
    def from_json(d):
        g = Grid(d['W'], d['H'])
        t = {c: '.' for c in g.cells}
        for c in d['obstacles']: t[tuple(c)] = '#'
        for c in d['swamps']: t[tuple(c)] = '~'
        m = GameMap(g, t, [tuple(b) for b in d['bases']], [tuple(o) for o in d['ores']],
                       [tuple(tuple(c) for c in h) for h in d['holy']], d['theme'], d['seed'])
        m.opening = d.get('opening')
        return m


def generate(theme='plain', seed=0, W=30, H=30, tries=400, symmetric=False):
    from .scenarios import TRIALS, generate_trial
    if theme in TRIALS:
        if (W, H) != (30, 30):
            raise ValueError("preset maps require 30×30")
        return generate_trial(theme, seed)
    if theme not in THEMES:
        raise ValueError(f'unknown map theme {theme!r}; use one of {CONTEST_THEMES}')
    rng = random.Random(f'{theme}:{seed}' if symmetric else f'asym:{theme}:{seed}')
    g = Grid(W, H)
    for _ in range(tries):
        m = _try(g, theme, rng, seed) if symmetric else _try_asym(g, theme, rng, seed)
        if m is not None and _bases_fit(m):
            return m
    raise RuntimeError('map generation failed')


def _bases_fit(m):
    """every cell of both seven-cell bases is open ground, not ore, not a holy site (D80)"""
    bad = set(m.ores) | {c for s in m.holy for c in s}
    return all(m.grid.inside(c) and m.terrain[c] == '.' and c not in bad for p in (0, 1) for c in m.base_cells(p))


def _sym_set(g, t, c, v):
    t[c] = v
    t[g.mirror(c)] = v


def _blob(g, t, rng, center, size, v, protect):
    cells = [center]
    for _ in range(size):
        c = rng.choice(cells)
        n = rng.choice(neighbors(c))
        if g.inside(n) and n not in protect and g.mirror(n) not in protect:
            cells.append(n)
    for c in cells:
        if c not in protect and g.mirror(c) not in protect:
            _sym_set(g, t, c, v)


def _try(g, theme, rng, seed):
    t = {c: '.' for c in g.cells}
    b0 = g.from_offset(3, 3)
    b1 = g.mirror(b0)
    center = g.from_offset(g.W // 2, g.H // 2 - 1)
    protect = set(g.in_range(b0, 4)) | set(g.in_range(b1, 4))
    if theme == 'plain':
        for _ in range(rng.randint(4, 7)):
            _blob(g, t, rng, rng.choice(g.cells), rng.randint(3, 8), '#', protect)
    elif theme == 'swamp':
        for _ in range(rng.randint(3, 5)):
            _blob(g, t, rng, rng.choice(g.cells), rng.randint(3, 6), '#', protect)
        for _ in range(rng.randint(6, 9)):
            _blob(g, t, rng, rng.choice(g.cells), rng.randint(15, 30), '~', protect)
    # ores: 2 near each base, 8 neutral (4 symmetric pairs) (D63)
    ores = []
    occupied = set()
    def free(c, margin=1):
        return (g.inside(c) and g.inside(g.mirror(c)) and t[c] == '.' and t[g.mirror(c)] == '.'
                and all(dist(c, o) > margin for o in occupied) and c != g.mirror(c))
    home = [c for c in g.in_range(b0, 4) if 2 <= dist(c, b0) <= 4]
    rng.shuffle(home)
    for c in home:
        if len([o for o in ores if dist(o, b0) <= 4]) >= 2:
            break
        if free(c, 2):
            ores += [c, g.mirror(c)]; occupied |= {c, g.mirror(c)}
    cand = [c for c in g.cells if dist(c, b0) >= 7 and dist(c, b1) >= 7 and dist(c, g.mirror(c)) >= 4]
    rng.shuffle(cand)
    for c in cand:
        if len(ores) >= 12:
            break
        if free(c, 4) and abs(dist(c, b0) - dist(c, b1)) <= 12:
            ores += [c, g.mirror(c)]; occupied |= {c, g.mirror(c)}
    if len(ores) != 12:
        return None
    # holy sites: exact center-ish self-symmetric cell is impossible on even H; use 1 pair near centre + 1 pair... D62 says 3.
    # Even-H grids have no fixed point, so we use the cell nearest the centre and its mirror is distinct;
    # to keep 3 total and symmetry, the middle site is a 2-cell 'twin' counted as ONE site (holding either cell counts).
    holy = []
    mids = sorted([c for c in g.cells if t[c] == '.' and c not in occupied],
                  key=lambda c: (dist(c, center) + dist(g.mirror(c), center), c))
    m = mids[0]
    if dist(m, g.mirror(m)) != 1:
        return None
    holy.append([m, g.mirror(m)])
    flank = [c for c in g.cells if t[c] == '.' and c not in occupied and 5 <= dist(c, center) <= 9
             and abs(dist(c, b0) - dist(c, b1)) <= 2]
    if not flank:
        return None
    f = rng.choice(flank)
    holy.append([f]); holy.append([g.mirror(f)])
    for site in holy:
        for c in site:
            occupied.add(c)
    # connectivity: bases connected, every ore has a buildable neighbour reachable, holy reachable
    impass = lambda c: t[c] == '#' or c in set(ores)
    reach = g.bfs([b0], lambda c: not impass(c))
    if b1 not in reach:
        return None
    for o in ores:
        if not any(g.inside(n) and n in reach and t[n] == '.' for n in neighbors(o)):
            return None
    for site in holy:
        for c in site:
            if c not in reach:
                return None
    # bases must sit on open ground
    if t[b0] != '.':
        return None
    return GameMap(g, t, [b0, b1], ores, holy, theme, seed)


# ---------------------------------------------------------------- D76: asymmetric terrain, balanced economy
HOME_TOL = 1        # |sum of home-ore walking distances A - B|
NEUTRAL_TOL = 6     # |sum over neutral ores of (dA - dB)|
NEAR4_TOL = 3       # |sum of the 4 nearest neutral ores A - B|


def _blob_free(g, t, rng, center, size, v, protect):
    cells = [center]
    for _ in range(size):
        n = rng.choice(neighbors(rng.choice(cells)))
        if g.inside(n) and n not in protect:
            cells.append(n)
    for c in cells:
        if c not in protect:
            t[c] = v


def _access(g, t, ores, src):
    """walking distance from src to a buildable cell next to each ore (None if no access)."""
    oset = set(ores)
    d = g.bfs([src], lambda c: t[c] != '#' and c not in oset)
    out = []
    for o in ores:
        best = min((d[n] for n in neighbors(o) if n in d and t[n] == '.'), default=None)
        out.append(best)
    return d, out


def _try_asym(g, theme, rng, seed):
    t = {c: '.' for c in g.cells}
    b0 = g.from_offset(3, 3)
    b1 = g.mirror(b0)
    center = g.from_offset(g.W // 2, g.H // 2 - 1)
    protect = set(g.in_range(b0, 4)) | set(g.in_range(b1, 4))
    pick = lambda: rng.choice(g.cells)
    if theme == 'plain':
        for _ in range(rng.randint(8, 14)):
            _blob_free(g, t, rng, pick(), rng.randint(3, 8), '#', protect)
    elif theme == 'swamp':
        for _ in range(rng.randint(6, 10)):
            _blob_free(g, t, rng, pick(), rng.randint(3, 6), '#', protect)
        for _ in range(rng.randint(12, 18)):
            _blob_free(g, t, rng, pick(), rng.randint(15, 30), '~', protect)
    if t[b0] != '.' or t[b1] != '.':
        return None
    reach = g.bfs([b0], lambda c: t[c] != '#')
    if b1 not in reach:
        return None
    for _ in range(30):
        m = _place_asym(g, t, rng, b0, b1, center, theme, seed)
        if m is not None:
            return m
    return None


def _place_asym(g, t, rng, b0, b1, center, theme, seed):
    ores = []
    def free(c, margin):
        return g.inside(c) and t[c] == '.' and all(dist(c, o) > margin for o in ores)
    # 2 home ores per base, placed independently, equal total hex distance (+-HOME_TOL)
    homes = []
    for b in (b0, b1):
        ring = [c for c in g.in_range(b, 4) if 2 <= dist(c, b) <= 4]
        rng.shuffle(ring)
        mine = []
        for c in ring:
            if len(mine) == 2:
                break
            if free(c, 2):
                mine.append(c)
                ores.append(c)
        if len(mine) != 2:
            return None
        homes.append(mine)
    # 8 neutral ores anywhere at least 7 from both bases
    cand = [c for c in g.cells if dist(c, b0) >= 7 and dist(c, b1) >= 7]
    rng.shuffle(cand)
    for c in cand:
        if len(ores) >= 12:
            break
        if free(c, 4):
            ores.append(c)
    if len(ores) != 12:
        return None
    da, acc_a = _access(g, t, ores, b0)
    db, acc_b = _access(g, t, ores, b1)
    if None in acc_a or None in acc_b:
        return None
    if abs(sum(acc_a[0:2]) - sum(acc_b[2:4])) > HOME_TOL:
        return None
    na, nb = acc_a[4:], acc_b[4:]
    if abs(sum(na) - sum(nb)) > NEUTRAL_TOL:
        return None
    if abs(sum(sorted(na)[:4]) - sum(sorted(nb)[:4])) > NEAR4_TOL:
        return None
    # 3 holy sites: one near the centre with equal walking distance, two flanks that cancel out
    oset = set(ores)
    open_ = [c for c in g.cells if t[c] == '.' and c not in oset and c in da and c in db]
    mids = [c for c in open_ if abs(da[c] - db[c]) <= 1 and dist(c, center) <= 4]
    if not mids:
        return None
    m = min(mids, key=lambda c: (dist(c, center), da[c] + db[c], c))
    flank = [c for c in open_ if 5 <= dist(c, center) <= 9 and abs(da[c] - db[c]) <= 2 and dist(c, m) >= 5]
    rng.shuffle(flank)
    pair = None
    for i, f1 in enumerate(flank[:60]):
        for f2 in flank[i + 1:i + 60]:
            if dist(f1, f2) >= 8 and abs((da[f1] - db[f1]) + (da[f2] - db[f2])) <= 1:
                pair = (f1, f2)
                break
        if pair:
            break
    if pair is None:
        return None
    # D83: the route base -> nearer flank -> centre must be about as long for both sides (holy race fairness)
    dm = g.bfs([m], lambda c: t[c] != '#' and c not in oset)
    if any(f not in dm for f in pair):
        return None
    tour = [min(dd[f] + dm[f] for f in pair) for dd in (da, db)]
    if abs(tour[0] - tour[1]) > HOLY_TOUR_TOL:
        return None
    holy = [[m], [pair[0]], [pair[1]]]
    return GameMap(g, t, [b0, b1], ores, holy, theme, seed)


def ascii_map(m, units=()):
    g = m.grid
    rows = []
    occ = {tuple(u[0]): u[1] for u in units}
    ores, holy = set(m.ores), {c for s in m.holy for c in s}
    for row in range(g.H):
        line = ' ' * (row % 2)
        for col in range(g.W):
            c = g.from_offset(col, row)
            ch = m.terrain[c]
            if c in ores: ch = '$'
            if c in holy: ch = '+'
            if c == m.bases[0]: ch = 'A'
            if c == m.bases[1]: ch = 'B'
            if c in occ: ch = occ[c]
            line += ch + ' '
        rows.append(line)
    return '\n'.join(rows)
