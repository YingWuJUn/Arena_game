"""Run an archived match, a custom duel/FFA, or a complete EP2 schedule."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime
import hashlib
from itertools import groupby
import json
from pathlib import Path
import subprocess
import sys

from recompute_leaderboard import DATA, ROOT, read, rows, verify
from tools import rankings, runner
from tools.replay_html import export

SEATS = list(read(DATA / "roster.json"))
SOURCES = {k: ROOT / "submissions" / k / "bot.cpp" for k in SEATS}
SOURCES.update({k: ROOT / "sparring" / k / "bot.cpp" for k in ("weak", "strong")})
SOURCES.update(starter=ROOT / "bots/starter/bot.cpp", hydrogen=ROOT / "controls/hydrogen/bot.cpp")
SEEDS = dict(line.split() for line in (DATA / "seeds.txt").read_text("utf8").splitlines())
MAPS = list(dict.fromkeys(slot.rsplit("-", 1)[0] for slot in SEEDS))


def build(sources):
    for name, tool, variable in [("Zig", runner.ZIG, "ARENA_ZIG"),
                                 ("Wasmtime", runner.WASM, "ARENA_WASMTIME")]:
        if not tool or not tool.is_file():
            raise ValueError(f"找不到 {name}。请加入 PATH 或设置 {variable} 为可执行文件路径。")
    runner.build_host()
    common = hashlib.sha256(Path(runner.__file__).read_bytes())
    common.update(str(runner.ZIG).encode())
    common.update(str(runner.ZIG.stat().st_mtime_ns).encode())
    for p in sorted(runner.SDK.glob("*.*")):
        common.update(p.read_bytes())
    programs = {}
    for name, source in sources.items():
        key = common.copy()
        key.update(source.read_bytes())
        binary = runner.RUNS / "cache" / (key.hexdigest()[:24] + ".wasm")
        if not binary.is_file():
            print("编译", name, flush=True)
            runner.compile_bot(source, binary)
        programs[name] = binary
    return programs


def custom(bots, theme, seed):
    theme = theme or ("four_winds" if len(bots) == 4 else "arabia")
    if len(bots) != (4 if theme == "four_winds" else 2):
        raise ValueError("四方会战需要 4 个 Bot，单挑需要 2 个。")
    if seed is None:
        seed = int(SEEDS[theme + "-1"])
    if not 0 <= seed < 2**64:
        raise ValueError("种子必须是 64 位无符号整数")
    sources = {}
    for i, arg in enumerate(bots, 1):
        key = {"sparring_strong": "strong", "sparring_weak": "weak"}.get(arg, arg)
        if key in SOURCES:
            path, name = SOURCES[key], key
        else:
            path = Path(arg).resolve()
            if path.is_dir():
                path = path / "bot.cpp"
            if not path.is_file() or path.suffix != ".cpp":
                raise ValueError("未知选手或 C++ 源码路径 " + arg)
            name = "custom" + str(i)
        if name in sources:
            name += "_" + str(i)
        sources[name] = path
    return dict(match_id="match", terrain=theme, seed=str(seed), players=list(sources)), sources


def run_one(row, programs, path, lane=0, trace=False):
    players = [(s, programs[s]) for s in row["players"]]
    game = runner.play(row["terrain"], int(row["seed"]), players, path,
                       log_commands=trace, core_offset=lane)
    return dict(match_id=row["match_id"], **game)


def describe(game):
    w = game["winner"]
    victor = game["players"][w] if w >= 0 else "平局"
    print(f"{game['match_id']}  {game['terrain']}  seed={game['seed']}  "
          f"{' / '.join(game['players'])}  R{game['round']}  {victor} ({game['reason']})")
    for name, perf in zip(game["players"], game["performance"]):
        print(f"  {name:<12} P95 {perf['p95_us']} μs   超时 {perf['hard']}   "
              f"判负 {perf['forfeit'] or '无'}")


def tournament(schedule, programs, dest, args):
    # Only replay a complete pair or rotation, never a cherry-picked individual game.
    series = [list(group) for _, group in groupby(schedule, lambda x: x["match_id"].rsplit("-", 1)[0])]
    width = max(len(r["players"]) for r in schedule)
    lanes = min(args.workers, len(series))

    def lane(i):
        output = {}
        for group in series[i::lanes]:
            for attempt in range(2):
                batch = []
                for row in group:
                    path = dest / row["match_id"]
                    game = run_one(row, programs, path, i * width)
                    if not args.save_replays:
                        path.with_suffix(".jsonl").unlink()
                    path.with_suffix(".result.json").unlink()
                    batch.append(game)
                if (args.series == "hydrogen" or attempt or
                        not any(p["forfeit"] == "unresponsive" for g in batch for p in g["performance"])):
                    break
                print("整组重赛", group[0]["match_id"], flush=True)
            for game in batch:
                output[game["match_id"]] = game
            if len(output) % 100 == 0:
                print(f"进程组 {i + 1} 已完成 {len(output)} 局", flush=True)
        return output

    with ThreadPoolExecutor(max_workers=lanes) as pool:
        final = {key: game for group in pool.map(lane, range(lanes)) for key, game in group.items()}
    games = [final[r["match_id"]] for r in schedule]
    with (dest / "results.jsonl").open("w", encoding="utf8") as f:
        for game in games:
            f.write(json.dumps(game, separators=(",", ":")) + "\n")
    players = SEATS if args.series == "main" else SEATS + [args.series]
    board = rankings.summarize(players, games, compute_bt=args.series == "main")
    if args.series == "main":
        board["zero"] = rankings.anchor(board["bt"], rows(DATA / "controls/strong/results.jsonl"))
        board["ranking"] = rankings.combined(board, board["zero"])
        for row in board["ranking"]:
            print(f"{row['seat']:<12} {row['score']:6.2f}")
    (dest / "standings.json").write_text(json.dumps(board, indent=2) + "\n", encoding="utf8")
    print(f"{len(games)} 局已完成", dest)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    mode = cli.add_mutually_exclusive_group(required=True)
    mode.add_argument("--verify", action="store_true", help="从封存战绩重算排名，无需编译")
    mode.add_argument("--smoke", action="store_true", help="重跑 Astra 与 Sol 的首局并导出离线回放")
    mode.add_argument("--game", metavar="ID", help="按场次号重跑一局")
    mode.add_argument("--match", nargs="+", metavar="BOT", help="指定 2 或 4 个席位或源码路径")
    mode.add_argument("--full", action="store_true", help="运行所选系列的全部赛程")
    cli.add_argument("--theme", choices=MAPS)
    cli.add_argument("--seed", type=int)
    cli.add_argument("--html", action="store_true", help="单局额外导出独立三维 HTML")
    cli.add_argument("--series", choices=["main", "strong", "hydrogen"], default="main")
    cli.add_argument("--save-replays", action="store_true", help="全量时保留逐帧录像，磁盘开销较大")
    cli.add_argument("--workers", type=int, default=1, choices=range(1, 9))
    args = cli.parse_args()
    if args.verify:
        verify()
        return
    if not args.match and (args.theme or args.seed is not None):
        cli.error("--theme 和 --seed 只用于 --match")
    if args.series != "main" and not (args.full or args.game):
        cli.error("--series 只用于 --game 或 --full")
    if args.match:
        row, sources = custom(args.match, args.theme, args.seed)
    else:
        folder = DATA if args.series == "main" else DATA / "controls" / args.series
        schedule = list(rows(folder / "schedule.jsonl"))
        if args.full:
            sources = {s: SOURCES[s] for s in dict.fromkeys(p for r in schedule for p in r["players"])}
        else:
            key = args.game or "duel-01-02-arabia-1-0"
            row = next((r for r in schedule if r["match_id"] == key), None)
            if not row:
                cli.error("该系列没有场次 " + key)
            sources = {s: SOURCES[s] for s in row["players"]}
    programs = build(sources)
    dest = runner.RUNS / datetime.now().strftime("%Y%m%d-%H%M%S-%f")
    dest.mkdir()
    if args.full:
        tournament(schedule, programs, dest, args)
        return
    path = dest / row["match_id"]
    game = run_one(row, programs, path, trace=True)
    describe(game)
    replay = path.with_suffix(".jsonl")
    print(replay)
    if args.smoke or args.html:
        print(export(replay, path.with_suffix(".html")))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
        sys.exit(str(exc))
