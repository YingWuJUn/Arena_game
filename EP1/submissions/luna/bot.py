from arena_sdk import *
from collections import deque
import heapq


class Bot:
    """Economy into shrine control, then a protected ranged/siege advance."""

    def setup(self, game):
        self.game = game
        self.cells = game.cellset
        self.swamps = game.swamps
        self._heuristic_cache = {}
        self._field_cache = {}

    def _near_entity(self, cell, entity):
        cells = getattr(entity, 'cells', None) or [entity.pos]
        return min(dist(cell, x) for x in cells)

    def _reserved_ok(self, kind, cell, planned):
        radius = int(len(self.game.build_cells(kind, cell)) > 1)
        for old_kind, old_cell in planned:
            old_radius = int(len(self.game.build_cells(old_kind, old_cell)) > 1)
            gap = dist(cell, old_cell) - radius - old_radius
            if gap <= 0 or ((radius or old_radius) and gap <= 1):
                return False
        return True

    def _collector_choice(self, obs, planned, used_ores, home_only=False, candidate_spots=None):
        candidates = []
        spots = obs.collector_spots() if candidate_spots is None else candidate_spots
        for cell, ore in spots:
            if ore.id in used_ores or not self._reserved_ok('collector', cell, planned):
                continue
            dm = dist(ore.pos, self.game.my_base)
            de = dist(ore.pos, self.game.enemy_base)
            home = dm <= 7 and dm <= de
            if home_only and not home:
                continue
            own_build_dist = min((self._near_entity(cell, b) for b in obs.buildings
                                  if b.build_left == 0), default=99)
            # Take home mines first, then safe/near deposits that can start paying soon.
            key = (0 if home else 1, -de + dm, own_build_dist, dm, self.game.norm(cell), ore.id)
            candidates.append((key, cell, ore))
        if not candidates:
            return None
        _, cell, ore = min(candidates, key=lambda x: x[0])
        return cell, ore

    def _large_spot(self, obs, kind, planned, wanted_ores=()):
        spots = obs.build_spots(kind, near=self.game.my_base, limit=300)
        if not spots:
            return None
        ores = [o for o in obs.ores if o.collector_owner is None and o.id not in wanted_ores
                and (o.left is None or o.left > 0)]
        best = None
        for cell in spots:
            if not self._reserved_ok(kind, cell, planned):
                continue
            access = [dist(cell, o.pos) for o in ores]
            reachable = sum(1 for d in access if d <= 5)
            nearest = min(access, default=99)
            de = dist(cell, self.game.enemy_base)
            dm = dist(cell, self.game.my_base)
            # A new trainer is most valuable when it opens a cluster of unclaimed mines;
            # otherwise keep it near our side rather than exposing it at the front.
            key = (-reachable, nearest, 0 if de >= 12 else 1, dm, self.game.norm(cell))
            if best is None or key < best[0]:
                best = (key, cell)
        return best[1] if best else None

    def _plan_economy(self, obs, c):
        budget = obs.crystal
        planned = []
        used_ores = {b.ore for b in obs.my_buildings('collector') if b.ore is not None}
        collector_candidates = obs.collector_spots()
        owned_home = sum(1 for b in obs.my_buildings('collector')
                         if b.ore is not None and b.ore < len(obs.ores)
                         and dist(obs.ores[b.ore].pos, self.game.my_base) <= 7)
        # The two nearby mines repay their cost early and provide the initial production base.
        while owned_home < 2 and budget >= self.game.BUILDINGS['collector']['cost']:
            choice = self._collector_choice(obs, planned, used_ores, home_only=True,
                                            candidate_spots=collector_candidates)
            if choice is None:
                break
            cell, ore = choice
            c.build('collector', cell, ore)
            planned.append(('collector', cell))
            used_ores.add(ore.id)
            budget -= self.game.BUILDINGS['collector']['cost']
            owned_home += 1

        trainers = obs.trainers()
        if not trainers and budget >= self.game.BUILDINGS['barracks']['cost']:
            spot = self._large_spot(obs, 'barracks', planned, used_ores)
            if spot is not None:
                c.build('barracks', spot)
                planned.append(('barracks', spot))
                budget -= self.game.BUILDINGS['barracks']['cost']

        upgrade_ordered = False
        if (not obs.upgraded and obs.upgrade_left is None and obs.round < 430
                and budget >= self.game.rules['UPGRADE_COST']):
            c.upgrade()
            budget -= self.game.rules['UPGRADE_COST']
            upgrade_ordered = True

        # Every additional live mine is valuable over a long match; leave enough
        # liquidity to keep training, and don't delay the first technology order.
        reserve = 0 if obs.upgraded or upgrade_ordered else 110
        while budget >= self.game.BUILDINGS['collector']['cost'] + reserve:
            choice = self._collector_choice(obs, planned, used_ores, home_only=False,
                                            candidate_spots=collector_candidates)
            if choice is None:
                break
            cell, ore = choice
            c.build('collector', cell, ore)
            planned.append(('collector', cell))
            used_ores.add(ore.id)
            budget -= self.game.BUILDINGS['collector']['cost']

        # Build a forward trainer when expansion mines are outside current reach.
        free_ores = [o for o in obs.ores if o.collector_owner is None and o.id not in used_ores
                     and (o.left is None or o.left > 0)]
        has_accessible = self._collector_choice(obs, planned, used_ores, home_only=False,
                                                candidate_spots=collector_candidates) is not None
        live_trainers = len(trainers) + (1 if not trainers and planned and planned[-1][0] == 'barracks' else 0)
        pop_pressure = obs.pop >= obs.pop_cap - 2
        wants_frontier = bool(free_ores) and not has_accessible
        wants_capacity = pop_pressure and live_trainers < 3
        if (budget >= self.game.BUILDINGS['barracks']['cost']
                and live_trainers < 3 and (wants_frontier or wants_capacity)
                and not (not obs.upgraded and not upgrade_ordered and budget >= 250)):
            spot = self._large_spot(obs, 'barracks', planned, used_ores)
            if spot is not None:
                c.build('barracks', spot)
                planned.append(('barracks', spot))
                budget -= self.game.BUILDINGS['barracks']['cost']
                live_trainers += 1

        # Once technology is ready, a castle is both a strong defensive battery
        # and a faster trainer. Avoid spending the initial upgrade bankroll on it.
        if (obs.upgraded and not obs.my_buildings('castle') and budget >= 240
                and (obs.round > 55 or obs.income >= 9)):
            spot = self._large_spot(obs, 'castle', planned, used_ores)
            if spot is not None:
                c.build('castle', spot)
                planned.append(('castle', spot))
                budget -= 240

        # A nearby tower is a useful answer to an approaching raid, not an opening
        # expense. Towers choose the weakest visible attacker automatically.
        near_raid = any(dist(e.pos, self.game.my_base) <= 9 for e in obs.enemy_units())
        if near_raid and budget >= 110:
            tower_spots = obs.build_spots('tower', near=self.game.my_base, limit=100)
            tower_spots = [x for x in tower_spots if self._reserved_ok('tower', x, planned)]
            if tower_spots:
                at = min(tower_spots, key=lambda x: (dist(x, self.game.my_base),
                                                       self.game.norm(x)))
                c.build('tower', at)
                planned.append(('tower', at))
                budget -= 110
        return budget

    def _desired_unit(self, obs, counts, enemies):
        rules = self.game.rules
        nsites = len(obs.holy)
        scout_goal = min(2, nsites)
        if obs.round < 220 and counts.get('scout', 0) < scout_goal:
            return 'scout'
        enemy_counts = {}
        for e in enemies:
            if not e.building:
                enemy_counts[e.kind] = enemy_counts.get(e.kind, 0) + 1
        if obs.upgraded:
            knights = counts.get('knight', 0)
            spears = counts.get('spear', 0)
            if enemy_counts.get('knight', 0) >= 2 and spears < enemy_counts['knight'] * 2:
                return 'spear'
            if (enemy_counts.get('archer', 0) + enemy_counts.get('ballista', 0) >= 2
                    and knights < 5):
                return 'knight'
            if knights < 3:
                return 'knight'
            if counts.get('ballista', 0) < 2:
                return 'ballista'
            return 'knight'

        if enemy_counts.get('knight', 0) > counts.get('spear', 0) // 2:
            return 'spear'
        if enemy_counts.get('shield', 0) >= 2 and counts.get('spear', 0) < enemy_counts['shield']:
            return 'spear'
        if enemy_counts.get('archer', 0) >= 3 and counts.get('shield', 0) < 3:
            return 'shield'
        total = sum(counts.values())
        archers = counts.get('archer', 0)
        if archers < max(2, int(total * 0.55)):
            return 'archer'
        return 'spear'

    def _plan_training(self, obs, c, budget):
        counts = {k: 0 for k in self.game.UNITS}
        for u in obs.units:
            counts[u.kind] = counts.get(u.kind, 0) + 1
        for b in obs.trainers():
            for row in b.queue:
                if row:
                    counts[row[0]] = counts.get(row[0], 0) + 1
        enemies = obs.enemy_units()
        for b in obs.trainers(done=True):
            if len(b.queue) >= self.game.rules.get('QUEUE_MAX', 5):
                continue
            kind = self._desired_unit(obs, counts, enemies)
            cost = self.game.UNITS[kind]['cost']
            if budget < cost or obs.pop + sum(1 for _ in c.other if _.get('op') == 'train') + 1 > obs.pop_cap:
                continue
            c.train(b, kind)
            budget -= cost
            counts[kind] = counts.get(kind, 0) + 1
        return budget

    def _attack_orders(self, obs, c):
        enemies = {e.id: e for e in obs.enemies}
        focus = {}
        # Reserve enough projected damage to avoid wasting every unit on a target
        # that is already certain to die this volley.
        units = sorted(obs.units, key=lambda u: (len(u.in_range), u.id))
        for u in units:
            if u.kind == 'medic' or not u.in_range:
                continue
            options = [enemies[eid] for eid in u.in_range if eid in enemies]
            if not options:
                continue

            def score(e):
                dmg = self.game.damage(u.kind, e.kind)
                left = e.hp - focus.get(e.id, 0)
                effective = min(dmg, max(0, left))
                kill = 1 if 0 < left <= dmg else 0
                is_unit = not e.building
                danger = 2 if e.kind in ('knight', 'ballista', 'archer', 'sapper') and is_unit else 0
                siege = 2 if e.kind == 'base' and u.kind in ('ballista', 'sapper', 'knight') else 0
                return (left > 0, kill, is_unit, danger + siege, effective, -left,
                        -dist(u.pos, e.pos), -e.id)

            target = max(options, key=score)
            c.attack(u, target)
            focus[target.id] = focus.get(target.id, 0) + self.game.damage(u.kind, target.kind)

    def _site_assignments(self, obs):
        assigned = {}
        unavailable = set()
        for site in sorted(obs.holy, key=lambda s: (
                0 if s.holder != self.game.me or s.progress < 0 else 1, s.id)):
            cells = site.cells
            own_near = [u for u in obs.units if min(dist(u.pos, x) for x in cells) <= 2]
            enemy_near = [e for e in obs.enemy_units()
                          if min(dist(e.pos, x) for x in cells) <= 2]
            needed = max(0, len(enemy_near) + 1 - len(own_near))
            if not enemy_near and own_near:
                needed = 0
            if site.holder == self.game.me and site.progress >= 0 and own_near:
                needed = 0
            for _ in range(needed):
                candidates = [u for u in obs.units
                              if u.id not in unavailable and u.kind not in ('medic', 'ballista')]
                if not candidates:
                    break
                # Scouts are cheap, fast shrine runners; knights are next best when
                # the site is contested. Preserve low-health units for a safer rally.
                unit = min(candidates, key=lambda u: (
                    0 if u.kind == 'scout' else 1 if u.kind == 'knight' else 2,
                    min(dist(u.pos, x) for x in cells),
                    1 if u.hp * 3 < self.game.UNITS[u.kind]['hp'] else 0,
                    u.id))
                unavailable.add(unit.id)
                assigned[unit.id] = site
                own_near.append(unit)
        return assigned

    def _goal_for_enemy(self, u, enemy):
        g = self.game
        if u.kind == 'ballista':
            # If the base is not currently visible to any friendly vision source,
            # walk inside the ballista's own 4-cell vision instead of stopping at
            # range 5-6 with a target it cannot see.
            if getattr(enemy, 'kind', None) == 'base' and not hasattr(enemy, 'id'):
                low, high = 4, 4
            else:
                low, high = 4, 6
        elif u.kind == 'archer':
            low, high = 2, 3
        else:
            low = high = 1
        goals = set()
        for target_cell in (getattr(enemy, 'cells', None) or [enemy.pos]):
            for cell in cells_within(target_cell, high):
                d = self._near_entity(cell, enemy)
                if low <= d <= high and g.walkable(cell):
                    goals.add(cell)
        return goals

    def _astar(self, start, goals, blocked):
        if not goals:
            return []
        if start in goals:
            return []
        goals = goals.difference(blocked)
        if not goals:
            return []
        # Reuse a multi-source distance field for units sharing an objective.
        # Recomputing min(hex-distance) over every goal for every A* node was the
        # main source of worst-case 50 ms overruns in large armies.
        key = frozenset(goals)
        heuristic = self._heuristic_cache.get(key)
        if heuristic is None:
            heuristic = {g: 0 for g in goals}
            queue = deque(goals)
            while queue:
                cell = queue.popleft()
                nd = heuristic[cell] + 1
                for nxt in neighbors(cell):
                    if nxt in self.cells and nxt not in heuristic:
                        heuristic[nxt] = nd
                        queue.append(nxt)
            self._heuristic_cache[key] = heuristic

        frontier = [(heuristic.get(start, 0), 0, start)]
        came = {}
        best = {start: 0}
        closed = set()
        while frontier:
            _, cost, cell = heapq.heappop(frontier)
            if cell in closed or cost != best.get(cell):
                continue
            if cell in goals:
                path = [cell]
                while path[-1] != start:
                    path.append(came[path[-1]])
                path.reverse()
                return path[1:]
            closed.add(cell)
            for nxt in neighbors(cell):
                if nxt not in self.cells or nxt in blocked or not self.game.walkable(nxt):
                    continue
                nc = cost + (2 if nxt in self.swamps else 1)
                if nc < best.get(nxt, 10 ** 9):
                    best[nxt] = nc
                    came[nxt] = cell
                    heapq.heappush(frontier, (nc + heuristic.get(nxt, 0), nc, nxt))
        return []

    def _distance_field(self, goals, blocked):
        key = frozenset(goals)
        field = self._field_cache.get(key)
        if field is not None:
            return field
        field = {}
        frontier = []
        for cell in goals:
            if cell not in blocked and self.game.walkable(cell):
                field[cell] = 0
                heapq.heappush(frontier, (0, cell))
        while frontier:
            cost, cell = heapq.heappop(frontier)
            if cost != field.get(cell):
                continue
            # Reverse search: a predecessor pays the cost of entering this cell.
            step = 2 if cell in self.swamps else 1
            for prev in neighbors(cell):
                if prev in blocked or not self.game.walkable(prev):
                    continue
                nc = cost + step
                if nc < field.get(prev, 10 ** 9):
                    field[prev] = nc
                    heapq.heappush(frontier, (nc, prev))
        self._field_cache[key] = field
        return field

    def _move_unit(self, u, goals, obs, c, building_block, reserved,
                   unit_positions, enemy_positions):
        if not goals or u.in_range:
            return
        field = self._distance_field(goals, building_block)
        limit = 2 if u.kind in ('knight', 'scout') else 1
        chosen = []
        cur = u.pos
        for _ in range(limit):
            here = field.get(cur)
            candidates = []
            if here is not None:
                for nxt in neighbors(cur):
                    if (nxt in reserved
                            or (nxt in unit_positions and nxt != u.pos)
                            or nxt in enemy_positions or nxt in building_block
                            or not self.game.walkable(nxt)
                            or field.get(nxt, 10 ** 9) >= here):
                        continue
                    score = field[nxt] + (2 if nxt in self.swamps else 1)
                    candidates.append((score, self.game.norm(nxt), nxt))
            if not candidates:
                # A moving ally can occlude the cached shortest route. Use dynamic
                # A* only for these exceptional blocked-frontier cases.
                if not chosen:
                    blocked = (set(building_block) | unit_positions
                               | enemy_positions | reserved)
                    blocked.discard(u.pos)
                    path = self._astar(u.pos, goals, blocked)
                    if path:
                        for nxt in path[:limit]:
                            if nxt in reserved:
                                break
                            chosen.append(nxt)
                            reserved.add(nxt)
                            if nxt in self.swamps:
                                break
                break
            nxt = min(candidates)[2]
            chosen.append(nxt)
            reserved.add(nxt)
            cur = nxt
            if nxt in self.swamps:
                break
        if chosen:
            c.step(u, chosen)

    def act(self, obs):
        self._heuristic_cache.clear()
        self._field_cache.clear()
        c = Commands()
        budget = self._plan_economy(obs, c)
        self._plan_training(obs, c, budget)
        self._attack_orders(obs, c)

        site_assignment = self._site_assignments(obs)
        building_block = set(self.game.enemy_base_cells)
        for b in obs.buildings + [e for e in obs.enemies if e.building]:
            building_block.update(getattr(b, 'cells', [b.pos]))
        for e in obs.last_seen:
            if e.building:
                if e.kind == 'base':
                    building_block.update(self.game.enemy_base_cells)
                else:
                    building_block.update(self.game.build_cells(e.kind, e.pos))
        reserved = set()
        enemies = obs.enemy_units()
        unit_positions = {x.pos for x in obs.units}
        enemy_positions = {x.pos for x in enemies}

        for u in sorted(obs.units, key=lambda x: (0 if x.id in site_assignment else 1, x.id)):
            if u.kind == 'medic':
                # Moving cancels this turn's automatic heal. Reposition only when
                # nobody nearby needs treatment and the main force has advanced.
                injured = [x for x in obs.units if x.kind not in ('medic', 'ballista')
                           and x.hp < self.game.UNITS[x.kind]['hp']
                           and dist(u.pos, x.pos) <= 2]
                if injured or u.in_range:
                    continue
                comrades = [x for x in obs.units if x.kind not in ('medic', 'ballista')
                            and x.id != u.id]
                if comrades:
                    friend = min(comrades, key=lambda x: dist(u.pos, x.pos))
                    goals = set(cells_within(friend.pos, 2))
                    self._move_unit(u, goals, obs, c, building_block, reserved,
                                    unit_positions, enemy_positions)
                continue

            if u.in_range:
                continue
            if u.id in site_assignment:
                site = site_assignment[u.id]
                goals = set()
                for cell in site.cells:
                    goals.update(cells_within(cell, 2))
                goals = {x for x in goals if self.game.walkable(x)}
            else:
                # Engage nearby threats; otherwise converge on the enemy base.
                nearby = [e for e in enemies if dist(u.pos, e.pos) <= 9]
                if nearby:
                    target = min(nearby, key=lambda e: (
                        dist(u.pos, e.pos) - (2 if e.kind in ('knight', 'ballista') else 0),
                        e.hp, e.id))
                    goals = self._goal_for_enemy(u, target)
                    if u.target != target.id:
                        c.attack(u, target)
                else:
                    base_obj = type('Target', (), {'kind': 'base',
                                                   'pos': self.game.enemy_base,
                                                   'cells': self.game.enemy_base_cells})()
                    goals = self._goal_for_enemy(u, base_obj)
            self._move_unit(u, goals, obs, c, building_block, reserved,
                            unit_positions, enemy_positions)
        return c
