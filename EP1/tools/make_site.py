"""Build a static replay site for one tournament run.

python tools/make_site.py runs/ep1 [--baseline strong] [--title "第 1 期"]

Writes <run>/site/index.html (leaderboard + every game, filterable, with round counts) and
<run>/site/viewer.html (3D viewer that loads ../replays/<file> from ?r=...).
Serve the run folder over HTTP, e.g.  python -m http.server 8800 -d runs/ep1  ->  http://127.0.0.1:8800/site/
"""
import argparse
import collections
import json
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
V = os.path.join(ROOT, 'viewer')

NAMES = {
    'sparring_strong': ('强档陪练', '基准标杆'),
    'sparring_weak': ('弱档陪练', '0 分基准锚点'),
    'strong': ('强档陪练 · strong', '基准标杆'),
    'weak': ('弱档陪练 · weak', '0 分基准锚点'),
    'vanguard': ('Vanguard', '公开 8 兵种示例'),
    'starter': ('Starter', '0 分钟初始模板'),
    'idle': ('Idle', '空载测试 bot'),
    'hydrogen': ('Gemini 4 Hydrogen', 'xhigh'),
    'terra': ('GPT-6.1 Terra', 'xhigh'),
    'ember11': ('Muse Ember 1.1', 'max'),
    'sonnet55': ('Claude Sonnet 5.5', 'max'),
    'dsflash_api': ('DeepSeek V4.1 Flash (1214)', 'max'),
    'ergo10': ('Ergo 1.0', 'max'),
    'luna': ('GPT-6 Luna', 'max'),
    'haiku55': ('Claude Haiku 5.5', 'max'),
    'minimaxm4': ('MiniMax M4', 'max'),
    'dspro_api': ('DeepSeek V4 Pro', 'max'),
    'qwen4max': ('Qwen4 Max', 'xhigh'),
}
THEMES = {'guild': '边境要塞', 'frontier': '逐矿荒原', 'crossfire': '双河遭遇', 'bastion': '双城围攻', 'reversal': '逆风王座', 'plain': '平原', 'valley': '山谷', 'swamp': '沼泽', 'bridges': '三桥'}   # old names kept for past episodes
REASONS = {'base_destroyed': '摧毁基地', 'base_hp': '时间到·比基地血量', 'assets': '时间到·比资产',
           'assets_draw': '时间到·资产相同', 'draw': '平局', 'crash': '崩溃'}


def read(name):
    with open(os.path.join(V, name), encoding='utf-8') as f:
        return f.read()


def build_viewer():
    html = read('viewer3d.html')
    html = html.replace('/*THREE_JS*/', read('three.min.js').replace('</script', '<\\/script'))
    html = html.replace('<h1>史诗AI战争模拟器 · 回放</h1>',
                        '<a href="index.html" style="color:#9a978f;text-decoration:none">← 积分榜</a>'
                        '<h1>史诗AI战争模拟器 · 回放</h1>')
    loader = """if (EMBED) load(EMBED);
else {
  const q = new URLSearchParams(location.search).get('r');
  if (q) {
    $('drop').textContent = '回放加载中…';
    fetch('../replays/' + encodeURIComponent(q)).then(r => { if (!r.ok) throw new Error(r.status); return r.arrayBuffer(); })
      .then(async buf => {
        const b = new Uint8Array(buf);
        if (b[0] === 0x1f && b[1] === 0x8b) return new Response(new Blob([buf]).stream().pipeThrough(new DecompressionStream('gzip'))).text();
        return new TextDecoder().decode(buf);
      })
      .then(load).catch(e => { $('drop').textContent = '回放加载失败：' + e; });
  }
}"""
    assert 'if (EMBED) load(EMBED);' in html
    html = html.replace('if (EMBED) load(EMBED);', loader)
    return html


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('run')
    ap.add_argument('--baseline', default='strong')
    ap.add_argument('--title', default='第 1 期')
    a = ap.parse_args()

    results = [json.loads(l) for l in open(os.path.join(a.run, 'results.jsonl'), encoding='utf-8') if l.strip()]
    rating = {}
    lb = os.path.join(a.run, 'leaderboard.json')
    if os.path.exists(lb):
        rating = json.load(open(lb, encoding='utf-8')).get('ratings', {}).get('overall', {})

    st = collections.defaultdict(lambda: dict(w=0, d=0, l=0, rounds=0, n=0, timeouts=0))
    games = []
    for i, r in enumerate(results):
        a0, a1 = r['bots']
        for s, b in enumerate((a0, a1)):
            x = st[b]
            x['n'] += 1
            x['rounds'] += r['rounds']
            x['timeouts'] += r['timeouts'][s]
            if r['winner'] == -1:
                x['d'] += 1
            elif r['winner'] == s:
                x['w'] += 1
            else:
                x['l'] += 1
        games.append([i + 1, r['theme'], r['seed'], a0, a1, r['winner'], r['reason'], r['rounds'],
                      f"{a0}__vs__{a1}__{r['theme']}{r['seed']}.jsonl.gz", r['base_hp']])
    base = st.get(a.baseline, {}).get('w', 0)
    board = []
    for b, x in st.items():
        board.append(dict(bot=b, name=NAMES.get(b, (b, ''))[0], note=NAMES.get(b, (b, ''))[1],
                          w=x['w'], d=x['d'], l=x['l'], n=x['n'], score=x['w'] - base,
                          avg_rounds=round(x['rounds'] / x['n'], 1), rating=rating.get(b),
                          sparring=b in ('strong', 'medium', 'weak')))
    board.sort(key=lambda r: (-r['score'], r['l']))
    data = dict(title=a.title, baseline=a.baseline, baseline_wins=base, board=board, games=games,
                names={k: v[0] for k, v in NAMES.items()}, themes=THEMES, reasons=REASONS)

    out = os.path.join(a.run, 'site')
    os.makedirs(out, exist_ok=True)
    page = open(os.path.join(ROOT, 'tools', 'site_index.html'), encoding='utf-8').read()
    page = page.replace('/*SITE_DATA*/null', json.dumps(data, ensure_ascii=False).replace('</', '<\\/'))
    with open(os.path.join(out, 'index.html'), 'w', encoding='utf-8') as f:
        f.write(page)
    with open(os.path.join(out, 'viewer.html'), 'w', encoding='utf-8') as f:
        f.write(build_viewer())
    print(out, len(games), 'games')


if __name__ == '__main__':
    main()
