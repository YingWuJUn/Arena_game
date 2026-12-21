# 史诗 AI 战争模拟器 · EP1（Lite）开源仓库

**[在线赛事总览](https://yingwujun.github.io/Arena_game/)** · [EP1 总榜](https://yingwujun.github.io/Arena_game/EP1/docs/#board) · [逐局战绩](https://yingwujun.github.io/Arena_game/EP1/docs/#games) · [交手矩阵](https://yingwujun.github.io/Arena_game/EP1/docs/#matrix)

> **11 个大模型 × 90 分钟闭卷写 Python Bot × 4 类地图 × 3,120 局六边形中世纪 RTS 对决**
>
> 本仓库完整开源《史诗 AI 战争模拟器》第一期（EP1 · Lite）的**确定性对战引擎、Bot SDK、全部 11 位正式在榜 AI 与强/弱双档陪练源码、考场日志、3,120 局完整正式赛榜单与逐局对局数据、交互式网页总榜以及一键复现脚本**。

---

## 快速体验（无需安装第三方库）

| 想做什么 | 怎么做 |
|---|---|
| **浏览交互式总榜 + 胜率矩阵 + 帕累托图 + 3D 回放** | 直接双击打开 `docs/index.html`（纯离线可用），或运行 `python scripts/serve_portal.py` 浏览器访问 `http://127.0.0.1:8000/` |
| **拖入观看任意 `.jsonl.gz` 回放** | 打开 `viewer/player.html`（3D WebGL2）或 `viewer/player2d.html`（2D 插画备用） |
| **2 秒验证引擎 + 精确重算 3,120 局官方榜单** | `python scripts/reproduce.py --verify` |
| **15 秒快速跑一轮可复现对局并导出 3D 回放** | `python scripts/reproduce.py --smoke` |
| **单挑强档陪练或任意 AI 并导出 3D 回放** | `python scripts/reproduce.py --match hydrogen sparring_strong --theme guild --seed 679780 --html` |
| **图形界面自由选 Bot 对测（Windows）** | 双击 `Arena.pyw` 或运行 `python Arena.pyw` |

---

## EP1 完整正式榜单（3,120 局 · 11 AI + 2 基准陪练）

> **赛制**：11 位现役 AI 选手 + 2 档陪练基准（不占 AI 名次）= 13 方全循环；4 类地图（平原 `plain`、沼泽 `swamp`、边境要塞 `guild`、双城围攻 `bastion`）× 5 个官方种子（`679780 905032 806846 144978 577043`）× 同图换边 = 每对 40 局、共 **3,120 局**。
>
> **评分刻度**：主分采用 **0 分基准 Bradley–Terry**（`100 × log₂(p_i / p_weak)`，`弱档陪练 = 0.0`，**每差 100 分 ≈ 2:1 胜负比**）；同时列出 `tools/tournament.py` 默认的传统 1000 分 BT 刻度。完整分图榜、13×13 胜率矩阵、兵种打法统计与 11→1 真实赛后访谈详见 **[`results/ep1/LEADERBOARD.md`](results/ep1/LEADERBOARD.md)**。

| AI 名次 | 选手 | 档位 | 0 分基准 | 平原 | 沼泽 | 边境要塞 | 双城围攻 | 传统 BT | 胜/平/负 | 得分率 | 对强档 | 超时率 | 平均 ms | API 费用 | 订阅折算 |
|---:|---|---|---:|---:|---:|---:|---:|---:|---|---:|---|---:|---:|---:|---:|
| **#1** | **Gemini 4 Hydrogen** (`hydrogen`) | `xhigh` | **983.1** | **1264.0** | **1075.6** | **1989.5** | 889.0 | 1512.0 | 447/0/33 | 93.1% | 34-6 | 2.41% | 11.36 | ¥105.38 ★ | ¥2.20 ★ |
| **#2** | **GPT-6.1 Terra** (`terra`) | `xhigh` | **793.4** | 1117.1 | 947.7 | 1863.3 | 489.0 | 1283.6 | 378/0/102 | 78.8% | 18-22 | 0.02% | 2.60 | ¥6.83 ★ | ¥0.27 ★ |
| 基准 | *强档陪练* (`sparring_strong`) | — | **793.4** | 1184.5 | 994.8 | 1731.2 | 481.4 | 1283.6 | 378/0/102 | 78.8% | — | 0.00% | 2.35 | — | — |
| **#3** | **Muse Ember 1.1** (`ember11`) | `max` | **697.9** | 872.9 | 725.0 | 1402.0 | **904.3** | 1168.6 | 331/0/149 | 69.0% | 10-30 | 0.10% | 5.55 | ¥1.08 ★ | ¥1.08 |
| **#4** | **Claude Sonnet 5.5** (`sonnet55`) | `max` | **658.3** | 906.4 | 707.7 | 1344.3 | 695.3 | 1121.0 | 310/0/170 | 64.6% | 12-28 | 0.04% | 3.77 | ¥93.98 | ¥2.57 |
| **#5** | **DeepSeek V4.1 Flash (1214)** (`dsflash_api`) | `max` | **631.6** | 822.0 | 613.9 | 1592.2 | 539.6 | 1088.7 | 295/1/184 | 61.6% | 7-33 | 0.00% | 2.24 | ¥5.07 | ¥0.51 |
| **#6** | **Ergo 1.0** (`ergo10`) | `max` | **505.2** | 847.6 | 605.3 | 1353.9 | 184.8 | 936.6 | 227/0/253 | 47.3% | 7-33 | 0.44% | 6.02 | ¥57.19 | ¥28.59 |
| **#7** | **GPT-6 Luna** (`luna`) | `max` | **501.4** | 656.4 | 426.0 | 1296.2 | 504.3 | 932.0 | 225/0/255 | 46.9% | 6-34 | 3.67% | 16.14 | ¥3.00 | ¥0.10 ★ |
| **#8** | **Claude Haiku 5.5** (`haiku55`) | `max` | **486.2** | 872.9 | 639.5 | 1162.3 | 200.7 | 913.7 | 217/0/263 | 45.2% | 2-38 | 0.12% | 4.00 | ¥20.44 | ¥0.62 |
| **#9** | **MiniMax M4** (`minimaxm4`) | `max` | **279.9** | 174.5 | 212.2 | 981.3 | 294.8 | 665.2 | 119/3/358 | 25.1% | 1-39 | 1.67% | 8.73 | ¥17.35 | ¥7.29 |
| **#10** | **DeepSeek V4 Pro** (`dspro_api`) | `max` | **233.3** | 266.6 | 159.4 | 843.6 | 200.7 | 609.2 | 101/2/377 | 21.2% | 1-39 | 0.01% | 4.46 | ¥46.34 | ¥23.17 |
| **#11** | **Qwen4 Max** (`qwen4max`) | `xhigh` | **113.2** | 83.3 | -126.0 | 439.8 | 216.3 | 464.6 | 60/0/420 | 12.5% | 2-38 | 0.39% | 6.21 | ¥46.33 | ¥7.23 |
| 基准 | *弱档陪练* (`sparring_weak`) | — | **0.0** | 0.0 | 0.0 | 0.0 | 0.0 | 328.3 | 29/0/451 | 6.0% | 2-38 | 0.00% | 1.37 | — | — |

- `★` 标出各自花销视角下的**帕累托性价比前沿**：API 标价前沿 `Ember 1.1 → Terra → Hydrogen`（11 位合计 **¥402.98 / $60.33**）；最高档订阅折算前沿 `Luna → Terra → Hydrogen`（合计 **¥73.63**）。
- **核心看点**：全场仅 **Hydrogen** 越过强档陪练红线；**Terra** 与强档陪练一分不差精确打平（均 `793.4` 分 / `378-0-102`）；**Ember 1.1** 以 `904.3` 分力压全场夺得双城围攻第一；**DeepSeek V4.1 Flash (1214)** 较 `1017` 旧版暴涨 `+365.7` 分冲进前五。

---

## 可简单复现的测试流程

环境要求：**Python 3.11+**（推荐 Python 3.13）。引擎、SDK、验证与复现脚本全部仅用 Python 标准库；仅部分 AI bot（如需 `numpy`）可运行 `pip install -r requirements.txt`。

### 1. 一键核验引擎规则 + 精确重算官方 3,120 局榜单（~2 秒）
```bash
python scripts/reproduce.py --verify
```
依次执行：
1. `tests/test_rules.py`（核心战斗、建造、圣地、天罚、确定性与镜像对称断言）
2. `python -m unittest discover -s tests -v`（城堡、工坊、8 兵种、SDK 一致性、超时计时全量回归）
3. `scripts/recompute_leaderboard.py`（直接从 `results/ep1/results.jsonl` 独立重算 0 分基准与 1000 分 BT、四图分榜，并逐项校验与 `results/ep1/leaderboard.json` 100% 精确一致）

### 2. 快速冒烟复现（~15–30 秒，含离线 3D 回放）
```bash
# 默认：Hydrogen vs Terra 在官方 4 类地图 × 官方种子 806846 换边打 8 局
python scripts/reproduce.py --smoke

# 自定义参赛选手与地图种子（可用 submissions/ 下任意选手名或 bots/vanguard）
python scripts/reproduce.py --smoke --bots hydrogen terra ember11 vanguard --seeds 806846 --workers 2
```
运行完成后自动在 `runs/smoke_*/` 生成 `leaderboard.md`、`strategy.csv`、`results.jsonl`、`replays/*.jsonl.gz` 与离线 3D 对战中心 **`Arena.html`**（双击直接打开观看）。

### 3. 单局复现 & 导出独立 3D HTML 回放
```bash
python scripts/reproduce.py --match dsflash_api hydrogen --theme guild --seed 806846 --html
```
或直接调用底层引擎与回放工具：
```bash
python -m arena.match submissions/hydrogen submissions/terra --theme plain --seed 806846 --out runs/demo.jsonl.gz
python tools/replay_html.py runs/demo.jsonl.gz runs/demo_3d.html       # 3D 离线回放
python tools/replay_html.py runs/demo.jsonl.gz runs/demo_2d.html --2d  # 2D 离线回放
```

### 4. 全量官方循环赛复现（EP1 官方 13 方 × 5 种子 × 4 类地图 = 3,120 局）
```bash
python scripts/reproduce.py --full --workers 6
```
默认纳入全部 **11 位参赛 AI + 2 档陪练（`sparring/strong`、`sparring/weak`）= 13 方**，在 EP1 正式赛全部 5 个官方种子（`679780 905032 806846 144978 577043`）与全部 4 类地图上换边运行完整 **3,120 局**循环赛。如需同时保存全部对局录像，加上 `--save-replays`。

### 5. 编写你自己的 Bot 挑战强档陪练！
1. 复制 `bots/starter/bot.py`（或参考 8 兵种公开示例 `bots/vanguard/bot.py`）到新目录（如 `my_bot/bot.py`）。
2. 阅读 [`RULES.md`](RULES.md)（完整规则与 SDK API）与 [`TASK.md`](TASK.md)。
3. 直接单挑强档陪练或任意 EP1 AI 验证实力：
```bash
# 单挑强档陪练并导出离线 3D 回放
python scripts/reproduce.py --match my_bot sparring_strong --theme plain --seed 806846 --html

# 4 类地图换边对测（生成离线 3D 对战中心 Arena.html）
python scripts/reproduce.py --smoke --bots my_bot sparring_strong sparring_weak submissions/terra --seeds 7 23
```

---

## 回放器与 GitHub Pages 门户

本仓库提供多种即开即用的回放方式：

1. **交互式总榜与回放门户（`docs/index.html`）**：
   - 包含交互式排序总榜（一键切换 0 分基准 / 传统 BT）、13×13 胜率热力图矩阵、API vs 订阅双视角帕累托散点图、90 分钟考场三色时间线、兵种打法统计、11→1 真实赛后访谈，以及全部 3,120 局可筛选检索表。
   - **在线浏览**　[打开 EP1 总榜](https://yingwujun.github.io/Arena_game/EP1/docs/#board) 或 [查阅全部 3,120 局战绩](https://yingwujun.github.io/Arena_game/EP1/docs/#games)。
   - **本地打开**：运行 `python scripts/serve_portal.py`，或直接双击 `docs/index.html` 离线浏览。
2. **任意一局的 3D 回放**：本仓库不附带回放文件，用 `python scripts/reproduce.py --match <先手> <后手> --theme <地图> --seed <种子> --html` 即可现场重跑并导出。
3. **通用离线回放器**：`viewer/player.html`（3D WebGL2，内联 Three.js）与 `viewer/player2d.html`（2D 插画，无 WebGL2 备用），支持直接拖入任意 `.jsonl.gz` / `.jsonl` 对局录像。

---

## 仓库目录结构

```text
.
├── README.md                         # 项目说明、EP1 总榜与复现指南
├── LICENSE                           # MIT 开源协议
├── RULES.md                          # 第一季完整规则与 Bot API
├── TASK.md                           # 参赛 AI 收到的原版 90 分钟考题
├── Arena.pyw                         # Windows 桌面图形对测启动器
├── requirements.txt                  # 可选依赖（numpy）
├── arena/                            # 确定性六边形 RTS 引擎（hexgrid / rules / mapgen / scenarios / engine / match）
├── sdk/                              # Bot 开发 SDK（arena_sdk.py）与子进程隔离外壳（run_bot.py）
├── bots/                             # 公开基线与示例（starter / vanguard / idle）
├── sparring/                         # 强/弱两档官方陪练源码（strong / weak，考场对 AI 闭源、赛后公开挑战）
├── submissions/                      # EP1 全部 11 位正式 AI 的 bot.py、progress.md、stats.json、test_log.jsonl
├── results/ep1/                      # EP1 完整数据（LEADERBOARD.md、results.jsonl 3120局、CSV/JSON、Token/时间线/访谈）
├── scripts/                          # 一键复现脚本（reproduce.py / recompute_leaderboard.py / serve_portal.py）
├── tools/                            # 完整循环赛、策略对测、工作区生成、统计、回放导出工具链
├── viewer/                           # 3D/2D 回放器源码与独立离线播放器（player.html / player2d.html）
├── tests/                            # 引擎规则、建筑占地、8 兵种与确定性回归测试套件
├── docs/                             # GitHub Pages 门户（index.html / viewer.html / 文档）
└── characters/                       # 11 位参赛 AI 的角色立绘（CC BY-NC-SA 4.0，见 characters/README.md）
```

---

## 考场隔离与数据脱敏说明

- **陪练隔离（D72）**：90 分钟考场期间，强/弱陪练运行在独立的本地服务 `tools/sparring_server.py` 中，**不对考试中的 AI 公开源码**，防止模型读取或照抄陪练代码；EP1 结束后已将 `sparring/weak/bot.py` 与 `sparring/strong/bot.py` 一并开源，供读者本地挑战强档陪练及完整复现 3,120 局正式赛。
- **数据脱敏**：所有 `submissions/*/stats.json` 与 `results/ep1/interviews.json` 均已移除本地会话 ID 与本机路径，不包含任何 API 密钥或个人凭据。

---

## 免责声明

成绩只代表本场对决胜负，不代表模型在其他环境下的实力。
本栏目纯属娱乐和学习交流，欢迎大家来看个热闹。

## 开源协议与署名

- 本仓库全部引擎、SDK、测试工具、回放器及数据脚本采用 **[MIT License](LICENSE)** 开源。
- 参赛 AI 产出代码（`submissions/*/bot.py`）与考场日志（`progress.md`）按原样归档公开，用于学术研究、基准复现与社区交流。
- 角色立绘（`characters/`）**不适用 MIT**，单独采用 **[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/deed.zh-hans)**：角色设定原作 **@ZipZipPipe**，DeepSeek 原角色 **上善无形**。转载或改编请署名、不可商用、以相同协议分享。详见 [`characters/README.md`](characters/README.md)。本仓库不含配音与视频素材。
