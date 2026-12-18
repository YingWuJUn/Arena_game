"""Create an isolated contestant workspace.
python tools/make_workspace.py <dest_dir> [--start-clock]
Sparring bots are NOT copied: contestants test against them through tools/sparring_server.py (D72)."""
import os
import shutil
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STARTER = '''from arena_sdk import *


class Bot:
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
'''


def main():
    dest = os.path.abspath(sys.argv[1])
    if os.path.exists(dest) and os.listdir(dest):
        sys.exit(f'{dest} is not empty')
    os.makedirs(dest, exist_ok=True)
    ign = shutil.ignore_patterns('__pycache__', '*.pyc')
    for d in ('arena', 'sdk', 'viewer'):
        shutil.copytree(os.path.join(ROOT, d), os.path.join(dest, d), ignore=ign)
    os.makedirs(os.path.join(dest, 'tools'))
    for f in ('local_test.py', 'clock.py', 'replay_html.py'):
        shutil.copy2(os.path.join(ROOT, 'tools', f), os.path.join(dest, 'tools', f))
    for f in ('RULES.md', 'TASK.md'):
        shutil.copy2(os.path.join(ROOT, f), os.path.join(dest, f))
    with open(os.path.join(dest, 'bot.py'), 'w', encoding='utf-8') as f:
        f.write(STARTER)
    if '--start-clock' in sys.argv:
        with open(os.path.join(dest, '.clock_start'), 'w') as f:
            f.write(str(time.time()))
    print(dest)


if __name__ == '__main__':
    main()
