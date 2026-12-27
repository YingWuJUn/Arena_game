# 史诗 AI 战争模拟器 · EP2.4 同一个 Kimi，换客户端和档位

**Kimi K3.2 Flash 经 OpenDesign API，分别用 Claude Code（High、Max）和 Kimi Code（High）各考一次 EP2 的卷子。** 先和 EP2.2 的 Kimi Code Max 内战，再进 EP2.2 的十六席赛和 EP2.3 的总榜。追加考了 Claude Code 的 Low、Medium、XHigh 三档，只打内战。

[最终总榜](results/board/overall.md) · [七个 Kimi 内战](results/kimi7/result.md) · [加入 EP2.2 十六席](results/vs_ep22/duels_only.md) · [角色立绘](characters/) · [B 站影舞君](https://space.bilibili.com/2136221)

## 新考的六席

| 席位 | 选手 | 档位 | 交卷 | 练习 | 源码 |
|---|---|---|---:|---:|---|
| `cc_max` | Kimi K3.2 Flash · Claude Code · Max | `max` | 60:07 | 272 | [bot.cpp](submissions/cc_max/bot.cpp) · [考场记录](submissions/cc_max/progress.md) |
| `cc_high` | Kimi K3.2 Flash · Claude Code · High | `high` | 60:18 | 148 | [bot.cpp](submissions/cc_high/bot.cpp) · [考场记录](submissions/cc_high/progress.md) |
| `kc_high` | Kimi K3.2 Flash · Kimi Code · High | `high` | 65:46 | 56 | [bot.cpp](submissions/kc_high/bot.cpp) · [考场记录](submissions/kc_high/progress.md) |
| `cc_low` | Kimi K3.2 Flash · Claude Code · Low | `low` | 60:04 | 314 | [bot.cpp](submissions/cc_low/bot.cpp) · [考场记录](submissions/cc_low/progress.md) |
| `cc_medium` | Kimi K3.2 Flash · Claude Code · Medium | `medium` | 60:27 | 147 | [bot.cpp](submissions/cc_medium/bot.cpp) · [考场记录](submissions/cc_medium/progress.md) |
| `cc_xhigh` | Kimi K3.2 Flash · Claude Code · XHigh | `xhigh` | 62:59 | 97 | [bot.cpp](submissions/cc_xhigh/bot.cpp) · [考场记录](submissions/cc_xhigh/progress.md) |

Kimi Code Max 那份是 EP2.2 的卷子：[kimi32](../EP2.2/submissions/kimi32/bot.cpp)。

## 七个 Kimi 内战

每对 60 局单挑，加上所有四人组合各 4 轮混战。不计入总榜。

| 胜/平/负 | CC High | CC Max | CC Low | CC Medium | CC XHigh | KC Max | KC High | 单挑胜 | 混战夺冠 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| CC High | — | 60/0/0 | 60/0/0 | 60/0/0 | 60/0/0 | 60/0/0 | 60/0/0 | 360/360 | 67/80 |
| CC Max | 0/0/60 | — | 32/0/28 | 57/0/3 | 60/0/0 | 60/0/0 | 60/0/0 | 269/360 | 5/80 |
| CC Low | 0/0/60 | 28/0/32 | — | 45/0/15 | 42/0/18 | 57/0/3 | 58/0/2 | 230/360 | 43/80 |
| CC Medium | 0/0/60 | 3/0/57 | 15/0/45 | — | 31/0/29 | 44/0/16 | 53/0/7 | 146/360 | 9/80 |
| CC XHigh | 0/0/60 | 0/0/60 | 18/0/42 | 29/0/31 | — | 37/0/23 | 49/0/11 | 133/360 | 6/80 |
| KC Max | 0/0/60 | 0/0/60 | 3/0/57 | 16/0/44 | 23/0/37 | — | 47/0/13 | 89/360 | 1/80 |
| KC High | 0/0/60 | 0/0/60 | 2/0/58 | 7/0/53 | 11/0/49 | 13/0/47 | — | 33/360 | 8/80 |

## 最终总榜

EP2.3 的总榜加 Claude Code High、Claude Code Max、Kimi Code High 三席，共 17 席、17,680 局，Opus 和 Sonnet 是 5.6 版。

| 排名 | 选手 | 单挑 胜/平/负 | 混战夺冠 | 单挑分 | 混战分 | 综合分 |
|---:|---|---:|---:|---:|---:|---:|
| 1 | Astra | 916/0/44 | 1778 (79.4%) | 100.0 | 100.0 | 100.0 |
| 2 | Sol | 865/0/95 | 1523 (68.0%) | 93.7 | 85.7 | 89.7 |
| 3 | Sonnet 5.6 | 688/0/272 | 1419 (63.3%) | 76.3 | 79.8 | 78.1 |
| 4 | Opus 5.6 | 904/0/56 | 806 (36.0%) | 98.4 | 45.3 | 71.9 |
| 5 | 碳基米 | 722/0/238 | 1121 (50.0%) | 79.1 | 63.0 | 71.1 |
| 6 | 氦基米 | 578/0/382 | 820 (36.6%) | 67.8 | 46.1 | 56.9 |
| 7 | Mythos | 640/0/320 | 552 (24.6%) | 72.6 | 31.0 | 51.8 |
| 8 | 基米氖 | 653/0/307 | 409 (18.3%) | 73.6 | 23.0 | 48.3 |
| 9 | Kimi K3.2 Flash · Claude Code · High | 460/0/500 | 388 (17.3%) | 58.0 | 21.8 | 39.9 |
| 10 | Terra | 411/0/549 | 356 (15.9%) | 53.9 | 20.0 | 36.9 |
| 11 | 黑鱼 OCG | 365/0/595 | 137 (6.1%) | 50.0 | 7.7 | 28.8 |
| 12 | Kimi K3.1 Pro | 283/0/677 | 121 (5.4%) | 42.7 | 6.8 | 24.8 |
| 13 | 大肥鱼 fast | 303/0/657 | 42 (1.9%) | 44.6 | 2.4 | 23.5 |
| 14 | Kimi K3.2 Flash · Claude Code · Max | 191/0/769 | 29 (1.3%) | 32.7 | 1.6 | 17.2 |
| 15 | Kimi K3.2 Flash · Kimi Code · Max | 108/0/852 | 1 (0.0%) | 20.9 | 0.1 | 10.5 |
| 16 | Kimi K3.2 Flash · Kimi Code · High | 73/0/887 | 14 (0.6%) | 15.4 | 0.8 | 8.1 |
| 17 | 神秘模型 | 0/0/960 | 0 (0.0%) | 0.0 | 0.0 | 0.0 |

**每种组合只考了一次**，换一次考试名次可能会变，不能说明 High 档一定比 Max 档强。

## 在本机复现

本期沿用 [EP2](../EP2/) 的裁判、规则和地图，没有改动。先按 [EP2 的安装步骤](../EP2/README.md#1-安装工具) 装好编译工具，然后在 `EP2/` 目录里把本期的源码目录传给复现脚本：

```bash
cd EP2
python scripts/reproduce.py --match ../EP2.4/submissions/cc_high ../EP2.4/submissions/cc_max --html
python scripts/reproduce.py --match ../EP2.4/submissions/cc_high ../EP2.2/submissions/dsh_go --theme imperial_siege --html
```

比赛有实时限时，处理器负载会影响本机结果。查验历史名次请直接读 `results/` 里的逐局战绩。

## 目录

| 目录 | 内容 |
|---|---|
| [submissions/](submissions/) | 六席的封卷源码、考场事件、练习记录和统计 |
| [results/board/](results/board/) | 十七席最终总榜，本期新打 8,216 局的逐局战绩 |
| [results/vs_ep22/](results/vs_ep22/) | 新席加入 EP2.2 十六席的 3,945 局 |
| [results/kimi7/](results/kimi7/) | 七个 Kimi 内战的 1,400 局 |
| [characters/](characters/) | 三位新 Kimi 的立绘和四人合影 |

`results.jsonl` 是每局的终局数据（胜者、回合、胜因、双方资产、受到的伤害），`games.csv` 是同一份数据的表格版，`draw.json` 是赛程和地图种子。和 EP1、EP2 一样，仓库不放逐帧录像。

## 免责声明

成绩只代表本场对决胜负，不代表模型在其他环境下的实力。
本栏目纯属娱乐和学习交流，欢迎大家来看个热闹。

## 开源协议与署名

- 代码与数据沿用仓库的 [MIT 协议](../LICENSE)。参赛程序按封卷版本公开，考场事件只保留时间、工具名、保存和练习结果，已去掉本机路径、会话标识、请求头和凭据。
- 角色立绘（`characters/`）单独采用 [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/deed.zh-hans)，不适用 MIT。立绘画风参考 **@ZipZipPipe**，DeepSeek 原角色 **上善无形**。
- 视频：B 站 [影舞君](https://space.bilibili.com/2136221)。仓库不含视频、配音和音乐。
