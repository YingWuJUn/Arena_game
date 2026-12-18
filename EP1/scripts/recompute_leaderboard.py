"""Recompute and independently verify the EP1 3,120-game leaderboard from results/ep1/results.jsonl.

Usage:
    python scripts/recompute_leaderboard.py
    python scripts/recompute_leaderboard.py --results results/ep1/results.jsonl
"""
import argparse
import collections
import json
import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAPS = ("plain", "swamp", "guild", "bastion")
MAP_NAMES = {"plain": "平原", "swamp": "沼泽", "guild": "边境要塞", "bastion": "双城围攻"}
AI_11 = [
    "hydrogen", "terra", "ember11", "sonnet55", "dsflash_api",
    "ergo10", "luna", "haiku55", "minimaxm4", "dspro_api", "qwen4max",
]
ALL_13 = AI_11 + ["sparring_strong", "sparring_weak"]


def bt_strengths(names, games, prior=1.0, iters=2000):
    """Regularized Bradley-Terry latent strengths (matches tools/tournament.py)."""
    idx = {n: i for i, n in enumerate(names)}
    k = len(names)
    w = [prior * 0.5] * k
    pairs = [[0.0] * k for _ in range(k)]
    for a, b, s in games:
        i, j = idx[a], idx[b]
        w[i] += s
        w[j] += 1.0 - s
        pairs[i][j] += 1.0
        pairs[j][i] += 1.0
    p = [1.0] * k
    for _ in range(iters):
        newp = []
        for i in range(k):
            den = prior / (p[i] + 1.0)
            for j in range(k):
                if pairs[i][j]:
                    den += pairs[i][j] / (p[i] + p[j])
            newp.append(w[i] / den if den > 0 else p[i])
        if max(abs(a - b) for a, b in zip(p, newp)) < 1e-12:
            p = newp
            break
        p = newp
    return {n: p[idx[n]] for n in names}


def compute_board(results_path: Path):
    records = [json.loads(l) for l in results_path.read_text(encoding="utf-8").splitlines() if l.strip()]
    games = []
    wdl = collections.defaultdict(lambda: [0, 0, 0])
    timeouts = collections.Counter()
    rounds_tot = collections.Counter()
    ms_round = collections.defaultdict(float)

    for r in records:
        if r.get("type") != "result":
            continue
        a, b = r["bots"]
        w = r["winner"]
        s = 1.0 if w == 0 else (0.0 if w == 1 else 0.5)
        games.append((a, b, s, r["theme"]))
        for idx, me in enumerate((a, b)):
            ri = 1 if w == -1 else (0 if w == idx else 2)
            wdl[me][ri] += 1
            timeouts[me] += int(r["timeouts"][idx])
            rounds_tot[me] += int(r["rounds"])
            ms_round[me] += float(r["avg_ms"][idx]) * int(r["rounds"])

    names = sorted({g[0] for g in games} | {g[1] for g in games})
    weak_key = "sparring_weak" if "sparring_weak" in names else ("weak" if "weak" in names else None)

    scores_0 = {}
    scores_1000 = {}
    for scope in ("overall",) + MAPS:
        sub = [(a, b, s) for a, b, s, th in games if scope == "overall" or th == scope]
        if not sub:
            continue
        st = bt_strengths(names, sub)
        scores_1000[scope] = {n: round(1000.0 + 400.0 * math.log10(max(st[n], 1e-9)), 1) for n in names}
        if weak_key:
            pw = max(st[weak_key], 1e-12)
            scores_0[scope] = {n: round(100.0 * math.log2(max(st[n], 1e-12) / pw), 1) for n in names}
        else:
            pmin = min(st.values())
            scores_0[scope] = {n: round(100.0 * math.log2(max(st[n], 1e-12) / max(pmin, 1e-12)), 1) for n in names}

    return records, names, scores_0, scores_1000, wdl, timeouts, rounds_tot, ms_round


def main():
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--results", type=Path, default=ROOT / "results" / "ep1" / "results.jsonl")
    ap.add_argument("--check", type=Path, default=ROOT / "results" / "ep1" / "leaderboard.json",
                    help="Compare recomputed scores against official leaderboard.json")
    args = ap.parse_args()

    records, names, scores_0, scores_1000, wdl, timeouts, rounds_tot, ms_round = compute_board(args.results)
    order = sorted(names, key=lambda n: (-scores_0["overall"][n], -scores_1000["overall"][n], n != "terra", n))

    print(f"Loaded {len(records)} games across {len(names)} sides from {args.results.relative_to(ROOT) if args.results.is_relative_to(ROOT) else args.results}\n")
    print(f"{'Rank':>4}  {'Bot':<16} {'0-Base':>7} {'Plain':>7} {'Swamp':>7} {'Guild':>7} {'Bastion':>7} {'1000-BT':>8} {'W/D/L':>11} {'TO%':>6} {'Avg ms':>7}")
    print("-" * 100)
    ai_i = 0
    for n in order:
        is_bench = n in ("sparring_strong", "sparring_weak", "strong", "weak")
        if not is_bench:
            ai_i += 1
            rk = f"#{ai_i}"
        else:
            rk = "BM"
        w, d, l = wdl[n]
        to_pct = 100.0 * timeouts[n] / max(1, rounds_tot[n])
        ms = ms_round[n] / max(1, rounds_tot[n])
        print(
            f"{rk:>4}  {n:<16} {scores_0['overall'][n]:7.1f} "
            f"{scores_0['plain'][n]:7.1f} {scores_0['swamp'][n]:7.1f} "
            f"{scores_0['guild'][n]:7.1f} {scores_0['bastion'][n]:7.1f} "
            f"{scores_1000['overall'][n]:8.1f} {f'{w}/{d}/{l}':>11} {to_pct:5.2f}% {ms:6.2f}"
        )

    if args.check and args.check.is_file() and set(names) == set(ALL_13):
        ref = json.loads(args.check.read_text(encoding="utf-8"))
        mismatches = []
        ref_all = {p["id"]: p for p in ref["players"]}
        ref_all.update(ref["benchmarks"])
        for n in ALL_13:
            r = ref_all[n]
            if r["score_0base"] != scores_0["overall"][n]:
                mismatches.append((n, "overall_0", r["score_0base"], scores_0["overall"][n]))
            if r["score_1000base"] != scores_1000["overall"][n]:
                mismatches.append((n, "overall_1000", r["score_1000base"], scores_1000["overall"][n]))
            for m in MAPS:
                if r["maps_0base"][m] != scores_0[m][n]:
                    mismatches.append((n, f"{m}_0", r["maps_0base"][m], scores_0[m][n]))
                if r["maps_1000base"][m] != scores_1000[m][n]:
                    mismatches.append((n, f"{m}_1000", r["maps_1000base"][m], scores_1000[m][n]))
        if mismatches:
            print(f"\n[FAIL] {len(mismatches)} mismatch(es) vs {args.check}: {mismatches[:5]}")
            sys.exit(1)
        print(f"\n[PASS] Exact 100% numerical match with {args.check.name} across all 13 sides x 5 boards x 2 BT scales!")


if __name__ == "__main__":
    main()
