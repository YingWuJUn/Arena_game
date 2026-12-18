"""Sparring service: contestants test against sparring bots they cannot read.

Run it as the organiser, outside every contestant workspace:
    python tools/sparring_server.py --port 8765

POST /test  {"bot": "<bot.py source>", "n": 8, "opponent": null, "replays": 2}
  -> {"games": [...per game result...], "replays": {"name": "<base64 jsonl.gz>"}}
GET /opponents -> ["strong", "weak"]
Only 127.0.0.1 is served. Each request runs in a fresh temp folder; the sparring source never leaves this process.
"""
import argparse
import base64
import json
import os
import random
import shutil
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from arena.mapgen import generate, CONTEST_THEMES as THEMES  # noqa: E402
from arena.match import play  # noqa: E402

SPARRING = None
POOL = None
MAX_GAMES = 60


def _game(args):
    me, opp, theme, seed, side, rep, logdir = args
    b = (me, opp) if side == 0 else (opp, me)
    r = play(b[0], b[1], generate(theme, seed), rep, logdir)
    r['side'] = side
    r['opp'] = os.path.basename(opp)
    log = os.path.join(logdir, f'p{side}_mybot.log')
    txt = open(log, encoding='utf-8', errors='replace').read() if os.path.exists(log) else ''
    r['exceptions'] = txt.count('Traceback')
    i = txt.find('Traceback')
    r['first_exception'] = txt[max(0, i - 200):i + 1500] if i >= 0 else ''
    r['bot_log_tail'] = txt[-1500:]
    return r


def opponents():
    return sorted(d for d in os.listdir(SPARRING) if os.path.isfile(os.path.join(SPARRING,d,'bot.py')))


def run_test(req):
    n = max(1, min(MAX_GAMES, int(req.get('n', 8))))
    opps = opponents()
    if req.get('opponent'):
        opps = [o for o in opps if o == req['opponent']]
        if not opps:
            return {'error': 'unknown opponent'}
    want_rep = max(0, min(5, int(req.get('replays', 0))))
    tmp = tempfile.mkdtemp(prefix='spar_')
    try:
        me = os.path.join(tmp, 'mybot')
        os.makedirs(me)
        with open(os.path.join(me, 'bot.py'), 'w', encoding='utf-8') as f:
            f.write(req['bot'])
        rng = random.Random()
        jobs = []
        seeds = {}
        for i in range(n):
            opp = os.path.join(SPARRING, opps[i % len(opps)])
            pair, side = divmod(i // len(opps), 2)
            theme = THEMES[pair % len(THEMES)]
            seed = seeds.setdefault(pair, rng.randrange(10 ** 6))
            rep = os.path.join(tmp, f'g{i}_{opps[i % len(opps)]}_{theme}{seed}.jsonl.gz') if i < want_rep else None
            ld = os.path.join(tmp, 'logs', str(i))
            os.makedirs(ld)
            jobs.append((me, opp, theme, seed, side, rep, ld))
        games = list(POOL.map(_game, jobs))
        reps = {}
        for j in jobs:
            if j[5] and os.path.exists(j[5]):
                with open(j[5], 'rb') as f:
                    reps[os.path.basename(j[5])] = base64.b64encode(f.read()).decode()
        return {'games': games, 'replays': reps}
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


class H(BaseHTTPRequestHandler):
    def _send(self, code, obj):
        b = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        if self.path == '/opponents':
            return self._send(200, opponents())
        self._send(404, {'error': 'not found'})

    def do_POST(self):
        if self.path != '/test':
            return self._send(404, {'error': 'not found'})
        try:
            ln = int(self.headers.get('Content-Length', 0))
            if ln > 2_000_000:
                return self._send(413, {'error': 'bot too large'})
            req = json.loads(self.rfile.read(ln))
            self._send(200, run_test(req))
        except Exception as e:
            self._send(500, {'error': repr(e)})

    def log_message(self, *a):
        pass


def main():
    global SPARRING, POOL
    ap = argparse.ArgumentParser()
    ap.add_argument('--sparring', default=os.path.join(ROOT,'sparring'))
    ap.add_argument('--port', type=int, default=8765)
    ap.add_argument('--workers', type=int, default=6)
    a = ap.parse_args()
    SPARRING = os.path.abspath(a.sparring)
    POOL = ProcessPoolExecutor(a.workers)
    print('sparring:', opponents(), 'on 127.0.0.1:%d' % a.port, flush=True)
    ThreadingHTTPServer(('127.0.0.1', a.port), H).serve_forever()


if __name__ == '__main__':
    main()
