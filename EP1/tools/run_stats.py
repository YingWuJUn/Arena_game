"""Per-bot play-style stats for one tournament run: unit mix, age-up rate, game length, peak army.

python tools/run_stats.py runs/ep1   ->  prints a markdown report and writes <run>/style_stats.json
Peak army = most own units alive at the same time in a game (needs <run>/replays).
"""
import collections
import gzip
import json
import os
import sys
from multiprocessing import Pool

UNITS = ['spear', 'shield', 'archer', 'knight', 'ballista', 'scout', 'medic', 'sapper']
CN = {'spear': '长枪', 'shield': '刀盾', 'archer': '弓手', 'knight': '骑士', 'ballista': '弩炮', 'scout': '斥候', 'medic': '医师', 'sapper': '工兵'}


def scan(path):
    peak = [0, 0]
    up = [None, None]
    for line in gzip.open(path, 'rt', encoding='utf-8'):
        d = json.loads(line)
        if 'u' in d:
            n = [0, 0]
            for u in d['u']:
                n[u[1]] += 1
            peak = [max(peak[0], n[0]), max(peak[1], n[1])]
        for e in d.get('ev') or []:
            if isinstance(e, list) and e and e[0] == 'upgraded' and up[e[1]] is None:
                up[e[1]] = d.get('t')
    return peak, up


def main():
    run = sys.argv[1]
    R = [json.loads(l) for l in open(os.path.join(run, 'results.jsonl'), encoding='utf-8') if l.strip()]
    files = [os.path.join(run, 'replays', f"{r['bots'][0]}__vs__{r['bots'][1]}__{r['theme']}{r['seed']}.jsonl.gz") for r in R]
    with Pool(8) as p:
        scans = p.map(scan, files, chunksize=20)
    S = collections.defaultdict(lambda: dict(n=0, rounds=0, up=0, up_t=[], peak=[], units=collections.Counter(),
                                             towers=0))
    tot = collections.Counter()
    for r, (peak, up) in zip(R, scans):
        for s, b in enumerate(r['bots']):
            x = S[b]
            x['n'] += 1
            x['rounds'] += r['rounds']
            x['peak'].append(peak[s])
            if up[s] is not None:
                x['up'] += 1
                x['up_t'].append(up[s])
            st = r['stats'][s]
            for u in UNITS:
                x['units'][u] += st.get('trained_' + u, 0)
                tot[u] += st.get('trained_' + u, 0)
            x['towers'] += st.get('built_tower', 0)
    allg = len(R)
    out = {}
    print(f'共 {allg} 局，平均 {sum(r["rounds"] for r in R) / allg:.1f} 回合；'
          f'打满 600 回合 {sum(r["rounds"] >= 600 for r in R) / allg * 100:.1f}%')
    T = sum(tot.values())
    print('全体训练兵种占比：' + '，'.join(f'{CN[u]} {tot[u] / max(1,T) * 100:.1f}%' for u in UNITS))
    allsides = sum(x['n'] for x in S.values())
    print(f'升级时代：{sum(x["up"] for x in S.values()) / allsides * 100:.1f}% 的“一方·一局”完成升级；'
          f'平均最大兵力 {sum(sum(x["peak"]) for x in S.values()) / allsides:.1f}')
    print()
    print('| bot | 平均回合 | 升级率 | 平均升级完成回合 | 平均最大兵力 | 场均训练 | ' + ' | '.join(CN[u] for u in UNITS) + ' | 场均哨塔 |')
    print('|---|---|---|---|---|---|' + '---|' * len(UNITS) + '---|')
    order = sorted(S, key=lambda b: -sum(x for x in S[b]['units'].values()))
    for b in order:
        x = S[b]
        n = x['n']
        tu = sum(x['units'].values()) or 1
        row = dict(games=n, avg_rounds=round(x['rounds'] / n, 1), upgrade_rate=round(x['up'] / n * 100, 1),
                   upgrade_round=round(sum(x['up_t']) / len(x['up_t']), 1) if x['up_t'] else None,
                   peak_army=round(sum(x['peak']) / n, 1), trained_per_game=round(tu / n, 1),
                   mix={u: round(x['units'][u] / tu * 100, 1) for u in UNITS}, towers_per_game=round(x['towers'] / n, 2))
        out[b] = row
        print(f"| {b} | {row['avg_rounds']} | {row['upgrade_rate']}% | {row['upgrade_round'] or '—'} | {row['peak_army']} | "
              f"{row['trained_per_game']} | " + ' | '.join(f"{row['mix'][u]}%" for u in UNITS) + f" | {row['towers_per_game']} |")
    json.dump(out, open(os.path.join(run, 'style_stats.json'), 'w', encoding='utf-8'), ensure_ascii=False, indent=1)


if __name__ == '__main__':
    main()
