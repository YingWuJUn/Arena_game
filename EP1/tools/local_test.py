"""Local test for contestants: your bot.py vs the sparring bots (weak / strong).

python tools/local_test.py                     # 16 games: 4 maps x both sides x weak/strong
python tools/local_test.py -n 30 --replay      # more games, keep replays of the first two in replays/
python tools/local_test.py --opponent strong   # only one sparring bot

The sparring bots run in the organiser's sparring service; local examples are under sparring/.
Every run first backs up bot.py to backups/ (D13) and appends a line to test_log.jsonl.
If no game produced an exception or crash, bot.py is also copied to last_valid/bot.py (D57).
You can also play your own versions against each other locally with python -m arena.match.
"""
import argparse
import base64
import json
import os
import shutil
import sys
import time
import urllib.request

WS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
URL = os.environ.get('ARENA_SPARRING_URL', 'http://127.0.0.1:8765')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-n', type=int, default=16)
    ap.add_argument('--replay', action='store_true', help='save replays of the first 2 games to replays/')
    ap.add_argument('--opponent', default=None, help='weak / strong')
    a = ap.parse_args()
    bot = os.path.join(WS, 'bot.py')
    if not os.path.exists(bot):
        sys.exit('bot.py not found')
    os.makedirs(os.path.join(WS, 'backups'), exist_ok=True)
    n_prev = len(os.listdir(os.path.join(WS, 'backups')))
    stamp = time.strftime('%Y%m%d-%H%M%S')
    shutil.copy2(bot, os.path.join(WS, 'backups', f'{n_prev + 1:04d}_{stamp}.py'))
    src = open(bot, encoding='utf-8').read()
    req = json.dumps(dict(bot=src, n=a.n, opponent=a.opponent, replays=2 if a.replay else 0)).encode()
    t0 = time.time()
    try:
        with urllib.request.urlopen(urllib.request.Request(URL + '/test', data=req, headers={'Content-Type': 'application/json'}),
                                    timeout=1800) as r:
            res = json.loads(r.read())
    except Exception as e:
        sys.exit(f'sparring service not reachable at {URL}: {e}')
    if 'error' in res:
        sys.exit('sparring service error: ' + res['error'])
    games = res['games']
    score, errors, shown = {}, 0, False
    for i, r in enumerate(games):
        side = r['side']
        out = 'W' if r['winner'] == side else ('D' if r['winner'] == -1 else 'L')
        s = score.setdefault(r['opp'], [0, 0, 0])
        s['WDL'.index(out)] += 1
        errors += r['exceptions'] + int(r['crashed'][side])
        print(f"game {i}: vs {r['opp']:7s} {r['theme']:8s} seed {r['seed']:6d} side {side}  {out}  "
              f"{r['reason']:15s} rounds {r['rounds']:3d}  base {r['base_hp']}  timeouts {r['timeouts'][side]}  "
              f"avg {r['avg_ms'][side]} ms  max {r['max_ms'][side]} ms  exceptions {r['exceptions']}")
        if r['exceptions'] and not shown:
            shown = True
            print('---- first exception ----\n' + r['first_exception'] + '\n-------------------------')
    if res.get('replays'):
        os.makedirs(os.path.join(WS, 'replays'), exist_ok=True)
        for name, b64 in res['replays'].items():
            p = os.path.join(WS, 'replays', f'{stamp}_{name}')
            with open(p, 'wb') as f:
                f.write(base64.b64decode(b64))
            print('replay:', p)
    print('summary (W/D/L):', score, f'{time.time() - t0:.1f}s')
    if errors == 0:
        os.makedirs(os.path.join(WS, 'last_valid'), exist_ok=True)
        shutil.copy2(bot, os.path.join(WS, 'last_valid', 'bot.py'))
        print('no exceptions: saved to last_valid/bot.py')
    else:
        print(f'{errors} exceptions/crashes: last_valid/bot.py NOT updated')
    with open(os.path.join(WS, 'test_log.jsonl'), 'a', encoding='utf-8') as f:
        f.write(json.dumps(dict(n=n_prev + 1, time=stamp, games=len(games), score=score, errors=errors,
                                timeouts=sum(r['timeouts'][r['side']] for r in games),
                                avg_ms=round(sum(r['avg_ms'][r['side']] for r in games) / len(games), 3))) + '\n')


if __name__ == '__main__':
    main()
