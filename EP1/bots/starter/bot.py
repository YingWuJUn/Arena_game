from arena_sdk import *


class Bot:
    """0-minute exam starter template given to every contestant."""

    def setup(self, game):
        self.game = game

    def act(self, obs):
        c = Commands()
        target = self.game.enemy_base
        for u in obs.my_units():
            if u.in_range:
                continue
            # greedy one step toward the enemy base; real pathfinding is up to you
            best = min((n for n in neighbors(u.pos) if self.game.walkable(n)),
                       key=lambda n: dist(n, target), default=None)
            if best is not None and dist(best, target) < dist(u.pos, target):
                c.step(u, [best])
        return c
