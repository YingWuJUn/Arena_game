"""Bot harness. Started by the match runner as:  python -I -u run_bot.py <bot_folder>
Loads <bot_folder>/bot.py, which must define class Bot with  setup(self, game)  and  act(self, obs).
Protocol: one JSON object per line. Engine -> bot: {"type":"init",...} then {"type":"round",...} each round.
Bot -> engine: {"round": n, "cmds": [...]} . Only the newest observation is answered; stale ones are skipped.
print() inside the bot goes to the log file (stderr), never to the engine.
"""
import importlib.util
import json
import os
import sys
import threading
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import arena_sdk  # noqa: E402

proto_out = sys.stdout
sys.stdout = sys.stderr            # bot prints go to the log

folder = os.path.abspath(sys.argv[1])
sys.path.insert(0, folder)

latest = [None]
cond = threading.Condition()
closed = [False]


def reader():
    for line in sys.stdin:
        try:
            msg = json.loads(line)
        except ValueError:
            continue
        with cond:
            if msg.get('type') == 'init':
                init_q.append(msg)
            else:
                latest[0] = msg
            cond.notify()
    with cond:
        closed[0] = True
        cond.notify()


init_q = []
threading.Thread(target=reader, daemon=True).start()


def reply(rnd, cmds, error=None):
    proto_out.write(json.dumps({'round': rnd, 'cmds': cmds, 'error': error}, separators=(',', ':'), default=list) + '\n')
    proto_out.flush()


def main():
    with cond:
        while not init_q and not closed[0]:
            cond.wait()
        if closed[0] and not init_q:
            return
        init = init_q.pop(0)
    game = arena_sdk.GameInfo(init)
    bot = None
    try:
        src = os.path.join(folder, 'bot.py')
        if os.path.exists(src):
            spec = importlib.util.spec_from_file_location('bot', src)
        else:   # sparring bots are shipped compiled only
            from importlib.machinery import SourcelessFileLoader
            pyc = os.path.join(folder, 'bot.pyc')
            spec = importlib.util.spec_from_file_location('bot', pyc, loader=SourcelessFileLoader('bot', pyc))
        mod = importlib.util.module_from_spec(spec)
        sys.modules['bot'] = mod
        spec.loader.exec_module(mod)
        candidate = mod.Bot()
        if hasattr(candidate, 'setup'):
            candidate.setup(game)
        bot = candidate
    except Exception:
        traceback.print_exc()
    while True:
        with cond:
            while latest[0] is None and not closed[0]:
                cond.wait()
            if latest[0] is None:
                return
            msg, latest[0] = latest[0], None
        rnd = msg.get('round')
        cmds = []
        error = 'setup' if bot is None else None
        if bot is not None:
            try:
                obs = arena_sdk.Obs(msg, game)
                out = bot.act(obs)
                if isinstance(out, arena_sdk.Commands):
                    out = out.to_list(obs)
                cmds = list(out or [])
            except Exception:
                print(f'[round {rnd}] exception in act():', file=sys.stderr)
                traceback.print_exc()
                cmds = []
                error = 'act'
        try:
            reply(rnd, cmds, error)
        except (BrokenPipeError, OSError):
            return
        except (TypeError, ValueError):
            print(f'[round {rnd}] commands are not JSON-serialisable', file=sys.stderr)
            reply(rnd, [], 'serialization')


main()
