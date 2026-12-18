"""One-command EP1 reproducibility & test runner.

Examples:
  # 1. Instant verification (~2s): run engine unit tests + recompute EP1 official 3,120-game leaderboard
  python scripts/reproduce.py --verify

  # 2. Quick reproducible smoke test (~15-30s): 2 bots x 4 official maps (seed 806846, side-swapped = 8 games) + offline 3D Arena.html
  python scripts/reproduce.py --smoke

  # 3. Run any single 1v1 match on any official EP1 map/seed and export standalone 3D HTML replay
  python scripts/reproduce.py --match hydrogen terra --theme plain --seed 806846 --html

  # 4. Run full official EP1 round-robin on all 5 official seeds x 4 maps (2,200 games for 11 AIs; 3,120 if sparring bots present)
  python scripts/reproduce.py --full --workers 6
"""
import argparse
import json
import subprocess
import sys
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OFFICIAL_SEEDS = [679780, 905032, 806846, 144978, 577043]
OFFICIAL_THEMES = ["plain", "swamp", "guild", "bastion"]
AI_11 = [
    "hydrogen", "terra", "ember11", "sonnet55", "dsflash_api",
    "ergo10", "luna", "haiku55", "minimaxm4", "dspro_api", "qwen4max",
]


ALIASES = {
    "sparring_strong": ROOT / "sparring" / "strong",
    "sparring_weak": ROOT / "sparring" / "weak",
}


def resolve_bot(name_or_path: str) -> Path:
    if name_or_path in ALIASES and (ALIASES[name_or_path] / "bot.py").is_file():
        return ALIASES[name_or_path].resolve()
    p = Path(name_or_path)
    if (p / "bot.py").is_file():
        return p.resolve()
    for base in (ROOT / "submissions", ROOT / "bots", ROOT / "sparring"):
        cand = base / name_or_path
        if (cand / "bot.py").is_file():
            return cand.resolve()
    raise FileNotFoundError(f"Could not find bot.py for '{name_or_path}' in submissions/, bots/, sparring/, or as a direct path")


def run_cmd(cmd, desc):
    print(f"\n==> {desc}")
    print("    " + " ".join(str(x) for x in cmd))
    subprocess.run(cmd, cwd=ROOT, check=True)


def do_verify():
    run_cmd([sys.executable, "-X", "utf8", "tests/test_rules.py"], "Running core rule assertions (tests/test_rules.py)")
    run_cmd([sys.executable, "-X", "utf8", "-m", "unittest", "discover", "-s", "tests", "-v"],
            "Running full unittest regression suite (citadel, roster, strategy)")
    run_cmd([sys.executable, "-X", "utf8", "scripts/recompute_leaderboard.py"],
            "Recomputing & verifying EP1 3,120-game leaderboard from results/ep1/results.jsonl")
    print("\n[OK] All verification checks passed.")


def do_smoke(bots, themes, seeds, workers, out_dir):
    bot_paths = [str(resolve_bot(b)) for b in bots]
    out = out_dir or (ROOT / "runs" / ("smoke_" + datetime.now().strftime("%Y%m%d_%H%M%S")))
    run_cmd(
        [sys.executable, "-X", "utf8", "tools/strategy_lab.py", *bot_paths,
         "--themes", *themes, "--seeds", *map(str, seeds),
         "--workers", str(workers), "--out", str(out)],
        f"Running smoke reproduction ({len(bot_paths)} bots x {len(themes)} maps x {len(seeds)} seed(s), side-swapped)",
    )
    print(f"\n[OK] Smoke run complete!")
    print(f"     Leaderboard : {out / 'leaderboard.md'}")
    print(f"     Strategy CSV: {out / 'strategy.csv'}")
    print(f"     3D Replay   : {out / 'Arena.html'}  (double-click to open offline)")


def do_match(bot0, bot1, theme, seed, make_html, out_dir):
    b0 = resolve_bot(bot0)
    b1 = resolve_bot(bot1)
    out = out_dir or (ROOT / "runs" / "matches")
    out.mkdir(parents=True, exist_ok=True)
    tag = f"{b0.name}__vs__{b1.name}__{theme}{seed}"
    rep = out / f"{tag}.jsonl.gz"
    cmd = [sys.executable, "-X", "utf8", "-m", "arena.match", str(b0), str(b1),
           "--theme", theme, "--seed", str(seed), "--out", str(rep)]
    print(f"\n==> Running 1v1 match: {b0.name} vs {b1.name} on {theme} #{seed}")
    proc = subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True, text=True, encoding="utf-8")
    res = json.loads(proc.stdout.strip().splitlines()[-1])
    w = "DRAW" if res["winner"] == -1 else res["bots"][res["winner"]]
    print(f"    Winner: {w} | Reason: {res['reason']} | Rounds: {res['rounds']} | Base HP: {res['base_hp']} | Timeouts: {res['timeouts']} | Avg ms: {res['avg_ms']}")
    print(f"    Replay: {rep}")
    if make_html:
        html_out = out / f"{tag}.html"
        run_cmd([sys.executable, "-X", "utf8", "tools/replay_html.py", str(rep), str(html_out)],
                "Exporting standalone offline 3D HTML replay")
        print(f"    3D HTML: {html_out}")


def do_full(workers, save_replays, out_dir):
    bot_paths = [str(ROOT / "submissions" / b) for b in AI_11]
    sparring_added = []
    for sp in ("strong", "weak"):
        p = ROOT / "sparring" / sp
        if (p / "bot.py").is_file():
            bot_paths.append(str(p))
            sparring_added.append(sp)
    n = len(bot_paths)
    total = n * (n - 1) * len(OFFICIAL_THEMES) * len(OFFICIAL_SEEDS)
    out = out_dir or (ROOT / "runs" / ("ep1_full_" + datetime.now().strftime("%Y%m%d_%H%M%S")))
    print(f"\n==> Full EP1 Official Round-Robin Reproduction")
    print(f"    Participants : {n} sides ({len(AI_11)} AI contestants + {len(sparring_added)} sparring baseline(s))")
    print(f"    Maps & Seeds : {OFFICIAL_THEMES} x {OFFICIAL_SEEDS} (side-swapped)")
    print(f"    Total Games  : {total}")
    if not sparring_added:
        print("    Note: sparring/weak & sparring/strong not found, running 11-AI 2,200-game round-robin.")
    cmd = [
        sys.executable, "-X", "utf8", "tools/tournament.py", *bot_paths,
        "--themes", *OFFICIAL_THEMES,
        "--seeds", *map(str, OFFICIAL_SEEDS),
        "--workers", str(workers),
        "--out", str(out),
    ]
    if save_replays:
        cmd.append("--save-replays")
    run_cmd(cmd, f"Executing {total} games with {workers} worker(s)")
    print(f"\n[OK] Full reproduction finished! Results saved to: {out}")


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--verify", action="store_true", help="Run engine tests + verify official 3,120-game EP1 leaderboard (~2s)")
    mode.add_argument("--smoke", action="store_true", help="Run quick reproducible smoke tournament + 3D Arena.html (~15-30s)")
    mode.add_argument("--match", nargs=2, metavar=("BOT0", "BOT1"), help="Run a single 1v1 match (e.g. --match hydrogen terra)")
    mode.add_argument("--full", action="store_true", help="Run full official EP1 round-robin on all 5 official seeds x 4 maps")

    ap.add_argument("--bots", nargs="+", default=["hydrogen", "terra"], help="Bots for --smoke (default: hydrogen terra)")
    ap.add_argument("--themes", nargs="+", default=OFFICIAL_THEMES, choices=OFFICIAL_THEMES)
    ap.add_argument("--theme", default="plain", choices=OFFICIAL_THEMES, help="Map theme for --match")
    ap.add_argument("--seeds", nargs="+", type=int, default=[806846], help="Seeds for --smoke (default: 806846)")
    ap.add_argument("--seed", type=int, default=806846, help="Map seed for --match (default: 806846)")
    ap.add_argument("--workers", type=int, default=2, help="Parallel worker processes (default: 2; use 1 if CPU is busy)")
    ap.add_argument("--html", action="store_true", help="Export standalone 3D HTML replay (with --match)")
    ap.add_argument("--save-replays", action="store_true", help="Save .jsonl.gz replays for every game (with --full)")
    ap.add_argument("--out", type=Path, default=None, help="Custom output directory")
    args = ap.parse_args()

    if args.verify:
        do_verify()
    elif args.smoke:
        do_smoke(args.bots, args.themes, args.seeds, args.workers, args.out)
    elif args.match:
        do_match(args.match[0], args.match[1], args.theme, args.seed, args.html, args.out)
    elif args.full:
        do_full(args.workers, args.save_replays, args.out)


if __name__ == "__main__":
    main()
