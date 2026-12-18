"""Turn a replay (.jsonl.gz) into one self-contained HTML file.
python tools/replay_html.py runs/x.jsonl.gz [out.html] [--2d] [--flat]
Default: 3D pixel viewer (viewer/viewer3d.html + viewer/three.min.js, inlined, works offline).
--2d: illustrated 2D viewer (viewer/viewer.html + viewer/sprites.json). --flat: old flat 2D drawing."""
import gzip
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
V = os.path.join(ROOT, 'viewer')


def read(name):
    with open(os.path.join(V, name), encoding='utf-8') as f:
        return f.read()


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    flags = set(a for a in sys.argv[1:] if a.startswith('--'))
    src = args[0]
    out = args[1] if len(args) > 1 else os.path.splitext(src.removesuffix('.gz'))[0] + '.html'
    if os.path.abspath(src) == os.path.abspath(out):
        raise ValueError('Output must differ from replay input')
    op = gzip.open if src.endswith('.gz') else open
    with op(src, 'rt', encoding='utf-8') as f:
        text = f.read()
    data = json.dumps(text).replace('</', '<\\/')
    if flags & {'--2d', '--flat'}:
        html = read('viewer.html').replace('/*REPLAY_DATA*/null', data)
        if '--flat' not in flags and os.path.exists(os.path.join(V, 'sprites.json')):
            html = html.replace('/*SPRITE_DATA*/null', read('sprites.json'))
    else:
        html = read('viewer3d.html').replace('/*REPLAY_DATA*/null', data)
        html = html.replace('/*THREE_JS*/', read('three.min.js').replace('</script', '<\\/script'))
    with open(out, 'w', encoding='utf-8') as f:
        f.write(html)
    print(out)


if __name__ == '__main__':
    main()
