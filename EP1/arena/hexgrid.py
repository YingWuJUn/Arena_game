"""Axial hex grid helpers. Map = rows r in [0,H), q in [-(r//2), -(r//2)+W).
With H even the map is closed under point reflection (q,r) -> (C-q, H-1-r), C = W-1-(H//2-1)."""
from collections import deque

DIRS = ((1, 0), (1, -1), (0, -1), (-1, 0), (-1, 1), (0, 1))


def dist(a, b):
    dq, dr = a[0] - b[0], a[1] - b[1]
    return (abs(dq) + abs(dr) + abs(dq + dr)) // 2


def neighbors(c):
    q, r = c
    return [(q + dq, r + dr) for dq, dr in DIRS]


class Grid:
    def __init__(self, W=30, H=30):
        assert H % 2 == 0
        self.W, self.H = W, H
        self.C = W - 1 - (H // 2 - 1)
        self.cells = [(q, r) for r in range(H) for q in range(-(r // 2), -(r // 2) + W)]
        self.cellset = set(self.cells)

    def inside(self, c):
        return c in self.cellset

    def mirror(self, c):
        return (self.C - c[0], self.H - 1 - c[1])

    def offset(self, c):
        """axial -> (col,row) for drawing"""
        return (c[0] + c[1] // 2, c[1])

    def from_offset(self, col, row):
        return (col - row // 2, row)

    def in_range(self, c, radius):
        q0, r0 = c
        out = []
        for dq in range(-radius, radius + 1):
            for dr in range(max(-radius, -dq - radius), min(radius, -dq + radius) + 1):
                p = (q0 + dq, r0 + dr)
                if p in self.cellset:
                    out.append(p)
        return out

    def bfs(self, sources, passable):
        """distance field from sources over passable cells (sources always included)."""
        d = {}
        dq = deque()
        for s in sources:
            if s in self.cellset:
                d[s] = 0
                dq.append(s)
        while dq:
            c = dq.popleft()
            for n in neighbors(c):
                if n in self.cellset and n not in d and passable(n):
                    d[n] = d[c] + 1
                    dq.append(n)
        return d


def cube_round(fq, fr):
    fs = -fq - fr
    q, r, s = round(fq), round(fr), round(fs)
    dq, dr, ds = abs(q - fq), abs(r - fr), abs(s - fs)
    if dq > dr and dq > ds:
        q = -r - s
    elif dr > ds:
        r = -q - s
    return (int(q), int(r))


def behind(src, tgt):
    """the cell one step beyond tgt on the line src->tgt (D60). Ties -> farther from src, then smallest (q,r)."""
    n = dist(src, tgt)
    if n == 0:
        return None
    fq = tgt[0] + (tgt[0] - src[0]) / n
    fr = tgt[1] + (tgt[1] - src[1]) / n
    best = None
    for c in neighbors(tgt):
        # squared cube distance to ideal float point
        dq, dr = c[0] - fq, c[1] - fr
        e = round(dq * dq + dr * dr + (dq + dr) * (dq + dr), 9)
        key = (e, -dist(src, c), c)
        if best is None or key < best[0]:
            best = (key, c)
    return best[1]
