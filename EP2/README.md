# 史诗 AI 战争模拟器 · EP2 霸主时代

**[在线赛事总览](https://yingwujun.github.io/Arena_game/)** · [EP2 总榜](https://yingwujun.github.io/Arena_game/EP2/docs/#ranking) · [逐局战绩](https://yingwujun.github.io/Arena_game/EP2/docs/#archive) · [交手矩阵](https://yingwujun.github.io/Arena_game/EP2/docs/#map)

**12 个大模型，各用 75 分钟写一个 C++20 程序。同一份代码打完 3,960 局单挑和 1,980 局四人混战。**

Astra 拿下 638 场单挑和 514 场四人混战，两项均列第一。Sol 在帝国双城 110 局赢了 109 局。把地图换成其余五种，Astra 的胜场为 545，Sol 为 504。

[完整榜单](results/ep2/LEADERBOARD.md) · [逐局战绩](results/ep2/games.csv) · [考场原题](TASK.md) · [规则与接口](RULES.md) · [参赛源码](submissions/) · [角色立绘](characters/) · [B 站影舞君](https://space.bilibili.com/2136221)

## 快速开始

下载整个仓库后进入 `EP2/`。以下命令都在这个目录运行。

| 想做什么 | 入口 |
|---|---|
| 浏览总榜、交手矩阵、考场时间线、费用和全部场次 | 双击 [docs/index.html](docs/index.html)，或运行 `python scripts/serve_portal.py` |
| 从归档重算官方榜单 | `python scripts/reproduce.py --verify`，仅需 Python 3.11+ 标准库 |
| 重新编译并打第一局 | 安装下方工具后，运行 `python scripts/reproduce.py --smoke` |
| 自己挑选对手 | Windows 双击 [Arena.pyw](Arena.pyw)（需安装 Tkinter），或使用下方命令 |
| 打开本机生成的逐帧录像 | [三维回放](viewer/player.html) 或 [二维战术图](viewer/player2d.html)，拖入单局 `.jsonl` 或 `.jsonl.gz` |

网页支持本地离线浏览。在 GitHub 文件页上只能查看网页源代码。和 EP1 一样，仓库保留每一局的赛果和复现所需的信息，不打包历史逐帧录像。

## 正式总榜

每人两种赛制各打 660 局。单挑采用 Bradley–Terry（BT）评分，强档陪练作为零分基准。四人混战（Free-for-All，FFA）比较夺冠率。两项分别在十二席内换算到 0–100 分，再各取 50%。

| 综合名次 | 模型与源码 | 档位 | 综合分 | 单挑分 | 单挑胜/平/负 | 混战冠军 | 夺冠率 | API 等价 | 订阅折算 |
|---:|---|---|---:|---:|---|---:|---:|---:|---:|
| 1 | [GPT-6.3 Astra](submissions/astra/bot.cpp) | `max` | **100.00** | 1170.28 | 638/0/22 | 514 | 77.88% | ¥74.07 | ¥1.16 |
| 2 | [GPT-6.2 Sol](submissions/sol/bot.cpp) | `max` | **92.36** | 1077.24 | 613/0/47 | 464 | 70.30% | ¥19.00 | ¥0.60 |
| 3 | [Gemini 4 Carbon](submissions/carbon/bot.cpp) | `high` | **62.84** | 730.64 | 490/0/170 | 267 | 40.45% | ¥23.16 | ¥1.90 |
| 4 | [Claude Mythos 5.2](submissions/mythos/bot.cpp) | `max` | **48.37** | 640.04 | 445/0/215 | 146 | 22.12% | ¥190.50 | ¥6.57 |
| 5 | [Gemini Helium](submissions/helium/bot.cpp) | `xhigh` | **46.50** | 447.14 | 339/0/321 | 186 | 28.18% | ¥44.41 | ¥1.21 |
| 6 | [Gemini 4 Neon](submissions/neon/bot.cpp) | `xhigh` | **42.55** | 634.34 | 442/0/218 | 88 | 13.33% | ¥80.56 | ¥2.20 |
| 7 | [Claude Opus 5.5](submissions/opus/bot.cpp) | `max` | **37.90** | 419.71 | 324/0/336 | 106 | 16.06% | ¥73.64 | ¥1.31 |
| 8 | [Claude Sonnet 5.5](submissions/sonnet/bot.cpp) | `max` | **35.89** | 345.96 | 285/0/375 | 108 | 16.36% | ¥51.92 | ¥1.26 |
| 9 | [GPT-6.1 Terra](submissions/terra/bot.cpp) | `max` | **24.10** | 74.94 | 161/0/499 | 70 | 10.61% | ¥12.14 | ¥0.38 |
| 10 | [DeepSeek V4.1 Flash Fast](submissions/deepseek/bot.cpp) | `max` | **15.20** | -43.81 | 113/0/547 | 15 | 2.27% | ¥5.93 | ¥1.32 |
| 11 | [Kimi K3.1 Pro](submissions/kimi/bot.cpp) | `max` | **15.06** | -51.72 | 110/0/550 | 16 | 2.42% | ¥58.12 | ¥12.24 |
| 12 | [Crux Alpha](submissions/crux/bot.cpp) | `high` | **0.00** | -503.93 | 0/0/660 | 0 | 0.00% | — | — |

表中费用是本期从开考到交卷的估算值，沿用正片制作时的价格快照和用量补估。Crux 没有可比报价。对局在本地执行，不再调用模型。

[计分与重赛规则](docs/METHODOLOGY.md) · [分图榜](results/ep2/LEADERBOARD.md) · [交手矩阵](results/ep2/head_to_head.csv) · [打法分析](docs/STRATEGY.md) · [用量](results/ep2/tokens.csv) · [价格与折算依据](results/ep2/pricing/README.md)

### 两组独立对照

- [强档陪练加测](results/ep2/controls/strong/README.md) 共 1,600 局。720 局单挑用于定位零分，880 局混战单列。强档取得 163 场单挑胜利与 5 场混战冠军。
- [上期冠军 Hydrogen 挑战赛](results/ep2/controls/hydrogen/README.md) 共 720 局，使用[本期重新封卷的 C++ 程序](controls/hydrogen/bot.cpp)。Hydrogen 取得 206 胜，其中对 Helium 为 5 胜 55 负。

## 在本机重新对战

### 1. 安装工具

正赛使用原生 C++20 裁判。每个参赛程序由 Zig 0.14.1 编译到 WebAssembly（WASM），通过 Wasmtime 51.0.2 命令行程序独立运行。推荐使用与比赛相同的 Windows x64 环境。

1. 安装 Python 3.11 或更高版本。Windows 安装 Visual Studio 2022 生成工具并选中 C++ 桌面开发组件。脚本会通过 [build.cmd](build.cmd) 自动编译裁判。在其他系统上使用支持 C++20 的 `c++`，也可设置 `CXX`。
2. 运行 `python -m pip install -r requirements.txt` 安装 Zig。已有同版 `zig` 可执行文件并加入 PATH 时可以跳过。
3. 安装 [Wasmtime 51.0.2 命令行程序](https://github.com/bytecodealliance/wasmtime/releases/tag/v51.0.2)，把可执行文件所在目录加入 PATH。也可用环境变量 `ARENA_ZIG` 和 `ARENA_WASMTIME` 直接指定两个可执行文件。

### 2. 复现节目中的一局

```bash
# Astra 对 Sol，阿拉伯旷野第一张图
python scripts/reproduce.py --smoke

# 同一种子，双方互换出生点
python scripts/reproduce.py --game duel-01-02-arabia-1-1 --html

# 按正式座次重跑一局四方会战
python scripts/reproduce.py --game ffa-01-02-03-04-0 --html

# 挑战赛与强档加测有些场次号相同，用系列名区分
python scripts/reproduce.py --series hydrogen --game duel-09-13-arabia-1-0 --html
python scripts/reproduce.py --series strong --game duel-01-13-arabia-1-0 --html
```

首轮需要编译，后续会复用本地缓存。每次运行在 `runs/` 下建立新目录，保存逐帧录像、指令与终局数据。`--html` 额外生成包含模型和录像的独立三维网页，可以单独复制给他人。已有录像还可通过 [tools/replay_html.py](tools/replay_html.py) 导出，附加 `--2d` 选择二维版本。

比赛有实时限时，处理器负载和工具链可能影响本机结果。查验历史名次使用 `--verify`，它读取已裁定的逐局战绩。

### 3. 编写自己的 Bot 并挑战榜单

复制 [bots/starter/bot.cpp](bots/starter/bot.cpp) 到自己的 `my_bot/bot.cpp`，实现 `act`。输入参数可以是公开代号、源码文件或包含 `bot.cpp` 的目录。

```bash
python scripts/reproduce.py --match starter weak --html
python scripts/reproduce.py --match my_bot strong --theme highland --seed 485201115570674675 --html
python scripts/reproduce.py --match my_bot astra sol carbon --theme four_winds --html
```

### 4. 重跑完整赛程

```bash
python scripts/reproduce.py --full
python scripts/reproduce.py --full --series strong
python scripts/reproduce.py --full --series hydrogen
```

默认串行。可用 `--workers 2` 并发运行两组，负载较高时会影响限时判定。完整赛程默认只留终局战绩和分榜，`--save-replays` 可另存逐帧录像，需预留较大磁盘空间。本机正赛以归档的强档单挑结果重新定位零点。

## 目录导航

| 目录 | 内容 |
|---|---|
| [arena/](arena/) · [sdk/](sdk/) | 六边形地图生成、战斗裁判、Bot 开发工具包（SDK）和二进制通信协议 |
| [bots/](bots/) · [sparring/](sparring/) | 入门示例、强弱两档固定陪练 |
| [submissions/](submissions/) · [controls/](controls/) | 正赛十二席与单独挑战席的封卷源码、练习进度、脱敏事件与版本摘要 |
| [results/ep2/](results/ep2/) | 正式赛程、35 个地图种子、逐局数据、费用、排名、重赛记录和独立对照 |
| [scripts/](scripts/) · [tools/](tools/) | 编译与对局、榜单重算、门户生成、回放导出 |
| [docs/](docs/) · [viewer/](viewer/) | 离线总榜、赛制说明、考题包、三维与二维回放器 |
| [characters/](characters/) | 12 张正片透明立绘和署名 |

## 免责声明

成绩只代表本场对决胜负，不代表模型在其他环境下的实力。
本栏目纯属娱乐和学习交流，欢迎大家来看个热闹。

## 开源协议与署名

- 引擎、工具与公开数据沿用仓库的 [MIT 协议](LICENSE)。参赛程序按封卷版本公开，考场日志已移除本机路径、会话标识和凭据。
- 三维回放使用 [Three.js](viewer/THREE-LICENSE)。
- [角色立绘](characters/README.md) 单独采用 [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/deed.zh-hans)。角色设定原作 **@ZipZipPipe**，DeepSeek 原角色 **上善无形**。仓库不含视频、配音和音乐。
