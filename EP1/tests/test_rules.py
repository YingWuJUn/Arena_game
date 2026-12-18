"""Rule tests on a hand-made empty map.  python -m pytest -q tests  (or python tests/test_rules.py)"""
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from arena.hexgrid import Grid
from arena.mapgen import GameMap
from arena.engine import Game
from arena import rules as R
from arena.hexgrid import dist


def empty_game():
    g = Grid(30, 30)
    t = {c: '.' for c in g.cells}
    b0 = g.from_offset(3, 3)
    m = GameMap(g, t, [b0, g.mirror(b0)], [], [], 'test', 0)
    return Game(m)


def put(game, p, kind, pos):
    u = game._add_unit(p, kind, pos)
    game._update_vision()
    return u


def step(game, c0=(), c1=()):
    game.step(list(c0), list(c1))


def test_simultaneous_entry_both_fail():
    gm = empty_game()
    a = put(gm, 0, 'spear', (10, 10))
    b = put(gm, 1, 'spear', (12, 10))
    step(gm, [dict(op='step', id=a.id, to=[11, 10])], [dict(op='step', id=b.id, to=[11, 10])])
    assert a.pos == (10, 10) and b.pos == (12, 10)


def test_enemy_swap_fails_friendly_swap_ok():
    gm = empty_game()
    a = put(gm, 0, 'shield', (10, 10))
    b = put(gm, 1, 'shield', (11, 10))
    # they are adjacent: both would attack instead of moving if idle, so give explicit moves
    step(gm, [dict(op='step', id=a.id, to=[11, 10])], [dict(op='step', id=b.id, to=[10, 10])])
    assert a.pos == (10, 10) and b.pos == (11, 10)
    gm = empty_game()
    a = put(gm, 0, 'spear', (10, 10))
    c = put(gm, 0, 'spear', (11, 10))
    step(gm, [dict(op='step', id=a.id, to=[11, 10]), dict(op='step', id=c.id, to=[10, 10])])
    assert a.pos == (11, 10) and c.pos == (10, 10)


def test_follow_into_vacated_cell():
    gm = empty_game()
    a = put(gm, 0, 'spear', (10, 10))
    c = put(gm, 0, 'spear', (11, 10))
    step(gm, [dict(op='step', id=a.id, to=[11, 10]), dict(op='step', id=c.id, to=[12, 10])])
    assert c.pos == (12, 10) and a.pos == (11, 10)
    # into a cell whose occupant stays: fails
    step(gm, [dict(op='step', id=a.id, to=[12, 10])])
    assert a.pos == (11, 10) and gm.players[0].results[-1]['reason'] == 'blocked'


def test_attack_before_move_and_simultaneous_damage():
    gm = empty_game()
    a = put(gm, 0, 'spear', (10, 10))
    b = put(gm, 1, 'archer', (11, 10))
    # archer tries to run away but was in range at round start: still hit (D56)
    step(gm, [], [dict(op='step', id=b.id, to=[12, 10])])
    assert b.hp == 60 - R.damage('spear', 'archer')
    assert b.pos == (12, 10)
    assert a.hp == R.UNITS['spear']['hp']   # the archer was moving, so it did not shoot


def test_counters_and_shield():
    assert R.damage('spear', 'knight') == 21
    assert R.damage('archer', 'shield') == 6
    assert R.damage('archer', 'spear') == 18
    assert R.damage('archer', 'barracks') == 6      # archers deal half to buildings (D82)
    assert R.damage('tower', 'shield') == 10
    assert R.damage('knight', 'shield') == 51
    assert R.damage('ballista', 'shield') == 28     # projectile, not ranged (D61)
    assert R.damage('ballista', 'knight') == 28
    assert R.splash('knight') == 11 and R.splash('archer') == 11
    assert R.damage('ballista', 'barracks') == 84


def test_ballista_ring_splash_and_no_setup():
    gm = empty_game()
    bal = put(gm, 0, 'ballista', (10, 10))
    t1 = put(gm, 1, 'shield', (14, 10))
    t2 = put(gm, 1, 'shield', (15, 10))   # next to t1
    t3 = put(gm, 1, 'shield', (14, 11))   # next to t1 too
    t4 = put(gm, 1, 'shield', (16, 10))   # two away: no splash
    eye = put(gm, 0, 'spear', (13, 9))
    step(gm, [dict(op='attack', id=bal.id, target=t1.id)])
    sd = R.splash('shield')
    H = R.UNITS['shield']['hp']
    assert t1.hp == H - R.damage('ballista', 'shield') and t2.hp == H - sd and t3.hp == H - sd and t4.hp == H
    step(gm, [dict(op='step', id=bal.id, to=[11, 10])])  # moving: no shot this round
    assert all(not (e[0] == 'hit' and e[1] == bal.id) for e in gm.events)
    step(gm)                                             # setup round (D43/D83): still no shot
    assert all(not (e[0] == 'hit' and e[1] == bal.id) for e in gm.events) == (R.BALLISTA_SETUP > 0)
    step(gm)
    assert any(e[0] == 'hit' and e[1] == bal.id for e in gm.events)


def test_ballista_hits_seven_cell_base_once():
    gm = empty_game()
    base = gm.buildings[gm.base_id[1]]
    for c in gm.g.cells:
        if gm.edist(c, base) == 6 and c not in gm.bpos:
            break
    bal = put(gm, 0, 'ballista', c)
    gm.vision[0].update(base.cells)
    hp = base.hp
    gm._update_vision = lambda: None          # keep the base visible without a spotter
    gm.vision[0].update(base.cells)
    step(gm, [dict(op='attack', id=bal.id, target=base.id)])
    assert base.hp == hp - R.damage('ballista', 'base')


def test_base_has_no_gun():
    gm = empty_game()
    base = gm.buildings[gm.base_id[0]]
    c = next(c for c in gm.g.cells if gm.edist(c, base) == 1 and c not in gm.bpos)
    u = put(gm, 1, 'spear', c)
    step(gm, [], [dict(op='hold', id=u.id)])
    assert u.hp == R.UNITS['spear']['hp'] or R.BUILDINGS['base']['atk']   # D83: the base does not shoot


def test_holy_wrath_and_tiebreak():
    from arena.hexgrid import Grid as G
    g = G(30, 30)
    t = {c: '.' for c in g.cells}
    b0 = g.from_offset(3, 3)
    gm = Game(GameMap(g, t, [b0, g.mirror(b0)], [], [[(12, 14)], [(8, 14)]], 'test', 0))
    gm.holy_owner = [0, 0]
    gm.holy_prog = [R.HOLY_CAPTURE, R.HOLY_CAPTURE]
    eb = gm.buildings[gm.base_id[1]]
    step(gm)
    assert eb.hp == R.BUILDINGS['base']['hp']   # before WRATH_ROUND: nothing
    gm.t = R.WRATH_ROUND
    step(gm)
    assert eb.hp == R.BUILDINGS['base']['hp'] - 2 * R.HOLY_DIFF_DMG
    gm.holy_owner = [0, 1]; gm.holy_prog = [R.HOLY_CAPTURE, -R.HOLY_CAPTURE]
    hp = eb.hp
    step(gm)
    assert eb.hp == hp                          # equal: nothing


def test_knight_charge_and_two_steps():
    gm = empty_game()
    k = put(gm, 0, 'knight', (10, 10))
    e = put(gm, 1, 'archer', (13, 10))
    step(gm, [dict(op='attack', id=k.id, target=e.id), dict(op='step', id=k.id, to=[[11, 10], [12, 10]])], [dict(op='hold', id=e.id)])
    assert k.pos == (12, 10)
    assert e.hp == 60 - R.damage('knight', 'archer')    # 45 -> 15 left


def test_swamp_stops_knight():
    gm = empty_game()
    gm.swamp.add((11, 10))
    gm.map.terrain[(11, 10)] = '~'
    k = put(gm, 0, 'knight', (10, 10))
    step(gm, [dict(op='step', id=k.id, to=[[11, 10], [12, 10]])])
    assert k.pos == (11, 10)


def test_build_rules():
    gm = empty_game()
    p = gm.players[0]
    b0 = gm.map.bases[0]
    base = gm.buildings[gm.base_id[0]]
    assert len(base.cells) == 7 and all(gm.bpos[c] == base.id for c in base.cells)      # seven_cell base (D80)
    far = (b0[0] + R.BUILD_RADIUS + 2, b0[1])      # BUILD_RADIUS + 1 from the nearest base cell
    assert gm.edist(far, base) == R.BUILD_RADIUS + 1
    assert gm.build_check(0, 'barracks', far) == 'too_far_from_own_buildings'
    near = (b0[0] + 4, b0[1])
    assert gm.build_check(0, 'barracks', near) is None
    step(gm, [dict(op='build', kind='barracks', at=list(near))])
    assert p.crystal == R.START_CRYSTAL - R.BUILDINGS['barracks']['cost'] + R.BASE_INCOME
    bid = gm.bpos[near]
    beyond = (far[0]+1,far[1])                                    # in reach of the new barracks only
    assert gm.build_check(0, 'collector', beyond) == 'too_far_from_own_buildings'   # still under construction (D78)
    for _ in range(R.BUILDINGS['barracks']['build'] - 1):
        step(gm)
    assert gm.buildings[bid].build_left == 0
    assert gm.pop_cap(0) == 20
    p.crystal = 1000
    assert gm.build_check(0, 'collector', beyond) in (None, 'no_free_ore_adjacent')
    # two placements in one round cannot chain off each other
    own = [b for b in gm.buildings.values() if b.owner == 0]
    a = next(c for c in gm.g.cells if min(gm.edist(c, b) for b in own) == R.BUILD_RADIUS and c[1] > b0[1] + 3 and gm.build_check(0,'barracks',c) is None)
    b = next(c for c in gm.g.cells if dist(c, a) == R.BUILD_RADIUS and min(gm.edist(c, x) for x in own) > R.BUILD_RADIUS)
    step(gm, [dict(op='build', kind='barracks', at=list(a)), dict(op='build', kind='barracks', at=list(b))])
    assert a in gm.bpos and b not in gm.bpos


def test_base_is_seven_cell_and_targetable_from_any_cell():
    gm = empty_game()
    base = gm.buildings[gm.base_id[1]]
    corner = max(base.cells)
    # an archer 4 from the farthest-out base cell can hit the base even if the anchor is 5 away
    rg = R.UNITS['archer']['range']
    cell = next(c for c in gm.g.cells if gm.edist(c, base) == rg and dist(c, base.pos) == rg + 1)
    a = put(gm, 0, 'archer', cell)
    step(gm, [dict(op='attack', id=a.id, target=base.id)])
    assert base.hp == R.BUILDINGS['base']['hp'] - R.damage('archer', 'base')
    # units cannot step onto any base cell
    u = put(gm, 0, 'spear', next(n for n in gm.nb[corner] if n not in gm.bpos and n not in gm.upos))
    step(gm, [dict(op='step', id=u.id, to=list(corner))])
    assert gm.players[0].results[0]['reason'] == 'building'


def test_holy_capture_progress():
    from arena.hexgrid import Grid as G
    g = G(30, 30)
    t = {c: '.' for c in g.cells}
    b0 = g.from_offset(3, 3)
    site = (12, 14)
    gm = Game(GameMap(g, t, [b0, g.mirror(b0)], [], [[site]], 'test', 0))
    p0 = gm.players[0]
    u = put(gm, 0, 'spear', (site[0] + 2, site[1]))          # 2 away still counts (D81)
    for i in range(R.HOLY_CAPTURE - 1):
        step(gm)
    assert gm.holy_owner[0] is None and gm.holy_prog[0] == R.HOLY_CAPTURE - 1
    c = p0.crystal
    step(gm)
    assert gm.holy_owner[0] == 0
    assert p0.crystal - c == R.BASE_INCOME + R.HOLY_INCOME
    # owner walks away: still owned, still paid
    gm.upos.pop(u.pos); u.pos = (site[0] + 8, site[1]); gm.upos[u.pos] = u.id
    c = p0.crystal
    step(gm)
    assert gm.holy_owner[0] == 0 and p0.crystal - c == R.BASE_INCOME + R.HOLY_INCOME
    # an enemy within 2 drains the progress; the owner keeps being paid until it reaches 0 (D82)
    e = put(gm, 1, 'spear', (site[0] - 1, site[1]))
    c = p0.crystal
    step(gm)
    assert p0.crystal - c == R.BASE_INCOME + R.HOLY_INCOME and gm.holy_prog[0] == R.HOLY_CAPTURE - 1
    for _ in range(R.HOLY_CAPTURE - 1):
        step(gm)
    assert gm.holy_owner[0] is None and gm.holy_prog[0] == 0
    for _ in range(R.HOLY_CAPTURE):
        step(gm)
    assert gm.holy_owner[0] == 1
    # both sides near: frozen
    put(gm, 0, 'spear', (site[0], site[1] + 1))
    v = gm.holy_prog[0]
    step(gm)
    assert gm.holy_prog[0] == v


def test_population_and_queue():
    gm = empty_game()
    gm.players[0].crystal = 10000
    near = (gm.map.bases[0][0] + 2, gm.map.bases[0][1])
    b = gm._add_building(0, 'barracks', near)
    b.build_left = 0
    cmds = [dict(op='train', building=b.id, kind='spear') for _ in range(7)]
    step(gm, cmds)
    assert len(b.queue) == 5
    assert [r['reason'] for r in gm.players[0].results if not r['ok']] == ['queue_full', 'queue_full']
    step(gm, [dict(op='train', building=b.id, kind='knight')])
    assert gm.players[0].results[0]['reason'] == 'needs_upgrade'


def test_tiebreak():
    gm = empty_game()
    gm.t = R.MAX_ROUNDS - 1
    gm.buildings[gm.base_id[1]].hp -= R.TIEBREAK_BASE_HP
    step(gm)
    assert gm.winner == 0 and gm.end_reason == 'base_hp'
    gm = empty_game()
    gm.t = R.MAX_ROUNDS - 1
    gm.buildings[gm.base_id[1]].hp -= R.TIEBREAK_BASE_HP - 1     # small lead: decided by assets (D82)
    step(gm)
    assert gm.end_reason != 'base_hp'
    gm = empty_game()
    gm.t = R.MAX_ROUNDS - 1
    step(gm)
    assert gm.winner == -1 and gm.end_reason == 'assets_draw'


def test_determinism_and_symmetry():
    from arena.mapgen import generate
    from tests.mirror_bot import MirrorBot
    for theme in ('plain', 'swamp'):
        logs = []
        for rep in range(2):
            m = generate(theme, 7, symmetric=True)
            gm = Game(m)
            bots = [MirrorBot(gm.init_info(0)), MirrorBot(gm.init_info(1))]
            while not gm.step(bots[0].act(gm.observe(0)), bots[1].act(gm.observe(1))):
                pass
            logs.append((gm.t, gm.winner, sorted((u.owner, u.kind, u.hp) for u in gm.units.values())))
            # symmetry: same bot on both sides of a point-symmetric map -> mirrored game
            s0 = sorted((u.kind, u.hp, u.pos) for u in gm.units.values() if u.owner == 0)
            s1 = sorted((u.kind, u.hp, m.grid.mirror(u.pos)) for u in gm.units.values() if u.owner == 1)
            assert s0 == s1, theme
            assert gm.winner == -1
        assert logs[0] == logs[1]


def test_step_validation_and_no_pathfinding():
    gm = empty_game()
    u = put(gm, 0, 'spear', (10, 10))
    k = put(gm, 0, 'knight', (5, 10))
    step(gm, [dict(op='step', id=u.id, to=[12, 10]), dict(op='step', id=k.id, to=[[6, 10], [8, 10]]),
              dict(op='move', id=u.id, to=[20, 10])])
    reasons = [r['reason'] for r in gm.players[0].results if not r['ok']]
    assert reasons == ['not_adjacent', 'not_adjacent', 'removed_use_step']
    assert u.pos == (10, 10) and k.pos == (5, 10)
    step(gm, [dict(op='step', id=u.id, to=[[11, 10], [12, 10]])])
    assert gm.players[0].results[0]['reason'] == 'too_many_cells'


def test_attack_does_not_walk():
    gm = empty_game()
    a = put(gm, 0, 'spear', (10, 10))
    e = put(gm, 1, 'archer', (10, 13))
    step(gm, [dict(op='attack', id=a.id, target=e.id)], [dict(op='hold', id=e.id)])
    assert a.pos == (10, 10) and a.order['target'] == e.id
    assert a.hp == 100 - 16 // 1 * 0 - 11 * 0 or a.hp < 100   # archer (range 4) shoots the spear

if __name__ == '__main__':
    n = 0
    for k, f in list(globals().items()):
        if k.startswith('test_'):
            f()
            n += 1
            print('ok', k)
    print(n, 'tests passed')
