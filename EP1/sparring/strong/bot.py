"""Public benchmark opponent. Reads only the contestant SDK and visible observations."""
from collections import Counter, deque
from arena_sdk import Commands, dist, edist, neighbors


class Bot:
    def setup(self, game):
        self.g = game
        self.adj = {c: [v for v in neighbors(c) if game.walkable(v)]
                    for c in game.cells if game.walkable(c)}
        self.walls = set()
        self.fields = {}
        self.avoid = {}
        self.mines = {}
        self.retry = 0
        self.saving = None

    def route(self, goals):
        key = tuple(goals)
        if key not in self.fields:
            field = dict.fromkeys(key, 0)
            q = deque(key)
            while q:
                x = q.popleft()
                for y in self.adj.get(x, ()):
                    if y not in field and y not in self.walls:
                        field[y] = field[x]+1
                        q.append(y)
            self.fields[key] = field
        return self.fields[key]

    def act(self, o):
        g, cmd, bank = self.g, Commands(), o.crystal
        army, buildings = o.enemy_units(), o.enemy_buildings()
        trainers = sorted(o.trainers(), key=lambda b:(b.kind!='castle',dist(b.pos,g.enemy_base)))
        sites = [s.cells[0] for s in o.holy if s.holder != g.me]
        front = min(g.holy_cells, key=lambda c:(dist(c,g.my_base)+dist(c,g.enemy_base),
                    dist(c,g.my_base),g.norm(c)), default=g.enemy_base)
        danger = [u for u in army if dist(u.pos,g.my_base)<=10]
        mines = {b.id:b.pos for b in o.my_buildings('collector') if o.ores[b.ore].left != 0}
        for i,x in self.mines.items():
            if i not in mines:
                self.avoid[x] = o.round+60
        self.mines = mines
        for result in o.failed():
            if result['cmd']['op']=='build':
                self.avoid[tuple(result['cmd']['at'])] = o.round+40
        walls = set(g.enemy_base_cells) | {c for b in o.buildings+buildings for c in b.cells}
        occupied = o.occupied() | walls
        # Reserve resources until a tech timing or forward castle is affordable.
        if danger and len(o.units)<8:
            self.saving = None
        elif not self.saving and len(trainers)>=2 and len(o.units)>=8:
            if not o.upgraded and o.upgrade_left is None and o.round>=83:
                self.saving = 'upgrade'
            elif o.upgraded and not o.my_buildings('castle') and o.round>=max(100,self.retry):
                self.saving = 'castle'

        spot = None
        if bank>=65 and len(mines)<5:
            spot = min(((c,v) for c,v in o.collector_spots() if self.avoid.get(c,0)<o.round
                        and not any(dist(c,e.pos)<5 for e in army)),
                       key=lambda cv:(dist(g.my_base,cv[0]),dist(front,cv[0]),g.norm(cv[0])),default=None)
        kind = None
        if not trainers:
            kind = 'barracks'
        elif self.saving == 'upgrade':
            if bank>=g.rules['UPGRADE_COST']:
                cmd.upgrade()
                bank -= g.rules['UPGRADE_COST']
                self.saving = None
        elif self.saving:
            kind = self.saving
        elif spot and (len(mines)<2 or o.round>32):
            cmd.build('collector',*spot)
            occupied.add(spot[0])
            walls.add(spot[0])
            bank -= 65
        elif (len(trainers)<2 and o.round>=21) or (o.pop_cap<60 and o.pop>=o.pop_cap-5 and not o.trainers(False)):
            kind = 'barracks'
        elif len(trainers)>=2 and bank>=145 and not o.my_buildings('workshop'):
            kind = 'workshop'
        elif bank>=190 and len(trainers)<4:
            kind = 'barracks'
        if kind and bank>=g.BUILDINGS[kind]['cost']:
            near = trainers[0].pos if kind=='workshop' else front
            spots = [c for c in o.build_spots(kind,near,20) if self.avoid.get(c,0)<o.round]
            if spots:
                def value(c):
                    bonus = 5*sum(dist(b.pos,c)<=5 for b in trainers) if kind=='workshop' else 0
                    return dist(c,near) + 4*sum(dist(c,e.pos)<5 for e in army) - bonus
                at = min(spots,key=value)
                cmd.build(kind,at)
                walls.update(g.build_cells(kind,at))
                occupied.update(g.build_cells(kind,at))
                bank -= g.BUILDINGS[kind]['cost']
            elif kind=='castle':
                self.retry = o.round+20
            if self.saving == kind:
                self.saving = None

        count = Counter(u.kind for u in o.units)
        count.update(k for b in trainers for k,_ in b.queue)
        forts = [b for b in buildings if b.kind in ('castle','tower')]
        room = o.pop_cap-o.pop
        for b in trainers:
            if self.saving or not room or b.build_left or (b.queue and (b.kind!='castle' or b.pending_work>2)):
                continue
            if sites and not count['scout'] and o.round<80:
                k = 'scout'
            elif count['spear']<sum(e.kind=='knight' for e in army):
                k = 'spear'
            elif o.upgraded and forts and count['ballista']<2 and len(o.units)>5:
                k = 'ballista'
            elif o.upgraded and count['knight']*3<=count['archer']:
                k = 'knight'
            elif count['shield']*3<count['archer'] and not o.upgraded:
                k = 'shield'
            elif count['medic']*10+7<len(o.units):
                k = 'medic'
            else:
                k = 'archer'
            if bank>=g.UNITS[k]['cost'] and o.can_train(b,k)[0]:
                cmd.train(b,k)
                count[k]+=1
                room-=1
                bank-=g.UNITS[k]['cost']
        if walls!=self.walls:
            self.fields.clear()
            self.walls=walls
        towards = self.route(g.enemy_base_cells)
        assignments, damage = Counter(), Counter()
        escort = [u for u in o.units if u.kind not in ('medic','scout','ballista')]
        for u in sorted(o.units,key=lambda u:(u.kind!='scout',towards.get(u.pos,999),g.norm(u.pos))):
            route = towards
            goal = None
            if u.kind=='medic':
                if not escort:
                    continue
                ally=min(escort,key=lambda a:(dist(u.pos,a.pos)-min(5,(g.UNITS[a.kind]['hp']-a.hp)//15),
                                               towards.get(a.pos,999),g.norm(a.pos)))
                if dist(u.pos,ally.pos)<=2 and ally.hp<g.UNITS[ally.kind]['hp']:
                    continue
                goal=ally.pos
            elif u.in_range:
                def priority(e):
                    hp=e.hp-damage[e.id]
                    hit=g.damage(u.kind,e.kind)
                    return (hp<=0,not(e.building and u.kind in ('ballista','sapper')),
                            e.building and e.kind!='base',hp>hit,e.kind not in ('ballista','archer','medic'),
                            hp/max(hit,1),g.norm(e.pos))
                target=min((o.by_id[i] for i in u.in_range),key=priority)
                cmd.attack(u,target)
                if u.can_fire:
                    damage[target.id]+=g.damage(u.kind,target.kind)
                continue
            elif u.kind=='scout' and sites:
                goal=min(sites,key=lambda c:(dist(c,u.pos),g.norm(c)))
                assignments[goal]+=1
                if dist(u.pos,goal)<=2:
                    continue
                route=self.route([goal])
            else:
                nearest=min(army,key=lambda e:(dist(u.pos,e.pos),e.hp,g.norm(e.pos)),default=None)
                if nearest and dist(u.pos,nearest.pos)<=6:
                    goal=nearest.pos
                elif danger:
                    goal=min(danger,key=lambda e:dist(e.pos,g.my_base)).pos
                elif buildings and (u.kind in ('sapper','ballista') or not sites or len(o.units)>12):
                    target=min(buildings,key=lambda e:(edist(u.pos,e),e.hp,g.norm(e.pos)))
                    route=self.route(target.cells)
                elif sites:
                    goal=min(sites,key=lambda c:(dist(c,u.pos)+assignments[c]*3,g.norm(c)))
                    assignments[goal]+=1
                    if dist(u.pos,goal)<=2:
                        continue
                    route=self.route([goal])
                if u.kind in ('archer','medic') and count['ballista'] and any(edist(u.pos,f)==6 for f in forts):
                    continue
            def score(c):
                return dist(c,goal) if goal and route is towards else route.get(c,999)
            at,path=u.pos,[]
            for _ in range(g.UNITS[u.kind]['move']):
                n=min((c for c in self.adj[at] if c not in occupied and c not in path),
                      key=lambda c:(score(c),c in g.swamps,g.norm(c)),default=None)
                if n is None or score(n)>score(at):
                    break
                path.append(n)
                at=n
                if at in g.swamps or score(at)<=1:
                    break
            if path:
                cmd.step(u,path)
                occupied.discard(u.pos)
                occupied.update(path)
        phase = {'castle':'储备前线城堡','upgrade':'储备二本'}.get(self.saving,
                 '回援基地' if danger else '分兵夺点' if sites else '集中推进')
        cmd.think(f'{phase} · 在采 {len(mines)} 矿 · 敌方可见 {len(army)} 人 · 己方控制 {len(o.holy)-len(sites)} 处')
        return cmd
