"""python -m unittest tests.test_strategy"""
import json
import queue
import time
import unittest
from arena.mapgen import generate, GameMap
from arena.scenarios import TRIALS
from arena.engine import Game
from arena.match import BotProc
from arena.hexgrid import Grid
from sdk.arena_sdk import GameInfo
from tests.mirror_bot import MirrorBot


class TestStrategy(unittest.TestCase):
    def test_maps(self):
        for name in TRIALS:
            for seed in range(12):
                m = generate(name, seed)
                original = Game(m)
                restored = Game(GameMap.from_json(json.loads(json.dumps(m.to_json()))))
                self.assertEqual(original.snapshot(), restored.snapshot())
                self.assertEqual(m.to_json(), generate(name, seed).to_json())
                for p in (0, 1):
                    self.assertLessEqual(original.pop(p), original.pop_cap(p))
                self.assertTrue(all(m.terrain[c] == m.terrain[m.grid.mirror(c)] for c in m.terrain))

    def test_mirror(self):
        for name in ('bastion','guild'):
            for seed in (7,23):
                gm = Game(generate(name,seed))
                bots = [MirrorBot(gm.init_info(i)) for i in (0,1)]
                while gm.winner is None:
                    gm.step(*(bots[i].act(gm.observe(i)) for i in (0,1)))
                    def state(p):
                        return sorted((u.kind, u.hp, gm.norm(p,u.pos)) for u in gm.units.values() if u.owner == p)
                    self.assertEqual(state(0),state(1),(name,seed,gm.t))
                    self.assertEqual(gm.assets(0),gm.assets(1))
                self.assertEqual(gm.winner,-1)

    def test_old_sdk(self):
        for p in (0,1):
            d = Game(generate('plain',7)).init_info(p)
            del d['map']['base_cells']
            g = GameInfo(d)
            self.assertEqual(g.my_base_cells,[g.my_base])

    def test_visibility_across_base(self):
        grid = Grid()
        m = GameMap(grid,dict.fromkeys(grid.cells,'.'),[(1,2),(10,10)],[],[],'test',0)
        g = Game(m)
        b = g.buildings[g.base_id[1]]
        # Construct the two visibility sets explicitly to isolate targeting.
        gun = g._add_unit(0,'ballista',(4,10))
        g.vision[0] = {c for c in b.cells if g.edist(c,gun)>6}
        self.assertTrue(g.vision[0])
        self.assertEqual(g.enemies_in_range(0,gun.pos,6), [b])
        g.vision[0].clear()
        self.assertEqual(g.enemies_in_range(0,gun.pos,6), [])

    def test_separate_threats(self):
        gm = Game(generate('plain',7))
        a = gm.buildings[gm.base_id[0]]
        c,d = (6,8),(7,9)
        gm._add_unit(1,'knight',(3,8))
        gm._add_unit(1,'knight',(10,9))
        gm.vision[0] = set(gm.g.cells)
        self.assertEqual(gm.threat_at(0,c,a.kind,(c,d)),68)

    def test_reader_deadline(self):
        proc = BotProc.__new__(BotProc)
        proc.q = queue.Queue()
        now = time.perf_counter()
        for ts in [now-2,now]:
            proc.q.put((ts, '{"round":2,"cmds":[]}'))
        self.assertIsNotNone(proc.recv(2,now-1))
        self.assertIsNone(proc.recv(2,now-1))


if __name__ == '__main__':
    unittest.main()
