"""Rebuild the read-only, offline EP2 portal and Markdown score tables."""
import csv
import json
from recompute_leaderboard import DATA, ROOT, official, read, rows

MAPS = dict(zip("arabia highland black_forest wetlands gold_rush imperial_siege four_winds".split(),
                "阿拉伯旷野 高地峡谷 黑森林隘口 泥沼群岛 黄金盆地 帝国双城 四方会战".split()))


def csv_rows(name):
    with (DATA / name).open(encoding="utf-8-sig", newline="") as f:
        table = csv.reader(f)
        next(table)
        return list(table)


def publish():
    roster = read(DATA / "roster.json")
    raw = read(DATA / "standings.json")
    costs = read(DATA / "leaderboard.json")
    table = official()
    strong = read(DATA / "controls/strong/standings.json")
    timeline = read(DATA / "exam_timeline.json")
    strategies = {r[0]: r[1:] for r in csv_rows("strategy.csv")}
    for rank, r in enumerate(table):
        key = r["seat"]
        u = costs["ranking"][rank]
        r.update(api=u["api_cny"], sub=u["subscription_cny"], strong=strong["duel"][key],
                 maps=raw["by_map"][key], strategy=strategies[roster[key]["name"]])
    # Preserve all seed digits across the Python / JavaScript boundary.
    all_games = {}
    for name in ("main", "strong", "hydrogen"):
        folder = DATA if name == "main" else DATA / "controls" / name
        all_games[name] = [
            [g["match_id"], g["terrain"], str(g["seed"]), g["players"], g["winner"],
             g["round"], g["reason"], [i for i, p in enumerate(g["performance"]) if p["forfeit"]],
             sum(p["hard"] for p in g["performance"])]
            for g in rows(folder / "results.jsonl")
        ]
    clocks = {k: {a: t[a] for a in ("clock", "tally", "blocks", "final", "size")} for k, t in timeline.items()}
    payload = dict(roster=roster, table=table, maps=MAPS, games=all_games, front=costs["front"], clocks=clocks)
    js = "const ARENA = " + json.dumps(payload, ensure_ascii=False, separators=(",", ":")) + ";\n"
    (ROOT / "docs/data.js").write_text(js, encoding="utf8", newline="\n")
    report = [
        "# 霸主时代 · 正赛总榜", "",
        "12 席各打 660 局单挑和 660 局四人混战。两项独立换算到百分制，各占 50%。"
        "单挑以强档为 0 分，BT 原分的均值为 1,000。混战采用夺冠率。", "",
        "[逐局战绩](games.csv) · [交手矩阵](head_to_head.csv) · [精确分数](leaderboard.json) · "
        "[赛制与计分](../../docs/METHODOLOGY.md) · [费用口径](pricing/README.md)", "",
        "| 名次 | 选手 | 综合 | 单挑分 | BT 原分 | 单挑胜/平/负 | 单挑百分制 | 混战胜/平/负 | 夺冠率 | 混战百分制 |",
        "|---:|---|---:|---:|---:|---|---:|---|---:|---:|",
    ]
    def counts(values):
        return "/".join(map(str, values))
    for i, r in enumerate(table, 1):
        report.append(f"| {i} | {roster[r['seat']]['model']} | **{r['score']:.2f}** | {r['points']:.2f} | "
                      f"{r['bt']:.2f} | {counts(r['duel'])} | {r['duel_pct']:.2f} | {counts(r['ffa'])} | "
                      f"{r['ffa'][0]/660:.2%} | {r['ffa_pct']:.2f} |")
    report += ["", "## 单挑分图战绩", "", "每席每类地图各 110 局。下表按单挑得分排列，单元格内依次为胜、平、负。", "",
               "| 选手 | " + " | ".join(list(MAPS.values())[:-1]) + " |", "|---|" + "---:|" * 6]
    for r in sorted(table, key=lambda v: -v["points"]):
        report.append("| " + roster[r["seat"]]["name"] + " | " +
                      " | ".join(counts(r["maps"][m]) for m in list(MAPS)[:-1]) + " |")
    report += ["", "## 对照组", "", "强档加测的 720 局单挑用于确定零分。880 局强档混战和 720 局 Hydrogen 挑战赛单独统计。",
               "", "[强档加测](controls/strong/README.md) · [Hydrogen 挑战赛](controls/hydrogen/README.md)", ""]
    (DATA / "LEADERBOARD.md").write_text("\n".join(report), encoding="utf8", newline="\n")
    print(f"已从 {sum(map(len, all_games.values())):,} 局战绩生成门户与总榜。")


if __name__ == "__main__":
    publish()
