"""Run one match between two bot folders as subprocesses (JSON lines over stdin/stdout).

python -m arena.match sparring/weak sparring/strong --theme plain --seed 1 --out replays/x.jsonl.gz
"""
import argparse
import gzip
import json
import os
import queue
import subprocess
import sys
import threading
import time

from . import rules as R
from .engine import Game
from .mapgen import generate, GameMap

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HARNESS = os.path.join(ROOT, 'sdk', 'run_bot.py')
TIME_LIMIT = 0.050          # D70
FIRST_LIMIT = 2.0           # D42/D66: setup + first round


def _jsonable(o):
    if isinstance(o, tuple):
        return list(o)
    raise TypeError(type(o))


class BotProc:
    def __init__(self, folder, log_path=None):
        self.folder = os.path.abspath(folder)
        self.q = queue.Queue()
        env = {k: v for k, v in os.environ.items() if k.upper() in ('PATH', 'SYSTEMROOT', 'TEMP', 'TMP', 'PYTHONIOENCODING')}
        env['PYTHONIOENCODING'] = 'utf-8'
        env['ARENA_SDK'] = os.path.join(ROOT, 'sdk')
        self.log = open(log_path, 'w', encoding='utf-8') if log_path else subprocess.DEVNULL
        flags = 0x08000000 if os.name == 'nt' else 0      # CREATE_NO_WINDOW
        self.p = subprocess.Popen([sys.executable, '-I', '-u', HARNESS, self.folder], cwd=self.folder,
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log,
                                  env=env, text=True, encoding='utf-8', bufsize=1, creationflags=flags)
        self.alive = True
        self.th = threading.Thread(target=self._reader, daemon=True)
        self.th.start()
        self.timeouts = 0
        self.resp_times = []
        self.errors = 0

    def _reader(self):
        try:
            for line in self.p.stdout:
                self.q.put((time.perf_counter(), line))
        except Exception:
            pass
        self.alive = False
        self.q.put(None)

    def send(self, msg):
        if not self.alive:
            return
        try:
            self.p.stdin.write(json.dumps(msg, separators=(',', ':'), default=_jsonable) + '\n')
            self.p.stdin.flush()
        except (BrokenPipeError, OSError):
            self.alive = False

    def recv(self, rnd, deadline):
        """wait for the reply to round `rnd` until `deadline` (perf_counter). Older replies are discarded."""
        while True:
            left = deadline - time.perf_counter()
            # An on-time reply may be queued while we wait for the other player.
            try:
                item = self.q.get(timeout=max(0, left))
            except queue.Empty:
                return None
            if item is None:
                return None
            ts, line = item
            if ts > deadline:
                return None
            try:
                msg = json.loads(line)
            except ValueError:
                self.errors += 1
                continue
            if msg.get('round') == rnd:
                msg['_ts'] = ts
                return msg
            # late reply for an earlier round (D64): drop it

    def close(self):
        try:
            self.p.stdin.close()
        except Exception:
            pass
        try:
            self.p.wait(timeout=1)
        except Exception:
            self.p.kill()
        if self.log is not subprocess.DEVNULL:
            self.log.close()


def play(bot0, bot1, gmap, replay_path=None, log_dir=None, time_limit=TIME_LIMIT, first_limit=FIRST_LIMIT,
         max_rounds=R.MAX_ROUNDS):
    g = Game(gmap)
    names = [os.path.basename(os.path.normpath(b)) for b in (bot0, bot1)]
    procs = [BotProc(b, os.path.join(log_dir, f'p{i}_{names[i]}.log') if log_dir else None)
             for i, b in enumerate((bot0, bot1))]
    rf = gzip.open(replay_path, 'wt', encoding='utf-8') if replay_path else None
    try:
        if rf:
            rf.write(json.dumps(dict(type='header', bots=names, initial=g.snapshot(), map=gmap.to_json(), rules=R.public_rules()),
                                default=_jsonable) + '\n')
        for i in (0, 1):
            procs[i].send(g.init_info(i))
        # the init reply is optional: setup time counts against the first-round budget
        while True:
            rnd = g.t + 1
            obs = [g.observe(0), g.observe(1)]
            starts = []
            for i in (0, 1):
                starts.append(time.perf_counter())
                procs[i].send(obs[i])
            limit = first_limit if rnd == 1 else time_limit
            cmds = [None, None]
            faults = [None, None]
            for i in (0, 1):
                msg = procs[i].recv(rnd, starts[i] + limit)
                if msg is None:
                    faults[i] = 'timeout'
                    procs[i].timeouts += 1
                    g.players[i].stats['timeouts'] += 1
                else:
                    procs[i].resp_times.append(msg['_ts'] - starts[i])
                    if msg.get('error'):
                        faults[i] = msg['error']
                        g.players[i].stats['bot_errors'] += 1
                    cmds[i] = msg.get('cmds')
            done = g.step(cmds[0], cmds[1])
            if rf:
                rf.write(json.dumps(dict(g.snapshot(), faults=faults), separators=(',', ':'), default=_jsonable) + '\n')
            if done or g.t >= max_rounds:
                break
        if g.winner is None:
            g._check_end()
        res = dict(type='result', winner=g.winner, reason=g.end_reason, rounds=g.t, bots=names,
                   theme=gmap.theme, seed=gmap.seed,
                   base_hp=[g.buildings[b].hp if b in g.buildings else 0 for b in g.base_id],
                   assets=[g.assets(0), g.assets(1)],
                   stats=[dict(g.players[i].stats) for i in (0, 1)],
                   timeouts=[p.timeouts for p in procs], crashed=[not p.alive for p in procs],
                   avg_ms=[round(1000 * sum(p.resp_times) / max(1, len(p.resp_times)), 2) for p in procs],
                   max_ms=[round(1000 * max(p.resp_times or [0]), 2) for p in procs])
        if rf:
            rf.write(json.dumps(res) + '\n')
        return res
    finally:
        if rf:
            rf.close()
        for p in procs:
            p.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bot0')
    ap.add_argument('bot1')
    ap.add_argument('--theme', default='plain')
    ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--map', help='map json file (overrides theme/seed)')
    ap.add_argument('--out', default=None, help='replay .jsonl.gz')
    ap.add_argument('--logs', default=None)
    a = ap.parse_args()
    if a.map:
        with open(a.map, encoding='utf-8') as f:
            m = GameMap.from_json(json.load(f))
    else:
        m = generate(a.theme, a.seed)
    if a.logs:
        os.makedirs(a.logs, exist_ok=True)
    if a.out:
        os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    res = play(a.bot0, a.bot1, m, a.out, a.logs)
    print(json.dumps(res, ensure_ascii=False))


if __name__ == '__main__':
    main()
