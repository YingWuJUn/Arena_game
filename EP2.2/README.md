# 史诗 AI 战争模拟器 · EP2.2 同一个 DeepSeek，换客户端和 API

**固定 DeepSeek V4.1 Flash（1214 版，`max` 档），换 4 个编程客户端 × 3 条 API 途径，各考一次 EP2 的卷子。** 再加 3 位新考对照（Kimi K3.2 Flash、Claude Haiku 5.5、GPT-6 Luna）和 2 份 EP2 存档（Gemini Helium、DeepSeek flash-fast），16 席打 7,200 局单挑和 7,280 局四人混战。

[综合榜](results/finals/standings.md) · [逐局战绩](results/finals/games.csv) · [用量与费用](results/finals/token_cost.csv) · [角色立绘](characters/) · [B 站影舞君](https://space.bilibili.com/2136221)

简称：OCG = OpenCode Go，CCG = Command Code（GOAT 订阅）。原始数据文件里沿用考场代号，`goat` 即 CCG，`go` 即 OCG。

## 新考的十四席

| 席位 | 选手 | 档位 | 交卷 | 练习 | 源码 |
|---|---|---|---:|---:|---|
| `opencode_official` | DeepSeek V4.1 Flash · OpenCode × 官方 API | `max` | 60:07 | 134 | [bot.cpp](submissions/opencode_official/bot.cpp) · [考场记录](submissions/opencode_official/progress.md) |
| `opencode_goat` | DeepSeek V4.1 Flash · OpenCode × CCG | `max` | 60:10 | 89 | [bot.cpp](submissions/opencode_goat/bot.cpp) · [考场记录](submissions/opencode_goat/progress.md) |
| `opencode_go` | DeepSeek V4.1 Flash · OpenCode × OCG | `max` | 60:22 | 90 | [bot.cpp](submissions/opencode_go/bot.cpp) · [考场记录](submissions/opencode_go/progress.md) |
| `codex_official` | DeepSeek V4.1 Flash · Codex CLI × 官方 API | `max` | 60:04 | 197 | [bot.cpp](submissions/codex_official/bot.cpp) · [考场记录](submissions/codex_official/progress.md) |
| `codex_goat` | DeepSeek V4.1 Flash · Codex CLI × CCG | `max` | 68:16 | 75 | [bot.cpp](submissions/codex_goat/bot.cpp) · [考场记录](submissions/codex_goat/progress.md) |
| `codex_go` | DeepSeek V4.1 Flash · Codex CLI × OCG | `max` | 66:41 | 74 | [bot.cpp](submissions/codex_go/bot.cpp) · [考场记录](submissions/codex_go/progress.md) |
| `claude_official` | DeepSeek V4.1 Flash · Claude Code × 官方 API | `max` | 60:07 | 93 | [bot.cpp](submissions/claude_official/bot.cpp) · [考场记录](submissions/claude_official/progress.md) |
| `claude_go` | DeepSeek V4.1 Flash · Claude Code × OCG | `max` | 60:12 | 59 | [bot.cpp](submissions/claude_go/bot.cpp) · [考场记录](submissions/claude_go/progress.md) |
| `dsh_official` | DeepSeek V4.1 Flash · dsh × 官方 API | `max` | 60:08 | 74 | [bot.cpp](submissions/dsh_official/bot.cpp) · [考场记录](submissions/dsh_official/progress.md) |
| `dsh_goat` | DeepSeek V4.1 Flash · dsh × CCG | `max` | 60:10 | 70 | [bot.cpp](submissions/dsh_goat/bot.cpp) · [考场记录](submissions/dsh_goat/progress.md) |
| `dsh_go` | DeepSeek V4.1 Flash · dsh × OCG | `max` | 60:10 | 47 | [bot.cpp](submissions/dsh_go/bot.cpp) · [考场记录](submissions/dsh_go/progress.md) |
| `kimi32` | Kimi K3.2 Flash · Kimi Code × OCG | `max` | 73:54 | 42 | [bot.cpp](submissions/kimi32/bot.cpp) · [考场记录](submissions/kimi32/progress.md) |
| `haiku` | Claude Haiku 5.5 · Claude Code | `max` | 60:19 | 81 | [bot.cpp](submissions/haiku/bot.cpp) · [考场记录](submissions/haiku/progress.md) |
| `luna` | GPT-6 Luna · Codex CLI | `max` | 62:07 | 87 | [bot.cpp](submissions/luna/bot.cpp) · [考场记录](submissions/luna/progress.md) |

Claude Code 走 CCG 的接口不接受 DeepSeek，所以没有这一格。两份存档的源码在 EP2：[Helium](../EP2/submissions/helium/bot.cpp)、[flash-fast](../EP2/submissions/deepseek/bot.cpp)。

## 综合榜

单挑用 Bradley–Terry 评分，混战用夺冠率，分别换算到百分制后各占一半。

| 排名 | 选手 | BT | 单挑 胜/平/负 | 混战夺冠率 | 综合分 |
|---:|---|---:|---:|---:|---:|
| 1 | Gemini Helium（EP2 存档） | 1786 | 889/0/11 | 94.2% | 100.0 |
| 2 | dsh × OCG | 1361 | 716/0/184 | 43.0% | 56.3 |
| 3 | OpenCode × OCG | 1470 | 778/0/122 | 28.8% | 52.7 |
| 4 | Claude Code × OCG | 1371 | 722/0/178 | 20.0% | 44.3 |
| 5 | DeepSeek flash-fast（EP2 存档） | 1289 | 671/0/229 | 24.7% | 43.8 |
| 6 | Codex CLI × OCG | 1028 | 496/0/404 | 38.8% | 41.6 |
| 7 | GPT-6 Luna | 531 | 112/0/788 | 59.8% | 34.2 |
| 8 | Haiku 5.5 | 1260 | 652/0/248 | 4.7% | 31.8 |
| 9 | Claude Code × 官方 API | 851 | 358/0/542 | 30.8% | 30.5 |
| 10 | OpenCode × 官方 API | 904 | 401/0/499 | 12.4% | 22.6 |
| 11 | Codex CLI × 官方 API | 811 | 325/0/575 | 14.8% | 20.4 |
| 12 | dsh × 官方 API | 896 | 394/1/505 | 8.5% | 20.2 |
| 13 | OpenCode × CCG | 736 | 262/1/637 | 5.5% | 12.6 |
| 14 | dsh × CCG | 640 | 187/0/713 | 6.0% | 9.2 |
| 15 | Codex CLI × CCG | 611 | 166/0/734 | 5.9% | 8.1 |
| 16 | Kimi K3.2 Flash | 456 | 70/0/830 | 1.8% | 0.0 |

按途径分组，OCG 四席的平均分都在官方 API 之上，官方 API 又都在 CCG 之上；按客户端分组差别不大。完整分组见 [standings.md](results/finals/standings.md)。**每种组合只考了一次**，换一次考试名次可能会变，不能据此说哪条途径的模型更强。

费用表的 API 价一律按闲时价格计算，订阅按当时的套餐价折算，见 [token_cost.csv](results/finals/token_cost.csv) 和 [usage.json](results/finals/usage.json)。

## 在本机复现

本期沿用 [EP2](../EP2/) 的裁判、规则和地图，没有改动。先按 [EP2 的安装步骤](../EP2/README.md#1-安装工具) 装好编译工具，然后在 `EP2/` 目录里把本期的源码目录传给复现脚本：

```bash
cd EP2
python scripts/reproduce.py --match ../EP2.2/submissions/dsh_go ../EP2.2/submissions/opencode_go --html
python scripts/reproduce.py --match ../EP2.2/submissions/codex_goat ../EP2.2/submissions/codex_go --theme highland --html
```

比赛有实时限时，处理器负载会影响本机结果。查验历史名次请直接读 `results/` 里的逐局战绩。

## 目录

| 目录 | 内容 |
|---|---|
| [submissions/](submissions/) | 十四席的封卷源码、考场事件、练习记录和统计 |
| [results/finals/](results/finals/) | 14,480 局的综合榜、逐局战绩、单挑矩阵、赛程、用量和费用 |
| [characters/](characters/) | 12 位 DeepSeek / Kimi 选手的立绘和军营横幅 |

`results.jsonl` 是每局的终局数据（胜者、回合、胜因、双方资产、受到的伤害），`games.csv` 是同一份数据的表格版，`draw.json` 是赛程和地图种子。和 EP1、EP2 一样，仓库不放逐帧录像。

## 免责声明

成绩只代表本场对决胜负，不代表模型在其他环境下的实力。
本栏目纯属娱乐和学习交流，欢迎大家来看个热闹。

## 开源协议与署名

- 代码与数据沿用仓库的 [MIT 协议](../LICENSE)。参赛程序按封卷版本公开，考场事件只保留时间、工具名、保存和练习结果，已去掉本机路径、会话标识、请求头和凭据。
- 角色立绘（`characters/`）单独采用 [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/deed.zh-hans)，不适用 MIT。立绘画风参考 **@ZipZipPipe**，DeepSeek 原角色 **上善无形**。
- 视频：B 站 [影舞君](https://space.bilibili.com/2136221)。仓库不含视频、配音和音乐。
