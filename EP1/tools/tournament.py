"""Round-robin tournament + Bradley-Terry leaderboard.

python tools/tournament.py sparring/weak sparring/strong submissions/vanguard --themes plain swamp guild bastion --seeds 1 2 3 \
    --workers 8 --out runs/t1 [--save-replays]

Every pair plays every map twice (sides swapped, D-mirrored matches). Results go to <out>/results.jsonl,
the leaderboard to <out>/leaderboard.md and <out>/leaderboard.json.
Use --maps-dir to play on fixed map files (the 20 hidden evaluation maps) instead of generated ones.
"""
import argparse
import itertools
import json
import math
import os
import sys
from concurrent.futures import ProcessPoolExecutor, as_completed

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from arena.mapgen import generate, GameMap, CONTEST_THEMES  # noqa: E402
from arena.match import play  # noqa: E402


def apply_rules_patch(patch):
    """patch: {"HOLY_INCOME": 1, "UNITS.knight.cost": 80, ...} applied to arena.rules in this process."""
    from arena import rules as R
    for k, v in (patch or {}).items():
        parts = k.split('.')
        if len(parts) == 1:
            setattr(R, k, v)
        else:
            d = getattr(R, parts[0])
            for p in parts[1:-1]:
                d = d[p]
            d[parts[-1]] = v


def _job(args):
    b0, b1, mapd, replay, logdir = args
    m = GameMap.from_json(mapd)
    try:
        return play(b0, b1, m, replay, logdir)
    except Exception as e:  # keep the tournament alive
        return dict(type='error', bots=[os.path.basename(b0), os.path.basename(b1)], error=repr(e),
                    theme=m.theme, seed=m.seed)


def bradley_terry(names, games, prior=1.0, iters=2000):
    """games: list of (a, b, score_a) with score 1/0.5/0. Regularised by `prior` virtual draws
    against a reference player of strength 1. Returns {name: elo-like rating} (reference = 1000)."""
    idx = {n: i for i, n in enumerate(names)}
    k = len(names)
    w = [prior * 0.5] * k        # wins (draw = half)
    pairs = [[0.0] * k for _ in range(k)]
    for a, b, s in games:
        i, j = idx[a], idx[b]
        w[i] += s
        w[j] += 1 - s
        pairs[i][j] += 1
        pairs[j][i] += 1
    p = [1.0] * k
    for _ in range(iters):
        newp = []
        for i in range(k):
            den = prior / (p[i] + 1.0)
            for j in range(k):
                if pairs[i][j]:
                    den += pairs[i][j] / (p[i] + p[j])
            newp.append(w[i] / den if den > 0 else p[i])
        if max(abs(a - b) for a, b in zip(p, newp)) < 1e-10:
            p = newp
            break
        p = newp
    return {n: round(1000 + 400 * math.log10(max(p[idx[n]], 1e-9)), 1) for n in names}


def leaderboard(results, names):
    games = []
    for r in results:
        if r.get('type') != 'result':
            continue
        a, b = r['bots']
        s = 1.0 if r['winner'] == 0 else (0.0 if r['winner'] == 1 else 0.5)
        games.append((a, b, s, r['theme']))
    out = {'overall': bradley_terry(names, [g[:3] for g in games])}
    for th in sorted({g[3] for g in games}):
        out[th] = bradley_terry(names, [g[:3] for g in games if g[3] == th])
    mat = {a: {b: [0.0, 0] for b in names} for a in names}
    for a, b, s, _ in games:
        mat[a][b][0] += s
        mat[a][b][1] += 1
        mat[b][a][0] += 1 - s
        mat[b][a][1] += 1
    return out, mat, games


def write_board(out_dir, results, names):
    ratings, mat, games = leaderboard(results, names)
    order = sorted(names, key=lambda n: -ratings['overall'][n])
    themes = [t for t in ratings if t != 'overall']
    stat = {n: dict(timeouts=0, rounds=0, crashed=0, ms=[]) for n in names}
    for r in results:
        if r.get('type') != 'result':
            continue
        for i, n in enumerate(r['bots']):
            stat[n]['timeouts'] += r['timeouts'][i]
            stat[n]['rounds'] += r['rounds']
            stat[n]['crashed'] += int(r['crashed'][i])
            stat[n]['ms'].append(r['avg_ms'][i])
    lines = ['# 排行榜', '', f'{len(games)} 局', '',
             '| 名次 | bot | 评分 | ' + ' | '.join(themes) + ' | 胜/平/负 | 超时率 | 平均响应 ms |',
             '|---|---|---|' + '---|' * len(themes) + '---|---|---|']
    for rank, n in enumerate(order, 1):
        wdl = [0, 0, 0]
        for a, b, s, _ in games:
            if n in (a, b):
                my = s if a == n else 1 - s
                wdl[0 if my == 1 else (1 if my == 0.5 else 2)] += 1
        st = stat[n]
        to = st['timeouts'] / max(1, st['rounds'])
        ms = sum(st['ms']) / max(1, len(st['ms']))
        lines.append(f'| {rank} | {n} | {ratings["overall"][n]} | ' +
                     ' | '.join(str(ratings[t][n]) for t in themes) +
                     f' | {wdl[0]}/{wdl[1]}/{wdl[2]} | {to:.2%} | {ms:.2f} |')
    lines += ['', '## 胜率矩阵（行对列的得分率，平局算半场）', '',
              '| | ' + ' | '.join(order) + ' |', '|---|' + '---|' * len(order)]
    for a in order:
        row = []
        for b in order:
            s, n = mat[a][b]
            row.append('—' if a == b or n == 0 else f'{s / n:.0%} ({n})')
        lines.append(f'| {a} | ' + ' | '.join(row) + ' |')
    with open(os.path.join(out_dir, 'leaderboard.md'), 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines) + '\n')
    with open(os.path.join(out_dir, 'leaderboard.json'), 'w', encoding='utf-8') as f:
        json.dump(dict(ratings=ratings, matrix=mat), f, ensure_ascii=False, indent=1)
    return '\n'.join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('bots', nargs='+')
    ap.add_argument('--themes', nargs='+', default=list(CONTEST_THEMES))
    ap.add_argument('--seeds', nargs='+', type=int, default=[1, 2, 3])
    ap.add_argument('--maps-dir', default=None)
    ap.add_argument('--workers', type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument('--out', default=os.path.join(ROOT, 'runs', 'tournament'))
    ap.add_argument('--save-replays', action='store_true')
    ap.add_argument('--symmetric', action='store_true', help='old point-symmetric maps (D76 default is asymmetric)')
    ap.add_argument('--rules', default=None, help='JSON rule patch (balance experiments), e.g. {"HOLY_INCOME": 1}')
    ap.add_argument('--replace-bots', nargs='+', default=None,
                    help='only play games involving at least one of these bot names')
    ap.add_argument('--base-results', default=None,
                    help='existing results.jsonl to keep non-replaced games from verbatim')
    a = ap.parse_args()
    patch = json.loads(a.rules) if a.rules else None
    if patch:
        apply_rules_patch(patch)
    bots = [os.path.abspath(b) for b in a.bots]
    names = [os.path.basename(os.path.normpath(b)) for b in bots]
    assert len(set(names)) == len(names), 'bot folder names must be unique'
    bot_names = dict(zip(bots, names))
    name_set = set(names)
    replace_set = set(a.replace_bots or [])
    unknown = sorted(replace_set - name_set)
    if unknown:
        ap.error(f'--replace-bots contains unknown bot(s): {", ".join(unknown)}')
    if a.maps_dir:
        maps = []
        for fn in sorted(os.listdir(a.maps_dir)):
            if fn.endswith('.json'):
                with open(os.path.join(a.maps_dir, fn), encoding='utf-8') as f:
                    maps.append(json.load(f))
    else:
        maps = [generate(t, s, symmetric=a.symmetric).to_json() for t in a.themes for s in a.seeds]
    map_keys = {(m['theme'], m['seed']) for m in maps}
    kept_raw = []
    kept_results = []
    kept_keys = set()
    if a.base_results:
        with open(a.base_results, encoding='utf-8') as bf:
            for line in bf:
                raw = line.rstrip('\r\n')
                if not raw.strip():
                    continue
                try:
                    rec = json.loads(raw)
                except ValueError:
                    continue
                if rec.get('type') != 'result':
                    continue
                rbots = rec.get('bots')
                if not isinstance(rbots, list) or len(rbots) != 2:
                    continue
                if not all(b in name_set for b in rbots):
                    continue
                if any(b in replace_set for b in rbots):
                    continue
                key = (rbots[0], rbots[1], rec.get('theme'), rec.get('seed'))
                if (key[2], key[3]) not in map_keys or key in kept_keys:
                    continue
                kept_raw.append(raw)
                kept_results.append(rec)
                kept_keys.add(key)
    os.makedirs(a.out, exist_ok=True)
    if patch:
        with open(os.path.join(a.out, 'rules_patch.json'), 'w', encoding='utf-8') as f:
            json.dump(patch, f, ensure_ascii=False, indent=1)
    jobs = []
    rep_dir = os.path.join(a.out, 'replays')
    log_dir = os.path.join(a.out, 'logs')
    os.makedirs(log_dir, exist_ok=True)
    if a.save_replays:
        os.makedirs(rep_dir, exist_ok=True)
    for (i, b0), (j, b1) in itertools.combinations(enumerate(bots), 2):
        for m in maps:
            for x, y in ((b0, b1), (b1, b0)):
                nx, ny = bot_names[x], bot_names[y]
                if replace_set:
                    if nx not in replace_set and ny not in replace_set:
                        continue
                elif a.base_results:
                    if (nx, ny, m['theme'], m['seed']) in kept_keys:
                        continue
                tag = f'{nx}__vs__{ny}__{m["theme"]}{m["seed"]}'
                rp = os.path.join(rep_dir, tag + '.jsonl.gz') if a.save_replays else None
                ld = os.path.join(log_dir, tag)
                os.makedirs(ld, exist_ok=True)
                jobs.append((x, y, m, rp, ld))
    if a.base_results or a.replace_bots:
        print(f'kept {len(kept_raw)} base games + playing {len(jobs)} new games = {len(kept_raw) + len(jobs)} total',
              flush=True)
    print(f'{len(jobs)} games, {a.workers} workers', flush=True)
    results = list(kept_results)
    with open(os.path.join(a.out, 'results.jsonl'), 'w', encoding='utf-8') as rf:
        for raw in kept_raw:
            rf.write(raw + '\n')
        rf.flush()
        if jobs:
            with ProcessPoolExecutor(a.workers, initializer=apply_rules_patch, initargs=(patch,)) as ex:
                futs = [ex.submit(_job, j) for j in jobs]
                for n, f in enumerate(as_completed(futs), 1):
                    r = f.result()
                    results.append(r)
                    rf.write(json.dumps(r, ensure_ascii=False) + '\n')
                    rf.flush()
                    if n % 10 == 0 or n == len(jobs):
                        print(f'  {n}/{len(jobs)}', flush=True)
    board = write_board(a.out, results, names)
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(errors='replace')
    print(board)


if __name__ == '__main__':
    main()
