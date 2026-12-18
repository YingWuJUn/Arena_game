"""Regression tests for terrain, clearance, simultaneous orders and castle production."""
import unittest
from arena import rules as R
from arena.hexgrid import dist, neighbors
from sdk.arena_sdk import GameInfo, Obs, ring
from tests.test_rules import empty_game, put, step


class CitadelTests(unittest.TestCase):
    def setUp(self):
        self.g = empty_game()
        self.g.players[0].crystal = 1000
        self.site = (6,3)

    def obs(self):
        return Obs(self.g.observe(0), GameInfo(self.g.init_info(0)))

    def test_tier_gate(self):
        g = self.g
        self.assertNotIn('depot',R.BUILDINGS)
        self.assertEqual(g.build_check(0,'depot',self.site),'bad_kind')
        self.assertEqual(self.obs().build_spots('castle'),[])
        step(g,[dict(op='upgrade')])
        for _ in range(R.UPGRADE_ROUNDS-1):
            self.assertEqual(g.build_check(0,'castle',self.site),'needs_upgrade')
            step(g)
        self.assertTrue(self.obs().can_build('castle',self.site)[0])
        step(g,[dict(op='build',kind='castle',at=self.site)])
        b = g.buildings[g.bpos[self.site]]
        self.assertEqual(b.build_left,23)
        self.assertEqual(g.pop_cap(0),10)
        self.assertFalse(self.obs().can_train(self.obs().trainers()[0],'spear')[0])
        self.assertEqual(len(g.snapshot()['footprints'][b.id]),7)

    def test_sdk_matches_engine(self):
        g = self.g
        g.players[0].upgraded=True
        o=self.obs()
        for k in ('castle','workshop','barracks','tower','beacon'):
            self.assertEqual(set(o.build_spots(k)),{c for c in g.g.cells if g.build_check(0,k,c) is None})
        self.assertEqual(len(o.game.build_cells('collector',self.site)),1)
        self.assertEqual(len(o.game.build_cells('castle',self.site)),7)

    def test_blocked_outer_cell(self):
        g=self.g
        for n in neighbors(self.site):
            g.map.terrain[n]='#'
            self.assertEqual(g.build_check(0,'barracks',self.site),'obstacle')
            g.map.terrain[n]='.'
        put(g,0,'scout',(7,3))
        self.assertEqual(g.build_check(0,'barracks',self.site),'cell_has_unit')
        self.assertEqual(g.build_check(0,'workshop',(6,0)),'outside_map')
        g.holy_cells[(5,3)]=0
        self.assertEqual(g.build_check(0,'workshop',self.site),'holy_site')

    def test_ring_and_spawning(self):
        g=self.g
        b=g._add_building(0,'barracks',self.site)
        b.build_left=0
        self.assertEqual(set(b.cells),set(neighbors(self.site)+[self.site]))
        for c in b.cells:
            self.assertFalse(g.passable(c))
        for c in ring(self.site,2):
            self.assertTrue(g.passable(c))
            self.assertEqual(g.build_check(0,'tower',c),'building_clearance')
        self.assertEqual(dist(g._spawn_cell(b),self.site),2)
        self.assertEqual(g.build_check(0,'workshop',(9,3)),'building_clearance')
        self.assertIsNone(g.build_check(0,'workshop',(10,3)))
        g._remove(b)
        self.assertTrue(all(g.passable(c) for c in b.cells))

    def test_simultaneous_clearance_both_orders(self):
        a=dict(op='build',kind='barracks',at=self.site)
        b=dict(op='build',kind='tower',at=(5,5))
        for orders in ([a,b],[b,a]):
            g=empty_game()
            step(g,orders)
            self.assertTrue(g.players[0].results[0]['ok'])
            self.assertEqual(g.players[0].results[1]['reason'],'building_clearance')
        step(self.g,[b,dict(b,kind='beacon',at=(6,4))])
        self.assertTrue(all(r['ok'] for r in self.g.players[0].results))

    def test_simultaneous_enemy_refunds(self):
        g=self.g
        g._add_building(1,'tower',(19,3)).build_left=0
        before=[p.crystal for p in g.players]
        step(g,[dict(op='build',kind='barracks',at=self.site)],
             [dict(op='build',kind='barracks',at=(15,3))])
        for i,p in enumerate(g.players):
            self.assertEqual(p.results[0]['reason'],'conflict_with_enemy_placement')
            self.assertEqual(p.crystal,before[i]+R.BASE_INCOME)

    def test_construction_blocks_same_turn_step(self):
        u=put(self.g,0,'spear',(8,3))
        step(self.g,[dict(op='step',id=u.id,to=(7,3)),dict(op='build',kind='barracks',at=self.site)])
        self.assertEqual(u.pos,(8,3))
        self.assertFalse(self.g.bpos.keys() & self.g.upos.keys())

    def test_castle_shoots_and_trains(self):
        g=self.g
        b=g._add_building(0,'castle',self.site)
        b.build_left=0
        g.players[0].upgraded=True
        a=put(g,1,'shield',(12,3))
        c=put(g,1,'spear',(11,3))
        d=put(g,1,'archer',(13,3))
        order=dict(op='train',kind='spear',building=b.id)
        step(g,[order,order])
        self.assertEqual((a.hp,c.hp,d.hp),(136,77,60))
        self.assertEqual(g.queue_view(b),[['spear',2],['spear',2]])
        for _ in range(4):
            step(g)
        self.assertEqual(g.players[0].stats['castle_trained'],2)
        self.assertFalse(b.queue)
        self.assertEqual(g.players[0].stats['castle_hits'],9)

    def test_workshop_stacking_and_cancellation(self):
        g=self.g
        b=g._add_building(0,'castle',(6,10))
        g.players[0].upgraded=True
        b.build_left=0
        for c in [(11,10),(1,10)]:
            g._add_building(0,'workshop',c).build_left=0
        o=self.obs()
        for kind in R.UNITS:
            self.assertTrue(o.can_train(o.trainers()[0],kind)[0])
        self.assertEqual(o.train_time(o.trainers()[0],'medic'),3)
        step(g,[dict(op='train',kind='medic',building=b.id)])
        self.assertEqual(b.queue,[['medic',4]])
        step(g,[dict(op='cancel_train',building=b.id)])
        self.assertEqual(g.players[0].crystal,1010)
        self.assertEqual(g.pop(0),0)
