"""How much time is left?  python tools/clock.py"""
import os
import time

WS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOTAL, MIN_SUBMIT = 90 * 60, 75 * 60
p = os.path.join(WS, '.clock_start')
if not os.path.exists(p):
    with open(p, 'w') as f:
        f.write(str(time.time()))
start = float(open(p).read().strip())
used = time.time() - start
print(f'used {int(used // 60)} min {int(used % 60)} s; left {max(0, int((TOTAL - used) // 60))} min')
if used < MIN_SUBMIT:
    print(f'you may NOT submit yet: submission opens after {MIN_SUBMIT // 60} min '
          f'(in {int((MIN_SUBMIT - used) // 60) + 1} min). Keep improving and testing.')
elif used < TOTAL:
    print('you may submit now. At 90 min bot.py is frozen automatically.')
else:
    print('time is up: bot.py is frozen.')
