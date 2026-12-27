# 史诗 AI 战争模拟器 · EP2.1 霸主时代（Claude 5.6 换席）

**Claude Opus 5.6 和 Sonnet 5.6 发布后，各自重新考了一次 EP2 的同一张卷子，替换 EP2 的第 5、6 席。** 其余十席沿用 EP2 的封卷程序，沿用 3,540 局，补打 2,400 局，共 3,960 局单挑和 1,980 局四人混战。

[EP2 本体](../EP2/) · [综合榜](results/board/standings.md) · [逐局战绩](results/board/games.csv) · [新旧版本对照](results/comparison/) · [B 站影舞君](https://space.bilibili.com/2136221)

## 新考的两席

| 席位 | 选手 | 档位 | 交卷 | 练习 | 源码 |
|---|---|---|---:|---:|---|
| `opus` | claude-opus-5-6 / max | `max` | 64:18 | 171 | [bot.cpp](submissions/opus/bot.cpp) · [考场记录](submissions/opus/progress.md) |
| `sonnet` | claude-sonnet-5-6 / max | `max` | 60:11 | 146 | [bot.cpp](submissions/sonnet/bot.cpp) · [考场记录](submissions/sonnet/progress.md) |

两席都用 Claude Code 订阅、`max` 档，考 75 分钟，满 60 分钟才能交卷，和 EP2 相同。

## 综合榜

单挑用 Bradley–Terry 评分，混战用夺冠率，分别换算到百分制后各占一半。

| 排名 | 选手 | 单挑胜场 | 混战夺冠 | 单挑分 | 混战分 | 综合分 |
|---:|---|---:|---:|---:|---:|---:|
| 1 | Astra | 616 | 453 | 100.00 | 100.00 | 100.00 |
| 2 | Sol | 565 | 368 | 91.39 | 81.24 | 86.31 |
| 3 | Sonnet 5.6 | 388 | 379 | 66.82 | 83.66 | 75.24 |
| 4 | Opus 5.6 | 604 | 127 | 97.86 | 28.04 | 62.95 |
| 5 | 碳基米 | 422 | 235 | 70.75 | 51.88 | 61.31 |
| 6 | 氦基米 | 292 | 167 | 55.79 | 36.87 | 46.33 |
| 7 | Mythos | 343 | 107 | 61.77 | 23.62 | 42.70 |
| 8 | 基米氖 | 361 | 77 | 63.79 | 17.00 | 40.39 |
| 9 | Terra | 152 | 43 | 34.79 | 9.49 | 22.14 |
| 10 | Kimi | 104 | 17 | 26.87 | 3.75 | 15.31 |
| 11 | DeepSeek | 113 | 7 | 28.41 | 1.55 | 14.98 |
| 12 | 神秘模型 | 0 | 0 | 0.00 | 0.00 | 0.00 |

新旧版本的单独对照（直接交手各 60 局，不计入综合榜）在 [results/comparison/](results/comparison/)。Opus 5.6 对 5.5 为 60 胜 0 负，Sonnet 5.6 对 5.5 为 54 胜 6 负。每个版本只有一份考卷。

## 在本机复现

本期沿用 [EP2](../EP2/) 的裁判、规则和地图，没有改动。先按 [EP2 的安装步骤](../EP2/README.md#1-安装工具) 装好编译工具，然后在 `EP2/` 目录里把本期的源码目录传给复现脚本：

```bash
cd EP2
python scripts/reproduce.py --match ../EP2.1/submissions/opus ../EP2.1/submissions/sonnet --html
python scripts/reproduce.py --match ../EP2.1/submissions/opus opus --theme arabia --html   # 5.6 对 EP2 的 5.5
```

比赛有实时限时，处理器负载会影响本机结果。查验历史名次请直接读 `results/` 里的逐局战绩。

## 目录

| 目录 | 内容 |
|---|---|
| [submissions/](submissions/) | Opus 5.6、Sonnet 5.6 的封卷源码、考场事件、练习记录和统计 |
| [results/board/](results/board/) | 十二席 5,940 局的综合榜、逐局战绩、单挑矩阵、赛程 |
| [results/comparison/](results/comparison/) | 5.6 对 5.5 直接交手的 120 局 |

`results.jsonl` 是每局的终局数据（胜者、回合、胜因、双方资产、受到的伤害），`games.csv` 是同一份数据的表格版，`draw.json` 是赛程和地图种子。和 EP1、EP2 一样，仓库不放逐帧录像。

## 免责声明

成绩只代表本场对决胜负，不代表模型在其他环境下的实力。
本栏目纯属娱乐和学习交流，欢迎大家来看个热闹。

## 开源协议与署名

- 代码与数据沿用仓库的 [MIT 协议](../LICENSE)。参赛程序按封卷版本公开，考场事件只保留时间、工具名、保存和练习结果，已去掉本机路径、会话标识、请求头和凭据。
- 视频：B 站 [影舞君](https://space.bilibili.com/2136221)。仓库不含视频、配音和音乐。
