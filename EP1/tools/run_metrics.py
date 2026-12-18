import json, gzip, glob, collections, sys
run = sys.argv[1]
R = [json.loads(l) for l in open(f'{run}/results.jsonl', encoding='utf-8')]
n = len(R); rounds = [r['rounds'] for r in R]
out = []
out.append(f'- 局数 {n}，平均 {sum(rounds)/n:.1f} 回合；≤150 回合结束 {100*sum(x<=150 for x in rounds)/n:.1f}%；打满 600 回合 {100*sum(x>=600 for x in rounds)/n:.1f}%')
out.append(f'- 结束原因 {dict(collections.Counter(r["reason"] for r in R))}')
w = collections.Counter(r['winner'] for r in R)
out.append(f'- 先后手：p0 胜 {w[0]}，p1 胜 {w[1]}，平 {w[-1]}（p1 占 {100*w[1]/(w[0]+w[1]):.1f}%）')
c = collections.defaultdict(collections.Counter)
for r in R: c[(r['theme'], r['seed'])][r['winner']] += 1
out.append('- 各图 p1 胜率：' + '，'.join(f'{t}{s} {100*v[1]/(v[0]+v[1]):.0f}%' for (t, s), v in sorted(c.items())))
tot = collections.Counter(); wg = 0; wk = 0
for f in glob.glob(f'{run}/replays/*.gz'):
    fr = [json.loads(l) for l in gzip.open(f, 'rt', encoding='utf-8')]
    fr = [d for d in fr if 't' in d]
    bases = {b[0]: b[1] for b in fr[0]['b'] if b[2] == 'base'}
    had = False
    for d in fr:
        for e in d['ev']:
            if e[0] == 'wrath': tot['wrath'] += e[2]; had = True
            elif e[0] in ('hit', 'splash', 'charge') and e[2] in bases: tot['hits'] += e[3]
    wg += had
    if had and any(e[0] == 'wrath' for e in fr[-1]['ev']) and any(e[0] == 'die' and e[1] in bases for e in fr[-1]['ev']): wk += 1
s = tot['wrath'] + tot['hits']
out.append(f'- 天罚：出现在 {wg} 局（{100*wg/n:.1f}%），对基地伤害占比 {100*tot["wrath"]/max(1,s):.1f}%；最后一击回合有天罚的 {wk} 局')
print('\n'.join(out))
