"""Record a replay to MP4 by stepping the 3D viewer turn by turn (needs the site served, see make_site.py).

python tools/record_replay.py <replay file name> <out.mp4> [--base http://127.0.0.1:8800/site/] [--every 2] [--fps 15]
"""
import argparse
import os
import shutil
import subprocess
import tempfile

from playwright.sync_api import sync_playwright

ap = argparse.ArgumentParser()
ap.add_argument('replay')
ap.add_argument('out')
ap.add_argument('--base', default='http://127.0.0.1:8800/site/')
ap.add_argument('--every', type=int, default=2, help='one video frame every N turns')
ap.add_argument('--fps', type=int, default=15)
a = ap.parse_args()

tmp = tempfile.mkdtemp(prefix='rec_')
with sync_playwright() as p:
    b = p.chromium.launch(args=['--use-angle=swiftshader', '--enable-unsafe-swiftshader'])
    pg = b.new_page(viewport={'width': 1280, 'height': 760})
    pg.goto(a.base + 'viewer.html?r=' + a.replay)
    pg.wait_for_function('window.__arena && window.__arena.n > 0', timeout=60000)
    pg.evaluate("document.getElementById('follow').checked = false")
    n = pg.evaluate('window.__arena.n')
    k = 0
    for i in list(range(0, n, a.every)) + [n - 1]:
        pg.evaluate(f'window.__arena.snap({i})')
        pg.wait_for_timeout(30)
        pg.screenshot(path=os.path.join(tmp, f'{k:05d}.png'))
        k += 1
    b.close()
subprocess.run(['ffmpeg', '-y', '-loglevel', 'error', '-framerate', str(a.fps), '-i', os.path.join(tmp, '%05d.png'),
                '-vf', 'scale=1280:-2', '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '28', a.out], check=True)
shutil.rmtree(tmp, ignore_errors=True)
print(a.out, k, 'frames')
