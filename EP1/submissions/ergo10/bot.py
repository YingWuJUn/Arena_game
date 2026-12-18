from arena_sdk import *
import time
import traceback
from collections import deque, Counter


class Bot:
    # ---------------------------------------------------------------- setup
    def setup(self, game):
        self.g = game
        self.me = game.me
        self.walk = set(game.cells) - set(game.obstacles) - set(game.ore_cells)
        self.static_block = set(game.obstacles) | set(game.ore_cells)
        self.nbr_all = {c: [n for n in neighbors(c) if n in self.walk] for c in game.cells}
        self.home_ores = [o for o in game.ore_cells if dist(o, game.my_base) <= 5]
        self.enemy_base_set = set(game.enemy_base_cells)
        self.my_base_set = set(game.my_base_cells)
        self.holy_cells = [set(s) for s in game.holy_sites]
        self.mode = 'gather'
        self.runner_ids = set()
        self.runner_site = {}
        self.enemy_base_id = None
        self.last_positions = {}
        self.rally = None
        self.think_txt = ''
        self.scout_count = 0
        self.want_upgrade = False
        self.barracks_builds = 0
        self.last_barracks_round = -99
        self.cmd_pos = None
        self.cmd_mode = None
        self.army_site = None
        self.runner_retreat = {}
        self.rush = False
        self.simple = True
        self.max_runners = 1

    # ---------------------------------------------------------------- fields
    def bfs(self, sources, passable):
        d = {}
        dq = deque()
        for s in sources:
            s = tuple(s)
            if s not in d:
                d[s] = 0
                dq.append(s)
        while dq:
            c = dq.popleft()
            nd = d[c] + 1
            for n in self.nbr_all.get(c, ()):
                if n not in d and n in passable:
                    d[n] = nd
                    dq.append(n)
        return d

    def compute_fields(self, obs):
        blocked = set(self.static_block)
        for b in obs.buildings:
            blocked.update(b.cells)
        for e in obs.enemies:
            if e.building:
                blocked.update(e.cells)
        passable = self.walk - blocked
        # sources may be buildings; always seed them
        ef = self.bfs(self.g.enemy_base_cells, passable)
        hf = self.bfs(self.g.my_base_cells, passable)
        return passable, ef, hf

    def compute_rally(self, hf, ef):
        best = None
        bk = None
        for c in self.walk:
            h = hf.get(c)
            e = ef.get(c)
            if h is None or e is None:
                continue
            if 6 <= h <= 10:
                k = (e, h, self.g.norm(c))
                if bk is None or k < bk:
                    bk = k
                    best = c
        if best is None:
            # fallback: any walkable cell closest to enemy
            best = min(self.walk, key=lambda c: ef.get(c, 9999))
        return best

    # ---------------------------------------------------------------- helpers
    def update_commander(self, obs, army, passable, field):
        if self.mode != self.cmd_mode:
            self.cmd_mode = self.mode
            self.cmd_pos = None
        if self.mode == 'defend':
            self.cmd_pos = None
            return
        if self.mode == 'gather':
            self.cmd_pos = self.rally
        if self.cmd_pos is not None and self.cmd_pos not in passable:
            old = self.cmd_pos
            near = [c for c in passable if dist(c, old) <= 2]
            self.cmd_pos = min(near, key=lambda c: dist(c, old)) if near else self.rally
        if self.cmd_pos is None:
            if army:
                cq = sum(u.pos[0] for u in army) // len(army)
                cr = sum(u.pos[1] for u in army) // len(army)
                near = sorted(passable, key=lambda c: (dist(c, (cq, cr)), self.g.norm(c)))
                self.cmd_pos = near[0] if near else self.rally
            else:
                self.cmd_pos = self.rally
        if not army:
            return
        near_count4 = sum(1 for u in army if dist(u.pos, self.cmd_pos) <= 4)
        cohesive4 = near_count4 >= min(len(army), 6)
        enemy_near6 = any(dist(e.pos, self.cmd_pos) <= 6 for e in obs.enemy_units())
        if enemy_near6 and not cohesive4:
            cq = sum(u.pos[0] for u in army) // len(army)
            cr = sum(u.pos[1] for u in army) // len(army)
            self.cmd_pos = min(passable, key=lambda c: (dist(c, (cq, cr)), self.g.norm(c)))
            return
        near_count = sum(1 for u in army if dist(u.pos, self.cmd_pos) <= 5)
        cohesive = near_count >= min(len(army), 6)
        enemy_near = any(dist(e.pos, self.cmd_pos) <= 3 for e in obs.enemy_units())
        in_combat = enemy_near or any(u.in_range and dist(u.pos, self.cmd_pos) <= 8 for u in army)
        if cohesive and not in_combat:
            d0 = field.get(self.cmd_pos)
            if d0 is None:
                return
            best = self.cmd_pos
            bd = d0
            for n in self.nbr_all.get(self.cmd_pos, ()):
                if n not in passable:
                    continue
                d = field.get(n)
                if d is not None and d < bd:
                    bd = d
                    best = n
            self.cmd_pos = best

    def try_build(self, obs, cmds, kind, near, budget):
        cost = self.g.BUILDINGS[kind]['cost']
        if budget < cost:
            return False
        spots = obs.build_spots(kind, near=near, limit=3)
        for cell in spots:
            cmds.build(kind, cell)
            return True
        return False

    def try_collector(self, obs, cmds, budget, home_only, used_ores):
        if budget < self.g.BUILDINGS['collector']['cost']:
            return False
        spots = obs.collector_spots()
        cand = []
        for cell, ore in spots:
            if ore.id in used_ores:
                continue
            d = dist(ore.pos, self.g.my_base)
            if home_only and d > 5:
                continue
            if not home_only:
                if d <= 5:
                    continue
                if dist(ore.pos, self.g.enemy_base) < 8:
                    continue
            cand.append((d, dist(cell, self.g.my_base), self.g.norm(cell), cell, ore))
        if not cand:
            return False
        cand.sort()
        _, _, _, cell, ore = cand[0]
        cmds.build('collector', cell, ore=ore)
        used_ores.add(ore.id)
        return True

    def count_buildings(self, obs, kind):
        return sum(1 for b in obs.buildings if b.kind == kind)

    # ---------------------------------------------------------------- economy
    def neutral_collector_available(self, obs):
        for cell, ore in obs.collector_spots():
            d = dist(ore.pos, self.g.my_base)
            if d > 5 and dist(ore.pos, self.g.enemy_base) >= 8:
                return True
        return False

    def build_barracks(self, obs, cmds, budget):
        g = self.g
        # if the front is hot, rebuild at home instead of feeding the enemy
        hot = any(dist(e.pos, b.pos) <= 10 for e in obs.enemy_units()
                  for b in obs.my_buildings('barracks'))
        near = g.my_base if hot else g.enemy_base
        if self.try_build(obs, cmds, 'barracks', near, budget):
            self.barracks_builds += 1
            self.last_barracks_round = obs.round
            return True
        return False

    def do_builds(self, obs, cmds, budget):
        g = self.g
        r = obs.round
        used_ores = set()
        for b in obs.my_buildings('collector'):
            if getattr(b, 'ore', None) is not None:
                used_ores.add(b.ore)
        nbarr = self.count_buildings(obs, 'barracks')
        ncol = self.count_buildings(obs, 'collector')
        ntower = self.count_buildings(obs, 'tower')
        nworkshop = self.count_buildings(obs, 'workshop')
        home_col = sum(1 for b in obs.my_buildings('collector') if dist(b.pos, g.my_base) <= 6)
        reserve = 30 if r < 25 else 60

        # opening: first barracks on plain/swamp
        if nbarr == 0 and self.barracks_builds == 0 and budget >= g.BUILDINGS['barracks']['cost']:
            if self.build_barracks(obs, cmds, budget):
                budget -= g.BUILDINGS['barracks']['cost']
            return cmds, budget

        # two home collectors
        if home_col < 2:
            if self.try_collector(obs, cmds, budget, True, used_ores):
                budget -= g.BUILDINGS['collector']['cost']
            return cmds, budget

        # second barracks, forward (r18 target)
        if r >= 18 and nbarr < 2 and self.barracks_builds < 2 and budget >= g.BUILDINGS['barracks']['cost']:
            if self.build_barracks(obs, cmds, budget):
                budget -= g.BUILDINGS['barracks']['cost']
            return cmds, budget

        # tech up once the first army is on the map; while saving, skip other projects
        if (False and not self.want_upgrade and g.theme == 'guild' and nbarr >= 2 and r >= 46
                and obs.pop >= 6 and not obs.upgraded and obs.upgrade_left is None):
            self.want_upgrade = True
        if (not self.want_upgrade and g.theme in ('plain', 'swamp') and nbarr >= 2
                and r >= 150 and obs.pop >= 10 and obs.income >= 13
                and not obs.upgraded and obs.upgrade_left is None):
            self.want_upgrade = True
        if self.want_upgrade and not obs.upgraded and obs.upgrade_left is None:
            if obs.base is not None and obs.base.hp < 400:
                self.want_upgrade = False
            else:
                if budget >= g.rules['UPGRADE_COST']:
                    cmds.upgrade()
                    budget -= g.rules['UPGRADE_COST']
                return cmds, budget

        # neutral collectors (lean: army first)
        if r >= 90 and ncol < 4 and budget >= g.BUILDINGS['collector']['cost'] + 100:
            if self.try_collector(obs, cmds, budget, False, used_ores):
                budget -= g.BUILDINGS['collector']['cost']
                return cmds, budget

        # third barracks
        if r >= 55 and nbarr < 3 and self.barracks_builds < 4 and budget >= g.BUILDINGS['barracks']['cost'] + 40:
            if self.build_barracks(obs, cmds, budget):
                budget -= g.BUILDINGS['barracks']['cost']
                nbarr += 1
            return cmds, budget

        # defensive tower if threatened
        threatened = any(dist(e.pos, g.my_base) <= 10 for e in obs.enemy_units())
        if threatened and ntower < 1 and budget >= g.BUILDINGS['tower']['cost'] + reserve:
            if self.try_build(obs, cmds, 'tower', g.enemy_base, budget):
                budget -= g.BUILDINGS['tower']['cost']
            return cmds, budget

        # workshop behind the production line
        if r >= 140 and nbarr >= 3 and nworkshop < 1 and budget >= g.BUILDINGS['workshop']['cost'] + reserve:
            if self.try_build(obs, cmds, 'workshop', self.rally or g.my_base, budget):
                budget -= g.BUILDINGS['workshop']['cost']
            return cmds, budget

        # fourth barracks late
        if r >= 140 and nbarr < 4 and ncol >= 3 and self.barracks_builds < 6 and budget >= g.BUILDINGS['barracks']['cost'] + 100:
            if self.build_barracks(obs, cmds, budget):
                budget -= g.BUILDINGS['barracks']['cost']
            return cmds, budget

        return cmds, budget

    # ---------------------------------------------------------------- production
    def pick_unit(self, obs, counts, total):
        theme = self.g.theme
        if theme in ('plain', 'swamp') and self.scout_count < 2 and counts['scout'] == 0 and obs.round < 80:
            return 'scout'
        if total >= 9 and counts['medic'] == 0:
            return 'medic'
        if obs.upgraded:
            if counts['knight'] < 6:
                return 'knight'
            if counts['ballista'] < 1 and total >= 14:
                return 'ballista'
            if counts['knight'] * 2 < total:
                return 'knight'
        # repeating t1 pattern
        pattern = ('archer', 'archer', 'archer', 'archer', 'shield',
                   'archer', 'archer', 'shield', 'sapper', 'archer')
        want = pattern[total % len(pattern)]
        if want == 'sapper' and counts['sapper'] >= 3:
            want = 'archer'
        return want

    def do_training(self, obs, cmds, budget):
        counts = Counter(u.kind for u in obs.units)
        for b in obs.trainers(done=True):
            for kind, left in (getattr(b, 'queue', []) or []):
                counts[kind] += 1
        total = sum(counts.values())
        pop = obs.pop
        nbarr = self.count_buildings(obs, 'barracks')
        ncol = self.count_buildings(obs, 'collector')
        reserve = 0
        if nbarr < 2 and obs.round >= 14:
            reserve = 60
        if self.want_upgrade and not obs.upgraded and obs.upgrade_left is None:
            need = 8 if self.g.theme == 'guild' else 10
            if obs.pop >= need:
                reserve = max(reserve, self.g.rules['UPGRADE_COST'])
            else:
                reserve = 0
        planned = Counter()
        for b in obs.trainers(done=True):
            if b.kind not in ('barracks', 'castle'):
                continue
            q = getattr(b, 'queue', []) or []
            maxq = 3 if b.kind == 'castle' else 2
            room = maxq - len(q) - planned[b.id]
            while room > 0:
                kind = self.pick_unit(obs, counts, total)
                cost = self.g.UNITS[kind]['cost']
                if budget < cost or pop + 1 > obs.pop_cap:
                    break
                if kind != 'scout' and budget - cost < reserve:
                    break
                cmds.train(b, kind)
                if kind == 'scout':
                    self.scout_count += 1
                budget -= cost
                pop += 1
                counts[kind] += 1
                total += 1
                planned[b.id] += 1
                room -= 1
        return cmds, budget

    # ---------------------------------------------------------------- unit control
    def site_needs_me(self, h):
        return h.holder != self.me or h.progress < 10

    def assign_runners(self, obs):
        alive = {u.id: u for u in obs.units}
        # drop dead
        for uid in list(self.runner_ids):
            if uid not in alive:
                self.runner_ids.discard(uid)
                self.runner_site.pop(uid, None)
        # choose new runners: only dedicated fast units, never pull the battle line apart
        want = self.max_runners
        if self.g.theme == 'bastion':
            allowed = {'knight'}
        else:
            allowed = {'scout'}
        if len(self.runner_ids) < want:
            candidates = [u for u in obs.units
                          if u.id not in self.runner_ids and u.kind in allowed]
            candidates.sort(key=lambda u: (self.g.UNITS[u.kind]['cost'], u.id))
            for u in candidates:
                if len(self.runner_ids) >= want:
                    break
                self.runner_ids.add(u.id)
        # assign sites
        for uid in list(self.runner_ids):
            u = alive.get(uid)
            if u is None:
                continue
            site = self.runner_site.get(uid)
            if site is not None and self.site_needs_me(obs.holy[site]):
                continue
            taken = set(self.runner_site.values())
            best = None
            bk = None
            for i, h in enumerate(obs.holy):
                if i in taken and self.runner_site.get(uid) != i:
                    continue
                if not self.site_needs_me(h):
                    continue
                if i == self.army_site and any(
                        j != self.army_site and self.site_needs_me(obs.holy[j])
                        for j in range(len(obs.holy))):
                    continue
                d = min(dist(u.pos, c) for c in h.cells)
                k = (d, i)
                if bk is None or k < bk:
                    bk = k
                    best = i
            if best is None:
                # all sites secure: guard a site, prefer the one nearest the enemy
                for i, h in enumerate(obs.holy):
                    if i in taken and self.runner_site.get(uid) != i:
                        continue
                    if i == self.army_site and len(obs.holy) > 1:
                        continue
                    d = min(dist(c, self.g.enemy_base) for c in h.cells)
                    k = (d, i)
                    if bk is None or k < bk:
                        bk = k
                        best = i
            if best is not None:
                self.runner_site[uid] = best

    def enemies_near(self, obs, cell, radius):
        return [e for e in obs.enemy_units() if dist(e.pos, cell) <= radius]

    def do_units(self, obs, cmds, passable, ef, hf):
        g = self.g
        # refresh enemy base id
        for e in obs.enemies:
            if e.kind == 'base':
                self.enemy_base_id = e.id
        self.assign_runners(obs)

        my_units = obs.units
        if not my_units:
            return cmds

        # threat assessment
        threats = [e for e in obs.enemy_units()
                   if dist(e.pos, g.my_base) <= 11
                   or any(dist(e.pos, b.pos) <= 7 for b in obs.buildings)]
        defend = bool(threats)
        if defend:
            threat_cells = [e.pos for e in threats]
            df = self.bfs(threat_cells, passable)
        else:
            df = None

        # mode
        army = [u for u in my_units if u.id not in self.runner_ids]
        if defend:
            self.mode = 'defend'
        elif self.mode == 'defend':
            self.mode = 'gather'
        if self.mode == 'gather':
            r = obs.round
            if self.rush:
                threshold = 5 if r < 70 else 4
            elif self.g.theme == 'bastion':
                threshold = 99 if r < 70 else (8 if r < 160 else 4)
            elif self.g.theme == 'guild':
                threshold = 99 if r < 70 else 6
            else:
                threshold = 99 if r < 80 else 6
            if len(army) >= threshold and (self.army_site is None or r >= 80 or threshold == 0):
                self.mode = 'attack'
        elif self.mode == 'attack':
            if len(army) <= 3 and not defend:
                self.mode = 'gather'

        # rally: first secure a holy site with the army, then move out
        if self.mode == 'gather' and self.rush:
            self.army_site = None
            if self.rally is None or obs.round % 20 == 1:
                self.rally = self.compute_rally(hf, ef)
        elif self.mode == 'gather':
            if self.army_site is not None:
                h = obs.holy[self.army_site]
                if h.holder == self.me and h.progress >= 10:
                    enemy_near_site = any(
                        min(dist(e.pos, c) for c in h.cells) <= 8 for e in obs.enemy_units())
                    if not enemy_near_site:
                        self.army_site = None
            if self.army_site is None:
                    best = None
                    bk = None
                    if army:
                        ac = (sum(u.pos[0] for u in army) // len(army),
                              sum(u.pos[1] for u in army) // len(army))
                    else:
                        ac = g.my_base
                    for i, h in enumerate(obs.holy):
                        if h.holder == self.me and h.progress >= 10:
                            continue
                        d = min(dist(c, ac) for c in h.cells)
                        # defend a site that is being drained first
                        prio = 0 if (h.holder == self.me and h.progress < 10) else 1
                        k = (prio, d, i)
                        if bk is None or k < bk:
                            bk = k
                            best = i
                    self.army_site = best
            if self.army_site is not None:
                h = obs.holy[self.army_site]
                cand = [c for c in h.cells if c in passable]
                if not cand:
                    cand = [c for c in passable if min(dist(c, x) for x in h.cells) <= 1]
                if cand:
                    self.rally = min(cand, key=lambda c: (hf.get(c, 999), self.g.norm(c)))
            elif self.rally is None or obs.round % 20 == 1:
                self.rally = self.compute_rally(hf, ef)
        elif self.rally is None or obs.round % 20 == 1:
            self.rally = self.compute_rally(hf, ef)
        rf = self.bfs([self.rally], passable) if self.mode == 'gather' else None

        # commander keeps the army together
        cmd_field = df if self.mode == 'defend' else ef
        self.update_commander(obs, army, passable, cmd_field)
        cf = self.bfs([self.cmd_pos], passable) if self.cmd_pos is not None else None
        near_cmd = [e for e in obs.enemy_units()
                    if self.cmd_pos is not None and dist(e.pos, self.cmd_pos) <= 6]
        if self.cmd_pos is not None:
            near_count4 = sum(1 for u in army if dist(u.pos, self.cmd_pos) <= 4)
            cohesive_now = near_count4 >= min(len(army), 6)
        else:
            cohesive_now = True
        engage_field = self.bfs([e.pos for e in near_cmd], passable) if near_cmd else None
        regroup = False
        if self.simple:
            self.cmd_pos = None
            cf = None
            engage_field = None
            near_cmd = []

        # fields for runner sites
        site_fields = {}
        for uid, site in self.runner_site.items():
            if site not in site_fields:
                site_fields[site] = self.bfs(obs.holy[site].cells, passable)

        # occupancy
        unavailable = set(self.static_block)
        for b in obs.buildings:
            unavailable.update(b.cells)
        for e in obs.enemies:
            if e.building:
                unavailable.update(e.cells)
            else:
                unavailable.add(e.pos)
        for u in my_units:
            unavailable.add(u.pos)
        reserved = set()

        # let melee units swap through archers so the shield wall ends up in front
        swapped = set()
        melee_kinds = {'shield', 'spear', 'sapper', 'knight'}
        if False and obs.enemy_units():
            for a in my_units:
                if a.kind != 'archer' or a.id in swapped:
                    continue
                e_near = min(obs.enemy_units(), key=lambda e: dist(e.pos, a.pos))
                if dist(a.pos, e_near.pos) > 4:
                    continue
                for m in my_units:
                    if m.id in swapped or m.kind not in melee_kinds:
                        continue
                    if dist(m.pos, a.pos) != 1:
                        continue
                    if dist(m.pos, e_near.pos) > dist(a.pos, e_near.pos):
                        cmds.step(a, [m.pos])
                        cmds.step(m, [a.pos])
                        swapped.add(a.id)
                        swapped.add(m.id)
                        reserved.add(a.pos)
                        reserved.add(m.pos)
                        break

        # process front first
        order = sorted(my_units, key=lambda u: (ef.get(u.pos, 999), self.g.norm(u.pos), u.id))

        for u in order:
            kind = u.kind
            move_n = self.g.UNITS[kind]['move']
            is_runner = u.id in self.runner_ids
            if u.id in swapped:
                continue
            # medic behaviour
            if kind == 'medic':
                self.move_medic(obs, cmds, u, passable, ef, hf, unavailable, reserved, army,
                                self.cmd_pos)
                continue
            # ballista behaviour
            if kind == 'ballista':
                self.move_ballista(obs, cmds, u, passable, ef, unavailable, reserved)
                continue
            # fall back to the commander until the army is grouped
            if regroup and not is_runner and cf is not None:
                self.step_unit(cmds, u, cf, move_n, unavailable, reserved,
                               stop_dist=1, move_target=self.cmd_pos)
                continue
            # decide target field
            stop_dist = 0
            move_target = None
            if is_runner:
                site = self.runner_site.get(u.id)
                if site is None:
                    field = ef
                    stop = None
                else:
                    field = site_fields.get(site)
                    stop = ('holy', site)
            elif engage_field is not None:
                field = engage_field
                stop = ('engage', None)
            elif self.mode == 'defend':
                field = df
                stop = ('threat', None)
            elif self.mode == 'attack':
                if self.simple:
                    field = ef
                    stop = ('base', None)
                elif self.cmd_pos is not None and ef.get(self.cmd_pos, 99) <= 2:
                    field = ef
                    stop = ('base', None)
                else:
                    field = cf
                    stop = ('cmd', None)
                    stop_dist = 2
                    move_target = self.cmd_pos
            else:
                field = rf
                stop = ('rally', None)
                stop_dist = 2
                move_target = self.rally

            # archers must stay behind the melee line
            front_block = False
            front_danger = False
            front_anchor = None
            if not self.simple and kind == 'archer' and obs.enemy_units():
                melee = [a for a in army
                         if a.kind in ('shield', 'spear', 'sapper', 'knight') and a.id != u.id]
                if melee:
                    e_near = min(obs.enemy_units(), key=lambda e: dist(e.pos, u.pos))
                    du = dist(u.pos, e_near.pos)
                    dm = min(dist(m.pos, e_near.pos) for m in melee)
                    if du <= dm:
                        front_block = True
                        front_danger = du <= 2
                        front_anchor = min(melee, key=lambda m: dist(m.pos, e_near.pos)).pos

            # combat: stay if we can shoot something
            if u.in_range:
                enemy_unit_in_range = False
                for eid in u.in_range:
                    e = obs.by_id.get(eid)
                    if e is not None and not getattr(e, 'building', False):
                        enemy_unit_in_range = True
                        break
                if enemy_unit_in_range:
                    if front_block and front_danger and front_anchor is not None:
                        if dist(u.pos, front_anchor) <= 1:
                            continue
                        back = self.bfs([front_anchor], passable)
                        self.step_unit(cmds, u, back, move_n, unavailable, reserved,
                                       stop_dist=1, move_target=front_anchor)
                        continue
                    # clear siege target so we fight units
                    if u.target is not None:
                        cmds.hold(u)
                    continue
                # only buildings in range: keep shooting / sieging
                if stop and stop[0] == 'base':
                    if kind == 'sapper':
                        base = self.get_enemy_base(obs)
                        if base is not None and base.id in u.in_range:
                            cmds.attack(u, base)
                        continue
                    near = [e for e in obs.enemy_units() if dist(e.pos, u.pos) <= 5]
                    if near:
                        tf = self.bfs([e.pos for e in near], passable)
                        self.step_unit(cmds, u, tf, move_n, unavailable, reserved)
                        continue
                    continue
                if is_runner:
                    continue
                if stop and stop[0] == 'rally':
                    continue
                # defend: buildings in range but no units - stay
                continue

            # no enemy in range: move
            if is_runner and stop and stop[0] == 'holy':
                site = stop[1]
                h = obs.holy[site]
                dsite = min(dist(u.pos, c) for c in h.cells)
                # scouts must not fight the enemy army alone (unless our army is near)
                if kind == 'scout':
                    friends = [a for a in army if dist(a.pos, u.pos) <= 6]
                    scary = [e for e in obs.enemy_units()
                             if e.kind != 'scout' and dist(e.pos, u.pos) <= 5]
                    if scary and not friends:
                        self.runner_retreat[u.id] = True
                    if self.runner_retreat.get(u.id):
                        far = not any(e.kind != 'scout' and dist(e.pos, u.pos) <= 8
                                      for e in obs.enemy_units())
                        if friends or far:
                            self.runner_retreat[u.id] = False
                        else:
                            friends12 = [a for a in army if dist(a.pos, u.pos) <= 12]
                            if friends12:
                                t = min(friends12, key=lambda a: dist(a.pos, u.pos))
                                if dist(u.pos, t.pos) <= 2:
                                    pass
                                else:
                                    f = self.bfs([t.pos], passable)
                                    self.step_unit(cmds, u, f, move_n, unavailable, reserved)
                                    continue
                            else:
                                self.step_unit(cmds, u, hf, move_n, unavailable, reserved)
                                continue
                # stand on site cell if possible, else within radius
                if dsite == 0:
                    continue
                if dsite <= 2:
                    target_cells = [c for c in h.cells
                                    if c in passable and (c not in unavailable or c == u.pos)]
                    if target_cells:
                        tf = self.bfs(target_cells, passable)
                        self.step_unit(cmds, u, tf, move_n, unavailable, reserved)
                    continue
                # travel: scouts avoid walking through enemy units
                field2 = field
                if kind == 'scout':
                    danger = set()
                    for e in obs.enemy_units():
                        if dist(e.pos, u.pos) <= 8:
                            danger.update(cells_within(e.pos, 1))
                    if danger:
                        safe = passable - danger
                        f2 = self.bfs(h.cells, safe)
                        if u.pos in f2:
                            field2 = f2
                self.step_unit(cmds, u, field2, move_n, unavailable, reserved)
                continue

            if front_block:
                if front_anchor is None or dist(u.pos, front_anchor) <= 1:
                    continue
                back = self.bfs([front_anchor], passable)
                self.step_unit(cmds, u, back, move_n, unavailable, reserved,
                               stop_dist=1, move_target=front_anchor)
            else:
                self.step_unit(cmds, u, field, move_n, unavailable, reserved,
                               stop_dist=stop_dist, move_target=move_target)
        return cmds

    def get_enemy_base(self, obs):
        if self.enemy_base_id is not None:
            e = obs.by_id.get(self.enemy_base_id)
            if e is not None:
                return e
        for e in obs.enemies:
            if e.kind == 'base':
                return e
        return None

    def move_medic(self, obs, cmds, u, passable, ef, hf, unavailable, reserved, army,
                   cmd_pos=None):
        # stay near wounded friends; avoid enemies
        wounded = [a for a in army if a.id != u.id and a.hp < self.g.UNITS[a.kind]['hp']]
        if wounded:
            wounded.sort(key=lambda a: (self.g.UNITS[a.kind]['hp'] - a.hp) / self.g.UNITS[a.kind]['hp'], reverse=True)
            target = wounded[0]
            if dist(u.pos, target.pos) <= 2:
                return
            field = self.bfs([target.pos], passable)
            self.step_unit(cmds, u, field, 1, unavailable, reserved)
            return
        # follow the commander / army
        target = cmd_pos
        if target is None and army:
            cx = sum(a.pos[0] for a in army) // len(army)
            cy = sum(a.pos[1] for a in army) // len(army)
            target = (cx, cy)
        if target is None:
            return
        if dist(u.pos, target) <= 2:
            return
        field = self.bfs([target], passable)
        self.step_unit(cmds, u, field, 1, unavailable, reserved)

    def move_ballista(self, obs, cmds, u, passable, ef, unavailable, reserved):
        base = self.get_enemy_base(obs)
        # visible target in range?
        if u.in_range:
            # prefer shooting a building if we can, else any target
            if base is not None and base.id in u.in_range:
                cmds.attack(u, base)
            return
        if base is not None:
            d = min(dist(u.pos, c) for c in base.cells)
            if d <= 6:
                # need vision on base to shoot; if visible, hold to set up
                cmds.attack(u, base)
                return
        self.step_unit(cmds, u, ef, 1, unavailable, reserved)

    def step_unit(self, cmds, u, field, move_n, unavailable, reserved,
                  stop_dist=0, move_target=None):
        if field is None:
            return
        cur = u.pos
        if move_target is not None and dist(cur, move_target) <= stop_dist:
            return
        d0 = field.get(cur)
        if d0 is None:
            return
        # first step candidates
        best = None
        bestk = None
        for n in self.nbr_all.get(cur, ()):
            if n in unavailable or n in reserved:
                continue
            d = field.get(n)
            if d is None:
                continue
            k = (d, 1 if n in self.g.swamps else 0, self.g.norm(n))
            if bestk is None or k < bestk:
                bestk = k
                best = n
        if best is None:
            return
        # don't move if it doesn't improve (avoid jitter)
        if bestk[0] >= d0:
            # allow sideways only if no better; but avoid going back
            if bestk[0] > d0:
                return
        path = [best]
        if move_n >= 2 and best not in self.g.swamps:
            # second step
            d1 = field.get(best)
            second = None
            sk = None
            for n in self.nbr_all.get(best, ()):
                if n == cur or n in unavailable or n in reserved or n in path:
                    continue
                d = field.get(n)
                if d is None:
                    continue
                k = (d, 1 if n in self.g.swamps else 0, self.g.norm(n))
                if sk is None or k < sk:
                    sk = k
                    second = n
            if second is not None and sk[0] <= d1:
                path.append(second)
        # commit
        unavailable.discard(cur)
        for c in path:
            reserved.add(c)
            unavailable.add(c)
        cmds.step(u, path)

    # ---------------------------------------------------------------- main
    def act(self, obs):
        cmds = Commands()
        try:
            passable, ef, hf = self.compute_fields(obs)
            cmds, budget = self.do_builds(obs, cmds, obs.crystal)
            cmds, budget = self.do_training(obs, cmds, budget)
            cmds = self.do_units(obs, cmds, passable, ef, hf)
            if self.mode == 'attack':
                cmds.think('attack: %d units' % len(obs.units))
            elif self.mode == 'defend':
                cmds.think('defend')
            else:
                cmds.think('gather %d' % len(obs.units))
        except Exception:
            traceback.print_exc()
        return cmds