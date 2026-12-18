from arena_sdk import *
from collections import deque


class Bot:
    def setup(self, game):
        self.g = game
        self.walk = {c for c in game.cells if game.walkable(c)}
        self.nb = {c: [n for n in neighbors(c) if n in self.walk] for c in self.walk}
        self.sites = [s[0] for s in game.holy_sites]
        self.fields = {}
        self.field_round = -100
        self.site_assignment = {}
        self.build_failed = {}
        self.scouts_ordered = 0

    def field(self, goals, blocked):
        q = deque()
        d = {}
        for c in goals:
            if c in self.walk and c not in blocked and c not in d:
                d[c] = 0
                q.append(c)
        while q:
            p = q.popleft()
            v = d[p] + 1
            for n in self.nb[p]:
                if n not in d and n not in blocked:
                    d[n] = v
                    q.append(n)
        return d

    def building_spot(self, obs, kind, near, score=None):
        g = self.g
        cand = set()
        for b in obs.buildings:
            if b.build_left == 0:
                for p in b.cells:
                    cand.update(cells_within(p, 4))
        if score is None:
            score = lambda p: (dist(p, near), dist(p, g.enemy_base), g.norm(p))
        for p in sorted(cand, key=score):
            if self.build_failed.get((kind, p), 0) > obs.round:
                continue
            if obs.can_build(kind, p)[0]:
                return p
        return None

    def economy(self, obs, cmd):
        g = self.g
        money = obs.crystal
        pop = obs.pop
        for r in obs.failed():
            c = r.get('cmd', {})
            if c.get('op') == 'build' and c.get('at'):
                self.build_failed[(c.get('kind'), tuple(c['at']))] = obs.round + 25
        trainers = obs.trainers()
        ready = [b for b in trainers if not b.build_left]
        barracks = [b for b in trainers if b.kind == 'barracks']
        collectors = obs.my_buildings('collector')
        towers = obs.my_buildings('tower')
        enemies = obs.enemy_units()
        nearhome = [e for e in enemies if dist(e.pos, g.my_base) <= 13]

        # A single building per turn keeps the SDK's placement check accurate.
        kind = None
        target = g.my_base
        if g.theme == 'bastion' and obs.round == 1:
            pass
        elif len(trainers) == 0:
            kind = 'barracks'
        elif not towers and money >= 110 and (nearhome or obs.round >= 60):
            kind = 'tower'
            target = min(nearhome, key=lambda e: dist(e.pos, g.my_base)).pos if nearhome else g.enemy_base
        elif len(collectors) < 2 and obs.round < 200 and money >= 65:
            kind = 'collector'
        elif len(trainers) < 2 and money >= 60 and obs.round >= 13:
            kind = 'barracks'
        elif obs.pop >= obs.pop_cap - 3 and obs.pop_cap < 60 and money >= 60:
            kind = 'barracks'
        elif obs.upgraded and len(obs.my_buildings('castle')) < 1 and money >= 300:
            kind = 'castle'
            target = g.enemy_base
        elif len(trainers) < 3 and obs.round > 70 and money >= 120:
            kind = 'barracks'
        elif (len(collectors) < 4 and obs.round < 170 and not nearhome
              and money >= (65 if g.theme == 'bastion' else 100)):
            kind = 'collector'

        if kind == 'collector':
            spots = obs.collector_spots()
            if spots:
                p, ore = min(spots, key=lambda x: (dist(x[1].pos, g.my_base), dist(x[0], g.enemy_base)))
                cmd.build('collector', p, ore)
                money -= 65
        elif kind and money >= g.BUILDINGS[kind]['cost']:
            if kind == 'tower':
                if nearhome:
                    score = lambda p: (abs(dist(p, target) - 7) + dist(p, g.my_base) * 0.1, g.norm(p))
                else:
                    score = lambda p: (dist(p, g.enemy_base) + dist(p, g.my_base) * 0.4, g.norm(p))
            elif kind == 'castle':
                score = lambda p: (dist(p, target), dist(p, g.my_base), g.norm(p))
            else:
                score = lambda p: (dist(p, g.enemy_base) + 0.25 * dist(p, g.my_base), g.norm(p))
            spot = self.building_spot(obs, kind, target, score)
            if spot is not None:
                cmd.build(kind, spot)
                money -= g.BUILDINGS[kind]['cost']

        if not obs.upgraded and obs.upgrade_left is None and obs.round > 80 and money >= 370 and not nearhome:
            cmd.upgrade()
            money -= 320

        # Keep queues short so we retain flexibility and do not lock all capital.
        reserve_tower = not towers and obs.round >= 60 and money < 110 and pop >= 5
        counts = {}
        for u in obs.units:
            counts[u.kind] = counts.get(u.kind, 0) + 1
        for bb in ready:
            for q in bb.queue:
                counts[q[0]] = counts.get(q[0], 0) + 1
        reserve_collector = (g.theme == 'bastion' and len(collectors) < 4
                             and obs.round < 150 and money < 65 and not nearhome)
        reserve_knight = (obs.upgraded and money < 80 and counts.get('knight', 0) < 3
                          and not nearhome and pop >= 4 and len(collectors) >= 2)
        siege_plan = (g.theme == 'bastion' and obs.round >= 30
                      and not nearhome and len(collectors) >= 3 and pop >= 5
                      and counts.get('ballista', 0) == 0)
        reserve_ballista = siege_plan and money < 130
        for b in sorted(ready, key=lambda x: (len(x.queue), x.kind != 'castle')):
            if reserve_tower or reserve_collector or reserve_knight or reserve_ballista:
                break
            if len(b.queue) >= 2 or pop >= obs.pop_cap:
                continue
            if siege_plan and money >= 130:
                unit = 'ballista'
            elif obs.upgraded and money >= 80 and counts.get('knight', 0) < max(4, pop * 0.55):
                unit = 'knight'
            elif self.scouts_ordered < 1 and obs.round < 60 and not nearhome:
                unit = 'scout'
            elif counts.get('medic', 0) < 1 and pop >= 9 and not nearhome:
                unit = 'medic'
            elif sum(e.kind == 'knight' for e in enemies) >= 2 and counts.get('spear', 0) < max(2, pop // 3):
                unit = 'spear'
            elif counts.get('shield', 0) < max(1, pop // (3 if g.theme in ('plain', 'swamp') else 4)):
                unit = 'shield'
            else:
                unit = 'archer'
            price = g.UNITS[unit]['cost']
            if money >= price:
                cmd.train(b, unit)
                money -= price
                pop += 1
                counts[unit] = counts.get(unit, 0) + 1
                if unit == 'ballista':
                    siege_plan = False
                if unit == 'scout':
                    self.scouts_ordered += 1

    def act(self, obs):
        g = self.g
        cmd = Commands()
        if obs.round == 1:
            self.scouts_ordered = sum(u.kind == 'scout' for u in obs.units)
        self.economy(obs, cmd)
        units = obs.units
        enemies = obs.enemies
        enemyunits = [e for e in enemies if not e.building]
        eindex = {e.id: e for e in enemies}
        blocked = set(g.my_base_cells) | set(g.enemy_base_cells)
        for b in obs.buildings:
            blocked.update(b.cells)
        for e in enemies:
            if e.building:
                blocked.update(e.cells)
        for e in obs.last_seen:
            if e.building:
                blocked.update(e.cells)
        if obs.round - self.field_round >= 5:
            self.fields = {}
            for h in obs.holy:
                goals = set()
                for p in h.cells:
                    goals.update(cells_within(p, 2))
                self.fields[h.id] = self.field(goals, blocked)
            self.fields[-1] = self.field(
                [p for c in g.enemy_base_cells for p in neighbors(c)], blocked)
            self.field_round = obs.round

        # Reserve a small number of units for each uncaptured or threatened site.
        assigned = {}
        remaining = set(u.id for u in units if u.kind != 'medic')
        unitmap = {u.id: u for u in units}
        site_by_id = {h.id: h for h in obs.holy}
        site_enemies = {h.id: sum(1 for e in enemyunits if min(dist(e.pos, c) for c in h.cells) <= 3)
                        for h in obs.holy}
        # A scout keeps its destination until the site is captured or it becomes unsafe.
        for u in units:
            if u.kind != 'scout':
                continue
            sid = self.site_assignment.get(u.id)
            if sid not in site_by_id or site_by_id[sid].progress == 10 or site_enemies[sid]:
                candidates = [h for h in obs.holy if h.progress < 10 and not site_enemies[h.id]
                              and h.id not in assigned.values()]
                if candidates:
                    sid = min(candidates, key=lambda h: (
                        self.fields.get(h.id, {}).get(u.pos, 999) - max(0, h.progress), h.id)).id
                    self.site_assignment[u.id] = sid
                else:
                    sid = None
                    self.site_assignment.pop(u.id, None)
            if sid is not None:
                assigned[u.id] = sid
                remaining.discard(u.id)
        sites = sorted(obs.holy, key=lambda h: (h.progress == 10, h.progress < 0, -h.progress, h.id))
        for h in sites:
            enemy_near = sum(1 for e in enemyunits if min(dist(e.pos, c) for c in h.cells) <= 4)
            needed = (1 if h.progress < 10 else 0)
            if enemy_near:
                needed = min(5, enemy_near + 1)
            if h.progress == 10 and not enemy_near:
                needed = 0
            needed = max(0, needed - sum(sid == h.id for sid in assigned.values()))
            field = self.fields.get(h.id, {})
            picks = sorted((unitmap[i] for i in remaining),
                           key=lambda u: (field.get(u.pos, 999) - (5 if u.kind == 'scout' and not enemy_near else 0)
                                          + (6 if u.kind == 'scout' and enemy_near else 0), u.id))
            for u in picks[:needed]:
                assigned[u.id] = h.id
                remaining.remove(u.id)

        # Resolve moves front-to-back and reserve both steps, avoiding friendly collisions.
        occupied = {u.pos for u in units} | {e.pos for e in enemyunits}
        reserved1, reserved2 = set(), set()
        moved_away = set()
        incoming_damage = {}
        ordered = sorted(units, key=lambda u: (min(dist(u.pos, x) for x in self.sites), u.id))
        for u in ordered:
            inrange = [eindex[i] for i in u.in_range if i in eindex]
            scout_mission = (u.kind == 'scout' and u.id in assigned
                             and self.fields.get(assigned[u.id], {}).get(u.pos, 999) > 0)
            if scout_mission:
                inrange = []
            if u.kind != 'medic' and inrange and (u.kind != 'ballista' or u.can_fire):
                def attack_score(e):
                    dmg = g.damage(u.kind, e.kind)
                    left = e.hp - incoming_damage.get(e.id, 0)
                    if left <= 0:
                        return -1000
                    score = dmg * 0.6 + min(dmg, left) * 0.4
                    if not e.building:
                        score += 25
                        if e.kind in ('ballista', 'medic', 'sapper'):
                            score += 12
                        score += 15 * min(1, dmg / max(1, left))
                        if u.kind == 'ballista':
                            score += 35 + (15 if e.kind == 'ballista' else 0)
                            score += 11 * sum(1 for v in enemyunits if v.id != e.id and dist(v.pos, e.pos) == 1)
                    elif u.kind in ('ballista', 'sapper'):
                        score += 20
                        if e.kind == 'base':
                            score += 20
                    return score
                target = max(inrange, key=attack_score)
                cmd.attack(u, target)
                incoming_damage[target.id] = incoming_damage.get(target.id, 0) + g.damage(u.kind, target.kind)
                continue
            if u.kind == 'ballista' and inrange and not u.can_fire:
                continue
            if u.kind == 'medic':
                injured = [v for v in units if v.kind not in ('medic', 'ballista') and v.hp < g.UNITS[v.kind]['hp']]
                if any(dist(u.pos, v.pos) <= 2 for v in injured):
                    continue
                targetpos = min(injured or [v for v in units if v.id != u.id], key=lambda v: dist(u.pos, v.pos), default=None)
                goal = targetpos.pos if targetpos else g.my_base
                field = None
            else:
                # Nearby enemy units take priority, especially incursions into our base.
                nearby = [] if scout_mission else [e for e in enemyunits if dist(e.pos, u.pos) <= 8]
                if nearby:
                    target = min(nearby, key=lambda e: (dist(u.pos, e.pos), e.hp))
                    if g.theme == 'plain' and u.kind == 'archer' and dist(u.pos, target.pos) >= 4:
                        friendly = sum(1 for v in units if v.kind not in ('medic', 'scout')
                                       and dist(v.pos, target.pos) <= 6)
                        hostile = sum(1 for e in enemyunits if e.kind not in ('medic', 'scout')
                                      and dist(e.pos, target.pos) <= 6)
                        if hostile > friendly + 1 and dist(target.pos, g.my_base) > 10:
                            continue
                    goal = target.pos
                    field = None
                else:
                    sid = assigned.get(u.id)
                    if sid is None:
                        uncaptured = [h for h in obs.holy if h.progress < 10]
                        if uncaptured:
                            sid = min(uncaptured, key=lambda h: self.fields.get(h.id, {}).get(u.pos, 999)).id
                        else:
                            sid = -1
                    field = self.fields.get(sid, {})
                    goal = g.enemy_base if sid == -1 else self.sites[sid]
                    if sid != -1 and field.get(u.pos, 999) == 0:
                        continue

            curdist = field.get(u.pos, 999) if field else dist(u.pos, goal)
            path = []
            current = u.pos
            speed = g.UNITS[u.kind]['move']
            for stepno in range(speed):
                opts = []
                for n in self.nb.get(current, ()):
                    if n in blocked or (n in occupied and n not in moved_away):
                        continue
                    if n in (reserved1 if stepno == 0 else reserved2):
                        continue
                    dv = field.get(n, 999) if field else dist(n, goal)
                    if dv > curdist:
                        continue
                    # Avoid wandering into a fortress without a reason.
                    danger = sum(1 for e in enemies if e.building and e.kind in ('tower', 'castle')
                                 and e.build_left == 0 and edist(n, e) <= 5)
                    opts.append((dv + danger * 1.5, dv, g.norm(n), n))
                if not opts:
                    break
                _, dv, _, nxt = min(opts)
                if dv == curdist and stepno == 0 and u.kind != 'knight':
                    break
                path.append(nxt)
                (reserved1 if stepno == 0 else reserved2).add(nxt)
                current, curdist = nxt, dv
                if nxt in g.swamps:
                    break
            if path:
                if len(path) == 1:
                    reserved2.add(path[0])
                moved_away.add(u.pos)
                cmd.step(u, path)
        return cmd
