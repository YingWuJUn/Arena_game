"""Regression tests for scout, medic, sapper and the three support buildings."""
import unittest

from arena import rules as R
from arena.engine import Game
from arena.mapgen import generate
from sdk.arena_sdk import GameInfo, Obs, UNIT_KINDS, BUILDING_KINDS
from tests.test_rules import empty_game, put, step


class RosterTests(unittest.TestCase):
    def test_scout_moves_twice_without_charge(self):
        g=empty_game()
        u=put(g,0,'scout',(6,9))
        e=put(g,1,'archer',(9,9))
        step(g,[dict(op='step',id=u.id,to=[[7,9],[8,9]])])
        self.assertEqual(u.pos,(8,9))
        self.assertEqual(e.hp,60)
        self.assertFalse(any(e[0]=='charge' for e in g.events))
        self.assertTrue(g.visible(0,e))

    def test_scout_stops_in_swamp(self):
        g=empty_game()
        u=put(g,0,'scout',(6,9))
        g.swamp.add((7,9))
        step(g,[dict(op='step',id=u.id,to=[[7,9],[8,9]])])
        self.assertEqual(u.pos,(7,9))

    def test_medic_limit_and_exclusions(self):
        g=empty_game()
        m=put(g,0,'medic',(5,10))
        put(g,0,'medic',(6,11))
        u=put(g,0,'shield',(6,10))
        machine=put(g,0,'ballista',(5,11))
        other=put(g,1,'medic',(4,11))
        machine.last_fire=2  # isolate healing from the ballista's automatic shots
        u.hp=60
        machine.hp=m.hp=other.hp=10
        step(g,[dict(op='attack',id=m.id,target=other.id)])
        self.assertEqual([u.hp,m.hp,machine.hp,other.hp],[72,10,10,10])
        self.assertEqual(g.players[0].results[0]['reason'],'non_combatant')
        self.assertEqual(g.players[0].stats['healed_hp'],12)
        u.hp=149
        step(g)
        self.assertEqual(u.hp,150)
        self.assertEqual(g.players[0].stats['healed_hp'],13)

    def test_medic_stays_and_prioritises(self):
        g=empty_game()
        m=put(g,0,'medic',(6,10))
        a=put(g,0,'scout',(6,11))
        b=put(g,0,'shield',(7,10))
        a.hp=b.hp=35
        step(g,[dict(op='step',id=m.id,to=[6,11])])
        self.assertEqual((a.hp,b.hp),(35,35))
        step(g)
        self.assertEqual((a.hp,b.hp),(35,47))
        self.assertEqual(g.events[-1],['heal',m.id,b.id,12])

    def test_medic_never_revives(self):
        g=empty_game()
        put(g,0,'medic',(6,10))
        a=put(g,0,'spear',(7,10))
        put(g,1,'spear',(8,10))
        a.hp=10
        step(g)
        self.assertNotIn(a.id,g.units)
        self.assertFalse(any(e[0]=='heal' for e in g.events))

    def test_building_damage(self):
        g=empty_game()
        b=g._add_building(1,'beacon',(8,10))
        put(g,0,'sapper',(7,10))
        step(g)
        self.assertEqual(b.hp,160-48)
        self.assertEqual(R.damage('archer','sapper'),18)
        self.assertEqual(R.damage('sapper','spear'),8)

    def test_castle_population(self):
        g=empty_game()
        b=g._add_building(0,'castle',(6,10))
        self.assertEqual(g.pop_cap(0),10)
        b.build_left=0
        self.assertEqual(g.pop_cap(0),20)
        for i in range(4):
            g._add_building(0,'barracks',(4*i,15)).build_left=0
        self.assertEqual(g.pop_cap(0),60)
        for b in list(g.buildings.values()):
            if b.kind in R.TRAINERS:
                g._remove(b)
        self.assertEqual(g.pop_cap(0),10)

    def test_beacon(self):
        g=empty_game()
        b=g._add_building(0,'beacon',(6,10))
        e=put(g,1,'scout',(15,10))
        self.assertFalse(g.visible(0,e))
        b.build_left=1
        step(g)
        self.assertTrue(g.visible(0,e))
        g._remove(b)
        g._update_vision()
        self.assertFalse(g.visible(0,e))

    def test_workshop_bonus_locked_at_enqueue(self):
        g=empty_game()
        b=g._add_building(0,'barracks',(6,10))
        b.build_left=0
        works=[g._add_building(0,'workshop',pos) for pos in [(10,10),(2,10)]]
        order=dict(op='train',kind='medic',building=b.id)
        g.apply_commands(0,[order])
        for w in works:
            w.build_left=0
        g.apply_commands(0,[order,dict(order,kind='scout')])
        for w in works:
            g._remove(w)
        self.assertEqual(b.queue,[['medic',8],['medic',6],['scout',4]])
        self.assertIsNone(g.workshop_for(b))

    def test_sdk(self):
        g=Game(generate('guild',7))
        info=GameInfo(g.init_info(1))
        obs=Obs(g.observe(1),info)
        self.assertEqual(set(UNIT_KINDS),set(info.UNITS))
        self.assertEqual(set(BUILDING_KINDS),set(info.BUILDINGS))
        self.assertEqual(info.damage('sapper','workshop'),48)
        b=obs.my_buildings('barracks')[0]
        self.assertTrue(b.accelerated)
        self.assertEqual(obs.train_time(b,'medic'),6)
        self.assertFalse(obs.my_units('medic')[0].can_fire)
        for kind in ('scout','medic','sapper'):
            self.assertTrue(obs.can_train(b,kind)[0])


if __name__=='__main__':
    unittest.main()
