"""Recompute the public EP2 table directly from the three independent archives."""
import hashlib
import json
import math
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.rankings import anchor, summarize, combined

DATA = ROOT / "results/ep2"


def read(path):
    return json.loads(path.read_bytes())


def rows(path):
    with path.open("rb") as f:
        for line in f:
            yield json.loads(line)


def archive(folder, count):
    """Read final adjudications only. Match by ID, seed and seat order."""
    schedule = {r["match_id"]: r for r in rows(folder / "schedule.jsonl")}
    if len(schedule) != count:
        raise ValueError(f"{folder.name} 赛程不完整")
    for game in rows(folder / "results.jsonl"):
        draw = schedule.pop(game["match_id"])
        if (draw["players"] != game["players"] or draw["terrain"] != game["terrain"]
                or draw["seed"] != str(game["seed"])):
            raise ValueError("赛程与结果不一致 " + game["match_id"])
        yield game
    if schedule:
        raise ValueError(f"{folder.name} 缺少 {len(schedule)} 场结果")


def official():
    seats = list(read(DATA / "roster.json"))
    main = summarize(seats, archive(DATA, 5940))
    base = list(archive(DATA / "controls/strong", 1600))
    guest = list(archive(DATA / "controls/hydrogen", 720))
    reference = read(DATA / "standings.json")
    for key in ("duel", "ffa", "by_map", "forfeits"):
        if main[key] != reference[key]:
            raise ValueError("与正赛封存统计不一致 " + key)
    extra = read(DATA / "controls/strong/standings.json")
    measured = summarize(seats + ["strong"], base, compute_bt=False)
    for key in ("duel", "ffa"):
        if measured[key] != extra[key]:
            raise ValueError("与强档加测不一致 " + key)
    guest_table = summarize(seats + ["hydrogen"], guest, compute_bt=False)
    challenge = read(DATA / "controls/hydrogen/standings.json")
    if (guest_table["duel"]["hydrogen"] != challenge["total"]
            or any(guest_table["duel"][seat][::-1] != challenge["versus"][seat] for seat in seats)):
        raise ValueError("与挑战赛不一致")
    zero = anchor(main["bt"], base)
    table = combined(main, zero)
    published = read(DATA / "leaderboard.json")
    if not math.isclose(published["zero"], zero, abs_tol=1e-7):
        raise ValueError("强档零点不一致")
    for actual, expected in zip(table, published["ranking"], strict=True):
        if (actual["seat"] != expected["seat"]
                or any(not math.isclose(actual[k], expected[k], abs_tol=1e-7)
                       for k in ("bt", "points", "duel_pct", "ffa_pct", "score"))):
            raise ValueError("综合分不一致 " + actual["seat"])
    return table


def verify():
    for rel, digest in read(DATA / "sources.json").items():
        if hashlib.sha256((ROOT / rel).read_bytes()).hexdigest() != digest:
            raise ValueError("与封存文件不同 " + rel)
    table = official()
    print("EP2   正赛 5,940 局   强档加测 1,600 局   Hydrogen 挑战赛 720 局")
    print(" #  Bot           BT-强档   1v1 胜   FFA 冠   综合分")
    for rank, r in enumerate(table, 1):
        print(f"{rank:2}  {r['seat']:<10} {r['points']:9.2f} {r['duel'][0]:8} "
              f"{r['ffa'][0]:8} {r['score']:8.2f}")
    print("封卷源码、赛程、分榜与综合排名一致。")


if __name__ == "__main__":
    verify()
