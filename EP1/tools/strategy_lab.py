"""Run a paired trial suite, or package an existing tournament with saved replays."""
import argparse
import base64
import csv
import gzip
import json
from collections import defaultdict
from pathlib import Path
import subprocess
import sys
from datetime import datetime

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from arena.mapgen import CONTEST_THEMES
from arena.rules import public_rules


def measure(header, frames, p):
    """Measure actual round-end positions. Do not estimate income from old replays."""
    units = header['rules']['UNITS']
    n = len(frames)
    start = header.get('initial') or frames[0]
    seat = lambda f: f.get('eco', [{}, {}])[p]
    total = lambda f: sum(units[u[2]]['cost'] for u in f['u'] if u[1] == p)
    t2 = 0 if seat(start).get('tech') == 0 else None
    loss = sites = damage = held = blocked = 0
    first_raid = None
    healing = siege = 0
    prev = start
    for f in frames:
        engineers = {u[0] for u in prev['u'] if u[1] == p and u[2] == 'sapper'}
        structures = {b[0] for b in prev['b'] + f['b'] if b[1] != p}
        survivors = {u[0] for u in f['u'] if u[1] == p}
        for ev in f['ev']:
            if ev[0] == 'heal' and ev[2] in survivors:
                healing += ev[3]
            if ev[0] == 'hit' and ev[1] in engineers and ev[2] in structures:
                siege += ev[3]
        alive = {u[0] for u in f['u']}
        loss += sum(units[u[2]]['cost'] for u in prev['u'] if u[1] == p and u[0] not in alive)
        sites += f['holy'].count(p)
        held += len(f['holy'])
        blocked += seat(f).get('blocked', 0)
        if t2 is None and any(e[:2] == ['upgraded', p] for e in f['ev']):
            t2 = f['t']
        enemy = next((b for b in prev['b'] if b[1] != p and b[2] == 'base'), None)
        if enemy:
            hp = next((b[5] for b in f['b'] if b[0] == enemy[0]), 0)
            delta = enemy[5] - hp
            if delta:
                damage += delta
                first_raid = first_raid or f['t']
        prev = f
    first = frames[:100]
    return dict(income100=sum(seat(f)['income'] for f in first) if n >= 100 and 'eco' in start else None,
                army100=total(first[-1]) if n >= 100 else None,
                site_pct=round(100 * sites / held, 1) if held else None, tech=t2,
                loss=loss, blocked=blocked if 'eco' in start else None,
                base_damage=damage, first_base_damage=first_raid,
                healed_hp=healing, sapper_hits_hp=siege)


def report(folder):
    games, rows, packs = [], [], []
    groups = defaultdict(list)
    for r in map(json.loads, (folder / 'results.jsonl').read_text('utf8').splitlines()):
        a, b = r['bots']
        tag = f"{a}__vs__{b}__{r['theme']}{r['seed']}.jsonl.gz"
        if Path(tag).name != tag:
            raise ValueError('invalid replay name')
        path = folder / 'replays' / tag
        g = dict(names=[a, b], theme=r['theme'], seed=r['seed'], winner=r.get('winner'),
                 rounds=r.get('rounds'), reason=r.get('reason'), flags=[], metrics=[], pack=None)
        games.append(g)
        groups[tuple(sorted([a,b])),r['theme'],r['seed']].append(g)
        if r.get('type') != 'result' or not path.is_file():
            g['flags'].append('对局错误或缺少录像')
            continue
        data = path.read_bytes()
        h, *frames, result = map(json.loads, gzip.decompress(data).splitlines())
        if result != r or h['bots'] != [a,b] or len(frames) != r['rounds']:
            raise ValueError('Replay mismatch: ' + tag)
        g['pack'] = len(packs)
        packs.append(base64.b64encode(data).decode())
        for p in (0, 1):
            m = measure(h, frames, p)
            for stat in ('built_castle', 'castle_hits', 'castle_trained'):
                m[stat] = r['stats'][p].get(stat,0)
            m['timeouts'] = r['timeouts'][p]
            m['errors'] = r['stats'][p].get('bot_errors', 0)
            if r['crashed'][p] or m['errors'] or m['timeouts'] > .01 * r['rounds']:
                g['flags'].append(('红' if p else '蓝') + '方运行异常')
            g['metrics'].append(m)
    for pair in groups.values():
        if len(pair) != 2 or pair[0]['names'] != pair[1]['names'][::-1]:
            for g in pair:
                g['flags'].append('未完成换边')
        elif any(g['flags'] for g in pair):
            for g in pair:
                if not g['flags']:
                    g['flags'].append('另一局异常')
    games.sort(key=lambda g:(g['theme'],g['seed'],sorted(g['names']),g['names']))
    for i, g in enumerate(games):
        for p, m in enumerate(g['metrics']):
            rows.append(dict(match=i+1, theme=g['theme'], seed=g['seed'], side=p, bot=g['names'][p],
                             opponent=g['names'][1-p], rounds=g['rounds'], valid=not g['flags'],
                             flags=' / '.join(g['flags']), score=.5 if g['winner']==-1 else int(g['winner']==p), **m))
    if rows:
        with (folder/'strategy.csv').open('w', newline='', encoding='utf-8-sig') as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0]))
            w.writeheader()
            w.writerows(rows)
    (folder/'strategy.json').write_text(json.dumps(games, ensure_ascii=False, indent=1),'utf8')
    if not packs:
        raise ValueError('No replays. Use --save-replays.')
    v = ROOT/'viewer'
    html = (v/'viewer3d.html').read_text('utf8')
    html = html.replace('/*THREE_JS*/', (v/'three.min.js').read_text('utf8').replace('</script', r'<\/script'))
    html = html.replace('/*LAB_DATA*/null',json.dumps(dict(games=games, packs=packs)).replace('</',r'<\/'))
    (folder/'Arena.html').write_text(html, 'utf8')
    print(folder/'Arena.html', len(games), 'games,', sum(not g['flags'] for g in games),'valid')


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('bots', nargs='*')
    ap.add_argument('--out', type=Path, default=ROOT/'runs'/datetime.now().strftime('lab_%Y%m%d_%H%M%S'))
    ap.add_argument('--report', type=Path, help='package existing run only')
    ap.add_argument('--seeds', nargs='+', type=int, default=[7,23])
    ap.add_argument('--themes', nargs='+', default=list(CONTEST_THEMES), choices=CONTEST_THEMES)
    ap.add_argument('--workers', type=int, default=2)
    args = ap.parse_args()
    if args.report:
        return report(args.report)
    if len(args.bots)<2 or any(not (Path(b)/'bot.py').exists() for b in args.bots):
        ap.error('provide at least two bot directories containing bot.py')
    if len(set(args.seeds))!=len(args.seeds) or len(set(args.themes))!=len(args.themes):
        ap.error('duplicate seeds/themes')
    args.out.mkdir(parents=True, exist_ok=False)
    (args.out/'rules.json').write_text(json.dumps(public_rules(),indent=2),'utf8')
    subprocess.run([sys.executable, '-X', 'utf8', str(ROOT/'tools/tournament.py'),*args.bots,
                    '--seeds',*map(str,args.seeds),'--themes',*args.themes,'--workers',str(args.workers),
                    '--save-replays','--out',str(args.out)],check=True)
    report(args.out)


if __name__ == '__main__':
    main()
