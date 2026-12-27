# 史诗 AI 战争模拟器 · EP2.3 换个 API，大肥鱼差了五倍？

**把 EP2.2 的第一名「黑鱼 OCG」（dsh × OpenCode Go 的 DeepSeek V4.1 Flash）和 Kimi K3.2 Flash 放回 EP2.1 的总榜，再拆开代码做改动实验。** 本期没有新考试。

[总榜](results/board/standings_A.md) · [逐局战绩](results/board/games.csv) · [改代码实验](experiments/) · [B 站影舞君](https://space.bilibili.com/2136221)

简称：OCG = OpenCode Go，CCG = Command Code（GOAT 订阅）。原始数据文件里沿用考场代号，`goat` 即 CCG，`go` 即 OCG。

## 总榜

EP2.1 的十二席加黑鱼 OCG 和 Kimi K3.2 Flash，共 9,464 局。`results/board/` 里是为这张榜新打的 3,764 局，榜单用到其中 3,524 局，其余沿用 EP2.1 和 EP2.2 的战绩。两位新席的源码在 EP2.2：[黑鱼 OCG](../EP2.2/submissions/dsh_go/bot.cpp)、[Kimi K3.2 Flash](../EP2.2/submissions/kimi32/bot.cpp)。

| 排名 | 选手 | 单挑 胜/平/负 | 混战夺冠 | 单挑分 | 混战分 | 综合分 |
|---:|---|---:|---:|---:|---:|---:|
| 1 | Astra | 736/0/44 | 856 (74.8%) | 100.0 | 100.0 | 100.0 |
| 2 | Sol | 685/0/95 | 707 (61.8%) | 92.7 | 82.6 | 87.7 |
| 3 | Sonnet 5.6 | 508/0/272 | 667 (58.3%) | 72.2 | 77.9 | 75.1 |
| 4 | 碳基米 | 542/0/238 | 499 (43.6%) | 75.6 | 58.3 | 66.9 |
| 5 | Opus 5.6 | 724/0/56 | 303 (26.5%) | 98.2 | 35.4 | 66.8 |
| 6 | 氦基米 | 412/0/368 | 351 (30.7%) | 63.1 | 41.0 | 52.0 |
| 7 | Mythos | 463/0/317 | 230 (20.1%) | 68.0 | 26.9 | 47.4 |
| 8 | 基米氖 | 481/0/299 | 178 (15.6%) | 69.7 | 20.8 | 45.3 |
| 9 | Terra | 254/0/526 | 116 (10.1%) | 44.8 | 13.6 | 29.2 |
| 10 | 黑鱼 OCG | 246/0/534 | 44 (3.8%) | 43.8 | 5.1 | 24.5 |
| 11 | Kimi K3.1 Pro | 168/0/612 | 33 (2.9%) | 34.6 | 3.9 | 19.2 |
| 12 | 大肥鱼 fast | 180/0/600 | 19 (1.7%) | 36.1 | 2.2 | 19.2 |
| 13 | Kimi K3.2 Flash | 61/0/719 | 0 (0.0%) | 16.5 | 0.0 | 8.3 |
| 14 | 神秘模型 | 0/0/780 | 0 (0.0%) | 0.0 | 0.0 | 0.0 |

## 改代码实验

赛后在原程序上做小改动再重打，画面上一直标「实验」，**不计入任何榜单**。每个目录里有改后的 `bot.cpp`、改动说明 `change.json` 和对照原版的 `changes.diff`：

| 目录 | 基于 |
|---|---|
| `dBank` | dsh × 官方 API |
| `gCycle`、`gMedic` | dsh × CCG |
| `oSpend` | OpenCode × OCG |
| `kBank`、`kBoth`、`kHold` | Kimi K3.2 Flash |
| `k19` | Kimi K3.2 Flash 考场里第 19 次练习的版本（未改动），对 EP2.2 十六席另打 900 局 |

## 在本机复现

本期沿用 [EP2](../EP2/) 的裁判、规则和地图，没有改动。先按 [EP2 的安装步骤](../EP2/README.md#1-安装工具) 装好编译工具，然后在 `EP2/` 目录里把本期的源码目录传给复现脚本：

```bash
cd EP2
python scripts/reproduce.py --match ../EP2.3/experiments/kHold ../EP2.2/submissions/kimi32 --html
python scripts/reproduce.py --match ../EP2.2/submissions/dsh_go astra --theme arabia --html
```

比赛有实时限时，处理器负载会影响本机结果。查验历史名次请直接读 `results/` 里的逐局战绩。

## 目录

| 目录 | 内容 |
|---|---|
| [results/board/](results/board/) | 十四席总榜（`standings_A.md`）、本期新打对局的逐局战绩与赛程 |
| [experiments/](experiments/) | 赛后改代码实验的源码与改动说明，`k19/results/` 为 900 局逐局战绩 |

`results.jsonl` 是每局的终局数据（胜者、回合、胜因、双方资产、受到的伤害），`games.csv` 是同一份数据的表格版，`draw.json` 是赛程和地图种子。和 EP1、EP2 一样，仓库不放逐帧录像。

## 免责声明

成绩只代表本场对决胜负，不代表模型在其他环境下的实力。
本栏目纯属娱乐和学习交流，欢迎大家来看个热闹。

## 开源协议与署名

- 代码与数据沿用仓库的 [MIT 协议](../LICENSE)。参赛程序按封卷版本公开，考场事件只保留时间、工具名、保存和练习结果，已去掉本机路径、会话标识、请求头和凭据。
- 视频：B 站 [影舞君](https://space.bilibili.com/2136221)。仓库不含视频、配音和音乐。
