"""Public mixed-army example. Uses only the contestant SDK and current observations."""
from collections import Counter, deque
from arena_sdk import Commands, dist, edist, neighbors


class Bot:
    def setup(self, game):
        self.g = game
        self.routes = {}
        self.buildings = set()
        self.adj = {c: [v for v in neighbors(c) if game.walkable(v)]
                    for c in game.cells if game.walkable(c)}
        self.cycle = 0
        self.banned = {}
        self.col_ids = {}

    def field(self, target):
        if target in self.routes:
            return self.routes[target]
        q = deque([target])
        steps = {target: 0}
        while q:
            pos = q.popleft()
            for n in self.adj.get(pos, ()):
                if n not in steps and n not in self.buildings:
                    steps[n] = steps[pos] + 1
                    q.append(n)
        self.routes[target] = steps
        return steps

    def act(self, o):
        g, cmd, bank = self.g, Commands(), o.crystal
        occupied = set(o.occupied()) | set(g.enemy_base_cells)
        bars = sorted(o.trainers(), key=lambda b: b.kind != 'castle')
        mines = o.my_buildings('collector')
        center = min(g.holy_cells, key=lambda c: (dist(c,g.my_base),g.norm(c)), default=g.enemy_base)
        live = {b.id:b.pos for b in mines}
        for bid,pos in self.col_ids.items():
            if bid not in live:
                self.banned[pos] = o.round + 65
        self.col_ids = live
        spot = None
        order = None
        if len(mines) < 5 and bank >= 65:
            spot = min(((c,ore) for c,ore in o.collector_spots()
                        if self.banned.get(c,0)<o.round and not any(dist(c,u.pos)<=4 for u in o.enemy_units())), key=lambda co:(dist(co[0],g.my_base),g.norm(co[0])),default=None)
        if not bars:
            order = 'barracks'
        elif spot and (len(mines)<2 or o.round>42):
            cmd.build('collector', *spot)
            occupied.add(spot[0])
            bank -= 65
        elif len(bars)<2 and o.round>30:
            order='barracks'
        elif o.upgraded and not o.my_buildings('castle') and bank>=240:
            order='castle'
        elif o.pop_cap<60 and o.pop_cap-o.pop<=8 and not o.trainers(False):
            order='barracks'
        elif len(bars)>=2 and not o.my_buildings('workshop') and o.round>50:
            order='workshop'
        elif not o.my_buildings('beacon') and o.round>65:
            order='beacon'
        elif len(bars)<3 and bank>270:
            order='barracks'
        save = 0
        if order:
            save = g.BUILDINGS[order]['cost']
            if bank>=save:
                near = bars[0].pos if order=='workshop' else center
                places = o.build_spots(order,near,24 if order=='workshop' else 1)
                if places:
                    c = min(places,key=lambda x: -sum(dist(x,b.pos)<=5 for b in bars))
                    cmd.build(order,c)
                    occupied.update(g.build_cells(order,c))
                    bank -= save
                save=0
        if not o.upgraded and o.upgrade_left is None and o.round>130 and len(o.units)>=10:
            save = g.rules['UPGRADE_COST']
            if bank>=save:
                cmd.upgrade()
                bank-=save
                save=0

        composition = Counter(u.kind for u in o.units)
        pattern = ['scout','shield','archer','archer','spear','medic','archer','shield','archer','sapper','archer','spear']
        if o.upgraded:
            pattern = ['knight','spear','ballista','archer','medic','shield','sapper','knight']
        room=o.pop_cap-o.pop
        for b in bars:
            if b.build_left or b.queue or room<=0:
                continue
            kind=pattern[self.cycle%len(pattern)]
            if kind=='scout' and (composition[kind]>=2 or not o.holy):
                kind='archer'
            if kind=='sapper' and not o.enemy_buildings() and composition[kind]:
                kind='shield'
            if bank-save>=g.UNITS[kind]['cost'] and o.can_train(b,kind)[0]:
                cmd.train(b,kind)
                self.cycle+=1
                bank-=g.UNITS[kind]['cost']
                room-=1

        buildings = set(g.enemy_base_cells) | {c for e in o.buildings+o.enemy_buildings() for c in e.cells}
        if buildings!=self.buildings:
            self.routes.clear()
            self.buildings=buildings
        sites=[s.cells[0] for s in o.holy if s.holder!=g.me]
        enemy=o.enemy_units()
        objects=o.enemy_buildings()
        focus=min(g.enemy_base_cells,key=lambda c:(dist(c,g.my_base),g.norm(c)))
        roads=self.field(focus)
        allies=[u for u in o.units if u.kind not in ('medic','scout','ballista')]
        taken=set()
        wanted={s.cells[0] for s in o.holy if s.holder==g.me}
        for u in sorted(o.units,key=lambda u:(u.kind!='scout',roads.get(u.pos,999),g.norm(u.pos))):
            target=focus
            if u.kind=='medic':
                if not allies:
                    continue
                friend=min(allies,key=lambda a:(dist(u.pos,a.pos)-min(6,(g.UNITS[a.kind]['hp']-a.hp)//15),
                                               roads.get(a.pos,999),g.norm(a.pos)))
                if dist(u.pos,friend.pos)<=2:
                    continue
                target=friend.pos
            elif u.in_range:
                hits=[o.by_id[i] for i in u.in_range]
                victim=min(hits,key=lambda e:(not(e.building and u.kind in ('sapper','ballista')),
                                               e.kind!='medic',e.hp,g.norm(e.pos)))
                cmd.attack(u,victim)
                continue
            elif u.kind=='scout' and sites:
                target=min(sites,key=lambda c:(c in taken,dist(c,u.pos),g.norm(c)))
                taken.add(target)
                if dist(target,u.pos)<=2:
                    continue
            elif u.kind=='sapper' and objects:
                obj=min(objects,key=lambda e:(edist(u.pos,e),g.norm(e.pos)))
                target=min(obj.cells,key=lambda c:(dist(c,u.pos),g.norm(c)))
            elif u.kind in ('archer','shield') and wanted and len(o.units)<14 and not enemy:
                target=min(wanted,key=lambda c:(dist(u.pos,c),g.norm(c)))
                if dist(u.pos,target)<=2:
                    continue
            elif enemy and u.kind!='sapper':
                close=min(enemy,key=lambda e:(dist(u.pos,e.pos),e.hp,g.norm(e.pos)))
                if dist(u.pos,close.pos)<=6:
                    target=close.pos
            elif sites and u.kind!='sapper' and o.round<140:
                target=min(sites,key=lambda c:(dist(c,u.pos),g.norm(c)))
                if dist(target,u.pos)<=2:
                    continue
            route=self.field(target) if target==focus or target in sites or target in buildings else None
            score=lambda c: route.get(c,999) if route else dist(c,target)
            at=u.pos
            path=[]
            for _ in range(g.UNITS[u.kind]['move']):
                dest=min((c for c in self.adj[at] if c not in occupied and c not in path),
                         key=lambda c:(score(c),c in g.swamps,g.norm(c)),default=None)
                if dest is None or score(dest)>score(at):
                    break
                path.append(dest)
                at=dest
                if at in g.swamps or dist(at,target)<=1:
                    break
            if path:
                cmd.step(u,path)
                occupied.discard(u.pos)
                occupied.update(path)
        cmd.think(f'争夺目标 {len(sites)} 处 · 医师 {composition["medic"]} · 工兵 {composition["sapper"]} · '
                  + ('积攒晶矿' if save else '持续增援'))
        return cmd
