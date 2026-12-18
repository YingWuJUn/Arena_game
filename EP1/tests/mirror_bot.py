"""In-process test bot whose every choice is mirror-normalised, so bot-vs-itself games must be symmetric."""
from arena.hexgrid import dist, Grid

ORDER = ['spear', 'archer', 'shield', 'knight', 'ballista']


class MirrorBot:
    def __init__(self, init):
        from sdk.arena_sdk import GameInfo
        self.info = GameInfo(init)
        self.me = init['me']
        m = init['map']
        self.grid = Grid(m['W'], m['H'])
        self.eb = tuple(init['enemy_base'])
        self.mb = tuple(init['my_base'])
        self.blocked = {tuple(c) for c in m['obstacles']} | {tuple(c) for c in m['ores']}

    def n(self, c):
        c = tuple(c)
        return c if self.me == 0 else self.grid.mirror(c)

    def act(self, o):
        cmds = []
        blds = o['buildings']
        bars = [b for b in blds if b['kind'] == 'barracks']
        cr = o['crystal']
        if len(bars) < 2 and cr >= 75:
            from sdk.arena_sdk import Obs
            spots = Obs(o,self.info).build_spots('barracks',self.eb,1)
            if spots:
                cmds.append(dict(op='build',kind='barracks',at=list(spots[0])))
        if not o['upgraded'] and o['upgrade_left'] is None and o['round'] > 100 and cr >= 300:
            cmds.append(dict(op='upgrade'))
        for b in bars:
            if b['build_left'] == 0 and not b['queue']:
                kinds = ORDER if o['upgraded'] else ORDER[:3]
                cmds.append(dict(op='train', building=b['id'], kind=kinds[o['round'] % len(kinds)]))
        units = o['units']
        if len(units) >= 8 or o['round'] > 250:
            occ = {tuple(c) for e in units+blds+o['enemies'] for c in e.get('cells',[e['pos']])}
            claimed = set()
            for u in sorted(units, key=lambda u: (dist(tuple(u['pos']), self.eb), self.n(u['pos']))):
                if u['in_range']:
                    continue
                pos = tuple(u['pos'])
                best = None
                for c in self.grid.in_range(pos, 1):
                    if c == pos or c in occ or c in claimed or c in self.blocked:
                        continue
                    k = (dist(c, self.eb), self.n(c))
                    if best is None or k < best[0]:
                        best = (k, c)
                if best and best[0][0] < dist(pos, self.eb):
                    claimed.add(best[1])
                    cmds.append(dict(op='step', id=u['id'], to=list(best[1])))
        return cmds
