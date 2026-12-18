"""Per-round timing, in-process (no pipes): engine step, observations, and each bot's act().
python tools/timing.py submissions/hydrogen sparring/weak --theme plain --seed 102"""
import argparse, importlib.util, os, sys, time
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT); sys.path.insert(0, os.path.join(ROOT, 'sdk'))
import arena_sdk
from arena.engine import Game
from arena.mapgen import generate


def load(folder, name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(folder, 'bot.py'))
    m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m); return m.Bot()


def s(x):
    x = sorted(x); n = len(x)
    return f'avg {1000*sum(x)/n:6.2f} ms | median {1000*x[n//2]:6.2f} | p99 {1000*x[min(n-1,int(n*.99))]:6.2f} | max {1000*x[-1]:6.2f}'


ap = argparse.ArgumentParser(); ap.add_argument('b0'); ap.add_argument('b1')
ap.add_argument('--theme', default='plain'); ap.add_argument('--seed', type=int, default=102)
a = ap.parse_args()
g = Game(generate(a.theme, a.seed))
infos = [arena_sdk.GameInfo(g.init_info(p)) for p in (0, 1)]
bots = [load(a.b0, 'b0'), load(a.b1, 'b1')]
for b, gi in zip(bots, infos): b.setup(gi)
T = {'step': [], 'obs': [], 'bot0': [], 'bot1': [], 'units': []}
while True:
    t = time.perf_counter(); o = [g.observe(0), g.observe(1)]; T['obs'].append(time.perf_counter() - t)
    cmds = []
    for p in (0, 1):
        t = time.perf_counter(); ob = arena_sdk.Obs(o[p], infos[p]); out = bots[p].act(ob)
        if isinstance(out, arena_sdk.Commands): out = out.to_list(ob)
        T[f'bot{p}'].append(time.perf_counter() - t); cmds.append(out)
    t = time.perf_counter(); done = g.step(*cmds); T['step'].append(time.perf_counter() - t)
    T['units'].append(len(g.units))
    if done: break
print(f'{a.theme} {a.seed}: {g.t} rounds, winner {g.winner}, peak units on map {max(T["units"])}')
print('engine step      ', s(T['step']))
print('engine 2 obs     ', s(T['obs']))
print('engine total     ', s([x + y for x, y in zip(T['step'], T['obs'])]))
print(f'bot0 act ({os.path.basename(a.b0)})', s(T['bot0'][1:]))
print(f'bot1 act ({os.path.basename(a.b1)})', s(T['bot1'][1:]))
