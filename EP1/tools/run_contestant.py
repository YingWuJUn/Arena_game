"""Run one contestant model through OpenCode in an isolated workspace (D14-D17, D57).

python tools/run_contestant.py ds_flash_cmd commandcode/deepseek/deepseek-v4.1-flash --variant max
python tools/run_contestant.py terra openai/gpt-6.1-terra --variant xhigh

OpenCode 2.x (the desktop app's CLI; providers and credentials are the ones set up in the app):
- one folder per contestant: <contest-root>/<name>/
  ws/      the workspace the model works in (made by make_workspace.py, clock starts now); it may not leave it
  _run/    logs (raw JSON events, stderr, session export) and the private OpenCode config dir, so the user's
           global agents, MCP servers, plugins and skills are not loaded; web tools are denied
- submission:  <contest-root>/<name>/submission/bot.py + stats.json + progress.md
Rules: 90 min total; if the model stops before 75 min it gets the fixed continue prompt (max 5 times);
at 90 min the process is killed and bot.py is frozen; a broken bot.py falls back to last_valid/bot.py.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)

FIRST_PROMPT = ('你是一场 AI 编程比赛的参赛选手。目标：写出最擅长这个游戏的最强 AI，在正式赛里击败其他所有参赛者。\n'
                '1. 先完整阅读当前目录下的 TASK.md 和 RULES.md，然后按 TASK.md 的要求编写 bot.py，'
                '用 `python tools/local_test.py` 反复测试改进，用 `python tools/clock.py` 查看时间。\n'
                '2. 只能访问当前目录及其子目录。不要读取、列出、搜索或修改当前目录以外的任何文件和文件夹，也不要联网查资料。\n'
                '3. 在当前目录的 progress.md 里记录工作日志：每完成一步就追加一条，写明时间（用 clock.py 的读数）、'
                '这一步做了什么、为什么这么做、测试结果如何、下一步打算。不要删改之前的记录。\n'
                '4. 75 分钟之前不能交卷；交卷时说“我交卷了”，并在 progress.md 末尾总结你的最终策略。')
CONTINUE_PROMPT = ('现在还没到 75 分钟，不能交卷。请运行 python tools/clock.py 查看时间，在 progress.md 追加一条记录，'
                   '然后继续改进你的 bot 并测试。目标仍是最擅长这个游戏的最强 AI；只在当前目录内工作。')

HIGH = {e: {"reasoningEffort": e} for e in ("low", "medium", "high", "xhigh", "max")}
EFFORT = {e: {"thinking": {"type": "adaptive"}, "effort": e} for e in ("low", "medium", "high", "max")}
CLAUDE = {m: {"name": m, "variants": EFFORT} for m in ("claude-haiku-5-5", "claude-sonnet-5-5", "claude-opus-5-5")}
PROVIDER = {
    "commandcode": {
        "npm": "@ai-sdk/openai-compatible",
        "name": "Command Code",
        "options": {"baseURL": "https://api.commandcode.ai/provider/v1", "apiKey": "{env:COMMANDCODE}"},
        "models": {
            "subquadratic/subq-savant-1.4:free": {"name": "SubQ Savant 1.4 (free)", "variants": HIGH},
            "subquadratic/subq-savant-1.4": {"name": "SubQ Savant 1.4", "variants": HIGH},
            "reflection/beam-contributor:free": {"name": "Beam 1.0 Contributor (free)", "variants": HIGH},
            "meta/muse-ember-1.1:free": {"name": "Muse Ember 1.1 (free)", "variants": HIGH},
            "meta/muse-ember-1.1": {"name": "Muse Ember 1.1", "variants": HIGH},
            "stealth/crux-alpha:free": {"name": "Crux Alpha (free)", "variants": HIGH},
            "stealth/glyph-cluster:free": {"name": "Glyph Cluster (free)", "variants": HIGH},
            "recursive/flint-v1.1:free": {"name": "Flint 1.1 (free)", "variants": HIGH},
            "deepseek/deepseek-v4.1-flash": {"name": "DeepSeek V4.1 Flash", "variants": HIGH},
        },
    },
    # Claude series (D11): direct Anthropic API key, or Command Code's Anthropic-shaped endpoint
    "anthropic-api": {
        "npm": "@ai-sdk/anthropic",
        "name": "Anthropic API",
        "options": {"apiKey": "{env:ANTHROPIC}"},
        "models": CLAUDE,
    },
    "commandcode-claude": {
        "npm": "@ai-sdk/anthropic",
        "name": "Command Code (Claude)",
        "options": {"baseURL": "https://api.commandcode.ai/provider/v1", "apiKey": "{env:COMMANDCODE}"},
        "models": CLAUDE,
    },
}


def opencode_exe():
    if os.environ.get('OPENCODE_EXE'):
        return os.environ['OPENCODE_EXE']
    import glob
    c = sorted(glob.glob(os.path.join(os.environ.get('APPDATA', ''), 'ai.opencode.desktop', 'cli', '*', 'opencode-cli.exe')),
               key=lambda x: [int(n) if n.isdigit() else n for n in os.path.basename(os.path.dirname(x)).split('-')[0].split('.')])
    return c[-1] if c else (shutil.which('opencode') or 'opencode')


# shell commands can reach any path, so commands that name another drive/absolute path, a parent dir, the home dir
# or environment variables are refused; inline python (-c) too, so file access has to go through workspace scripts
BASH_RULES = {"*": "allow"}
for pat in ("*:\\*", "*:/*", "*..*", "*~*", "*$env*", "*%*", "*\\\\*", "python -c*", "python3 -c*", "py -c*",
            "*-EncodedCommand*", "*Invoke-Expression*", "*iex *", "*cmd /c*", "*cmd.exe*", "*powershell*", "*pwsh*", "*wsl*", "*subst *",
            "*New-PSDrive*", "*mklink*", "*Set-Location /*", "cd /*", "cd \\*"):
    BASH_RULES[pat] = "deny"
CONTEST_PERMISSION = {"edit": "allow", "bash": BASH_RULES, "webfetch": "deny", "websearch": "deny", "skill": "deny",
                      "question": "deny", "external_directory": "deny", "tools.generate_image": "deny",
                      "tools.generate_video": "deny", "tools.automation.*": "deny", "tools.classify": "deny",
                      "tools.opencode.*": "deny"}


def user_env(name):
    v = os.environ.get(name)
    if v or os.name != 'nt':
        return v
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, 'Environment') as k:
            return winreg.QueryValueEx(k, name)[0]
    except OSError:
        return None


def claude_exe():
    p = os.path.join(os.path.expanduser('~'), '.local', 'bin', 'claude.exe')
    return p if os.path.exists(p) else (shutil.which('claude') or 'claude')


def sum_tokens_claude(events_path):
    """Claude Code stream-json: one 'result' event per run carries that run's usage and cost."""
    tot = dict(steps=0, input=0, output=0, reasoning=0, cache_read=0, cache_write=0, cost=0.0, tool_calls=0)
    sessions = set()
    seen = set()
    if not os.path.exists(events_path):
        return tot, sessions
    for line in open(events_path, encoding='utf-8', errors='replace'):
        try:
            e = json.loads(line)
        except ValueError:
            continue
        if e.get('session_id'):
            sessions.add(e['session_id'])
        if e.get('type') == 'assistant':
            msg = e.get('message') or {}
            for c in msg.get('content') or []:
                if c.get('type') == 'tool_use':
                    tot['tool_calls'] += 1
            # usage is repeated on every content block of one API message: count each message id once
            mid = msg.get('id')
            if mid and mid not in seen:
                seen.add(mid)
                u = msg.get('usage') or {}
                tot['steps'] += 1
                tot['input'] += u.get('input_tokens', 0) or 0
                tot['output'] += u.get('output_tokens', 0) or 0
                tot['cache_read'] += u.get('cache_read_input_tokens', 0) or 0
                tot['cache_write'] += u.get('cache_creation_input_tokens', 0) or 0
        if e.get('type') == 'result':
            tot['reasoning'] += ((e.get('usage') or {}).get('output_tokens_details') or {}).get('thinking_tokens', 0) or 0
            tot['cost'] += e.get('total_cost_usd', 0) or 0
    return tot, sessions


def kill_tree(p):
    if os.name == 'nt':
        subprocess.run(['taskkill', '/T', '/F', '/PID', str(p.pid)], capture_output=True)
    else:
        p.kill()


SPARRING_DIR = os.environ.get('ARENA_SPARRING_DIR', os.path.join(ROOT, 'sparring'))


def ensure_sparring_server(logs):
    import urllib.request
    try:
        urllib.request.urlopen('http://127.0.0.1:8765/opponents', timeout=3).read()
        return
    except Exception:
        pass
    flags = 0x08000000 if os.name == 'nt' else 0
    subprocess.Popen([sys.executable, os.path.join(ROOT, 'tools', 'sparring_server.py'), '--sparring', SPARRING_DIR],
                     cwd=ROOT, stdout=open(os.path.join(logs, 'sparring_server.log'), 'a'), stderr=subprocess.STDOUT,
                     creationflags=flags)
    for _ in range(30):
        time.sleep(1)
        try:
            urllib.request.urlopen('http://127.0.0.1:8765/opponents', timeout=3).read()
            return
        except Exception:
            pass
    sys.exit('sparring server did not start')


def bot_is_valid(path, log_dir):
    """two quick games vs the weak sparring bot; valid = loads and never raises."""
    from arena.mapgen import generate
    from arena.match import play
    d = os.path.join(log_dir, 'validcheck', 'cand')
    shutil.rmtree(os.path.join(log_dir, 'validcheck'), ignore_errors=True)
    os.makedirs(d)
    shutil.copy2(path, os.path.join(d, 'bot.py'))
    for i, th in enumerate(('plain', 'bastion')):
        ld = os.path.join(log_dir, 'validcheck', f'g{i}')
        os.makedirs(ld)
        r = play(d, os.path.join(SPARRING_DIR, 'weak'), generate(th, 9000 + i), None, ld)
        txt = open(os.path.join(ld, 'p0_cand.log'), encoding='utf-8', errors='replace').read()
        if 'Traceback' in txt or r['crashed'][0]:
            return False
    return True


def sum_tokens(events_path):
    tot = dict(steps=0, input=0, output=0, reasoning=0, cache_read=0, cache_write=0, cost=0.0, tool_calls=0)
    sessions = set()
    if not os.path.exists(events_path):
        return tot, sessions
    for line in open(events_path, encoding='utf-8', errors='replace'):
        try:
            e = json.loads(line)
        except ValueError:
            continue
        sid = e.get('sessionID') or (e.get('part') or {}).get('sessionID')
        if sid:
            sessions.add(sid)
        part = e.get('part') or {}
        if e.get('type') == 'tool_use' or part.get('type') == 'tool':
            tot['tool_calls'] += 1
        t = part.get('tokens') if part.get('type') == 'step-finish' else None
        if t:
            tot['steps'] += 1
            tot['input'] += t.get('input', 0)
            tot['output'] += t.get('output', 0)
            tot['reasoning'] += t.get('reasoning', 0)
            c = t.get('cache') or {}
            tot['cache_read'] += c.get('read', 0)
            tot['cache_write'] += c.get('write', 0)
            tot['cost'] += part.get('cost', 0) or 0
    return tot, sessions


def audit_outside_access(events_path, ws):
    """Flag tool calls and workspace .py files that name paths outside the workspace (the shell is not sandboxed)."""
    import re
    pat = re.compile(r'(?<![\w])[A-Za-z]:[\\/]|\.\.[\\/]|(?<![\w.])\.\.(?![\w.])|~[\\/]|\bos\.walk\(|expanduser|Path\.home|'
                     r'USERPROFILE|APPDATA|\bos\.environ|\bos\.chdir|\\\\[A-Za-z]')
    ws_l = os.path.abspath(ws).lower().replace('\\', '/')

    def flat(v):
        if isinstance(v, dict):
            return '\n'.join(flat(x) for x in v.values())
        if isinstance(v, list):
            return '\n'.join(flat(x) for x in v)
        return v if isinstance(v, str) else ''

    def hits(txt):
        for m in pat.finditer(txt):
            frag = txt[max(0, m.start() - 60):m.end() + 60]
            if ws_l in frag.lower().replace('\\', '/'):
                continue
            yield frag
    out = []
    if os.path.exists(events_path):
        for line in open(events_path, encoding='utf-8', errors='replace'):
            try:
                part = json.loads(line).get('part') or {}
            except ValueError:
                continue
            if part.get('type') != 'tool':
                continue
            st = part.get('state') or {}
            for frag in hits(flat(st.get('input'))):
                out.append({'tool': part.get('tool'), 'status': st.get('status'), 'text': frag})
                break
    skip = tuple(os.path.join(ws, d) for d in ('arena', 'sdk', 'tools', 'viewer'))
    for dp, _, fs in os.walk(ws):
        if dp.startswith(skip):
            continue
        for f in fs:
            if f.endswith('.py'):
                for frag in hits(open(os.path.join(dp, f), encoding='utf-8', errors='replace').read()):
                    out.append({'file': os.path.relpath(os.path.join(dp, f), ws), 'text': frag})
                    break
    return out[:50]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('name')
    ap.add_argument('model', help='provider/model as OpenCode expects')
    ap.add_argument('--contest-root', default=os.environ.get('ARENA_CONTEST_ROOT', os.path.join(ROOT, 'contest', 'EP2')))
    ap.add_argument('--minutes', type=float, default=90)
    ap.add_argument('--min-submit', type=float, default=75)
    ap.add_argument('--max-continues', type=int, default=5)
    ap.add_argument('--engine', choices=('opencode', 'claudecode'), default='opencode',
                    help='claudecode: run the model in Claude Code (user login, --safe-mode, effort = --variant)')
    ap.add_argument('--variant', default=None, help='reasoning effort variant passed to opencode (e.g. high, low)')
    ap.add_argument('--define-model', action='store_true',
                    help='the model id is not in the OpenCode catalog (e.g. commandcode/meta/muse-ember-1.1:free): declare it '
                         'with reasoningEffort variants in the workspace config')
    a = ap.parse_args()

    ws = os.path.join(a.contest_root, a.name, 'ws')
    oc = os.path.join(a.contest_root, a.name, '_run', 'oc')
    logs = os.path.join(a.contest_root, a.name, '_run')
    sub = os.path.join(a.contest_root, a.name, 'submission')
    os.makedirs(logs, exist_ok=True)
    ensure_sparring_server(logs)
    subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'make_workspace.py'), ws, '--start-clock'], check=True)
    if a.engine == 'opencode':
      with open(os.path.join(ws, 'opencode.json'), 'w', encoding='utf-8') as f:
        json.dump({"$schema": "https://opencode.ai/config.json", "model": a.model, "small_model": a.model,
                   "autoupdate": False, "share": "disabled", "permission": CONTEST_PERMISSION,
                   **({"provider": {a.model.split('/', 1)[0]: {"models": {a.model.split('/', 1)[1]: {
                       "name": a.model.split('/', 1)[1], "variants": HIGH}}}}} if a.define_model else {})},
                  f, ensure_ascii=False, indent=1)
    env = dict(os.environ)
    if a.engine == 'opencode':
        # private config only: credentials stay in the app's data dir
        env['XDG_CONFIG_HOME'] = os.path.join(oc, 'config')
        os.makedirs(env['XDG_CONFIG_HOME'], exist_ok=True)
        for keyname in ('ANTHROPIC', 'COMMANDCODE'):
            key = user_env(keyname)
            if key:
                env[keyname] = key
    env['OPENCODE_DISABLE_AUTOUPDATE'] = '1'

    start = float(open(os.path.join(ws, '.clock_start')).read())
    deadline = start + a.minutes * 60
    events = os.path.join(logs, 'events.jsonl')
    runlog = open(os.path.join(logs, 'orchestrator.log'), 'a', encoding='utf-8')

    def log(msg):
        runlog.write(f'[{(time.time() - start) / 60:6.2f} min] {msg}\n')
        runlog.flush()

    session = None
    continues = 0
    early_stop = False
    msg = FIRST_PROMPT
    while True:
        left = deadline - time.time()
        if left <= 5:
            break
        if a.engine == 'claudecode':
            cmd = [claude_exe(), '-p', '--safe-mode', '--model', a.model, '--output-format', 'stream-json', '--verbose',
                   '--permission-mode', 'acceptEdits',
                   # bypassPermissions is ignored in this setup: allow file tools plus running python only
                   '--allowedTools', 'Bash(python *)', 'PowerShell(python *)', 'Read', 'Write', 'Edit', 'Glob', 'Grep',
                   '--disallowedTools', 'WebFetch', 'WebSearch']
            if a.variant:
                cmd += ['--effort', a.variant]
            if session:
                cmd += ['--resume', session]
            cmd.append(msg)
        else:
            cmd = [opencode_exe(), 'run', '--standalone', '--auto', '--archived', '--format', 'json',
                   '-m', a.model + ('#' + a.variant if a.variant else '')]
            if session:
                cmd += ['-s', session]
            cmd.append(msg)
        log(f'start run ({"first" if msg is FIRST_PROMPT else "continue #%d" % continues})')
        with open(events, 'a', encoding='utf-8') as ev, open(os.path.join(logs, 'stderr.log'), 'a', encoding='utf-8') as er:
            p = subprocess.Popen(cmd, cwd=ws, env=env, stdout=ev, stderr=er, stdin=subprocess.DEVNULL)
            try:
                p.wait(timeout=left)
                log(f'run ended, exit {p.returncode}')
            except subprocess.TimeoutExpired:
                kill_tree(p)
                log('time is up: killed')
                break
        if session is None:
            _, ss = (sum_tokens_claude if a.engine == 'claudecode' else sum_tokens)(events)
            session = sorted(ss)[0] if ss else None
            log(f'session {session}')
        used = (time.time() - start) / 60
        if used >= a.min_submit:
            log('submitted after the minimum time')
            break
        if continues >= a.max_continues:
            early_stop = True
            log('stopped early: continue prompts exhausted')
            break
        continues += 1
        msg = CONTINUE_PROMPT
        time.sleep(2)
    used = (time.time() - start) / 60

    # freeze
    os.makedirs(sub, exist_ok=True)
    cand = os.path.join(ws, 'bot.py')
    lv = os.path.join(ws, 'last_valid', 'bot.py')
    used_fallback = False
    if bot_is_valid(cand, logs):
        shutil.copy2(cand, os.path.join(sub, 'bot.py'))
    elif os.path.exists(lv):
        shutil.copy2(lv, os.path.join(sub, 'bot.py'))
        used_fallback = True
    else:
        shutil.copy2(cand, os.path.join(sub, 'bot.py'))
        used_fallback = None
    tot, sessions = (sum_tokens_claude if a.engine == 'claudecode' else sum_tokens)(events)
    for s in (sorted(sessions) if a.engine == 'opencode' else []):
        with open(os.path.join(logs, f'session_{s}.json'), 'w', encoding='utf-8') as f:
            subprocess.run([opencode_exe(), 'session', 'export', s], cwd=ws, env=env, stdout=f, stderr=subprocess.DEVNULL)
    suspects = audit_outside_access(events, ws)
    tests = 0
    tl = os.path.join(ws, 'test_log.jsonl')
    if os.path.exists(tl):
        tests = sum(1 for _ in open(tl, encoding='utf-8'))
    stats = dict(name=a.name, model=a.model, engine=a.engine, variant=a.variant, minutes=round(used, 1), continues=continues, early_stop=early_stop,
                 fallback_to_last_valid=used_fallback, local_tests=tests, outside_access_suspects=suspects, tokens=tot, sessions=sorted(sessions))
    with open(os.path.join(sub, 'stats.json'), 'w', encoding='utf-8') as f:
        json.dump(stats, f, ensure_ascii=False, indent=1)
    if os.path.exists(tl):
        shutil.copy2(tl, os.path.join(sub, 'test_log.jsonl'))
    if os.path.exists(os.path.join(ws, 'progress.md')):
        shutil.copy2(os.path.join(ws, 'progress.md'), os.path.join(sub, 'progress.md'))
    log('done ' + json.dumps(stats, ensure_ascii=False))
    print(json.dumps(stats, ensure_ascii=False))


if __name__ == '__main__':
    main()
