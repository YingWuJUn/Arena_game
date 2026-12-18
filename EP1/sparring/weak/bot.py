"""Fixed opening and a single rally lane. No hidden information or resource bonuses."""
from arena_sdk import Commands, neighbors, dist, edist
from collections import deque


class Bot:
    def setup(self, game):
        self.g = game
        self.cycle = 0
        self.fields = {}

    def route(self, goal):
        if goal not in self.fields:
            q = deque([goal])
            field = {goal: 0}
            while q:
                c = q.popleft()
                for n in neighbors(c):
                    if n not in field and self.g.walkable(n):
                        field[n] = field[c] + 1
                        q.append(n)
            self.fields[goal] = field
        return self.fields[goal]

    def act(self, obs):
        g, cmd, budget = self.g, Commands(), obs.crystal
        bases = obs.trainers()
        occupied = obs.occupied() | set(g.enemy_base_cells)
        if not bases or (len(bases) < 2 and obs.round >= 90):
            spots = obs.build_spots('barracks', g.my_base, 1)
            if spots:
                cmd.build('barracks', spots[0])
                occupied.update(g.build_cells('barracks',spots[0]))
                budget -= g.BUILDINGS['barracks']['cost']
        elif len(obs.my_buildings('collector')) < 2:
            mine = min(obs.collector_spots(), key=lambda x: (dist(x[0],g.my_base),g.norm(x[0])), default=None)
            if mine:
                cmd.build('collector', *mine)
                occupied.add(mine[0])
                budget -= g.BUILDINGS['collector']['cost']

        cycle = ('spear','spear','shield','archer')
        room = obs.pop_cap-obs.pop
        for b in bases:
            kind = cycle[self.cycle % len(cycle)]
            if not b.queue and room and obs.can_train(b, kind)[0] and budget >= g.UNITS[kind]['cost']:
                cmd.train(b, kind)
                budget -= g.UNITS[kind]['cost']
                self.cycle += 1
                room -= 1

        goal = min(g.enemy_base_cells, key=lambda x:(dist(g.my_base,x),g.norm(x)))
        site = min(g.holy_cells, key=lambda x:(dist(g.my_base,x),g.norm(x)), default=goal)
        if obs.round <= 65:
            goal = site
        route = self.route(goal)
        for u in sorted(obs.units,key=lambda u:(route.get(u.pos,999),g.norm(u.pos))):
            if u.in_range or (goal==site and dist(u.pos,goal)<=1):
                continue
            step = min((c for c in neighbors(u.pos) if c in route and c not in occupied),
                       key=lambda c:(route[c],g.norm(c)), default=None)
            if step and route[step]<=route.get(u.pos,999):
                cmd.step(u,step)
                occupied.add(step)
                occupied.discard(u.pos)
        cmd.think('集中占领近侧圣地' if obs.round<=65 else '沿单一路线推进，兵营持续补员')
        return cmd
