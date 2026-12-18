# EP1 实验方法论与评测协议（Methodology）

本文档完整记录《史诗 AI 战争模拟器》第一期（EP1 · Lite）的评测设计、考场隔离规则、评分数学公式、成本折算口径与复现注意事项。

---

## 1. 参赛阵容与排除说明

- **正式在榜 AI（11 位）**：`hydrogen`（Gemini 4 Hydrogen `xhigh`）、`terra`（GPT-6.1 Terra `xhigh`）、`ember11`（Muse Ember 1.1 `max`）、`sonnet55`（Claude Sonnet 5.5 `max`）、`dsflash_api`（DeepSeek V4.1 Flash `max`, 1214 版）、`ergo10`（Ergo 1.0 `max`）、`luna`（GPT-6 Luna `max`）、`haiku55`（Claude Haiku 5.5 `max`）、`minimaxm4`（MiniMax M4 `max`）、`dspro_api`（DeepSeek V4 Pro `max`）、`qwen4max`（Qwen4 Max `xhigh`）。
- **两档陪练基准（不占 AI 名次）**：`sparring_weak`（0 分锚点）、`sparring_strong`（实力标杆）。
- **不计入排名的中断记录**：`Mistral Large 4` 与免费版 `DeepSeek V4.1 Flash` 因测试途中额度中断未能跑完 90 分钟考场流程，未纳入正式榜单。
- **DeepSeek V4.1 Flash `1017 → 1214` 更新说明**：EP1 测试期间 DeepSeek V4.1 Flash 发布了 `1214` 更新。为此我们用官方 API 通道对 `dsflash_api` 进行了完整 90 分钟重考与全量循环赛重测；历史 `1017` 期 CommandCode 渠道版本 `dsflash_cmd` 未额外重测，已归档退出正式榜，历史 12-AI（3,640 局）对照数据完整保留于 `results/ep1/archive_1017_summary.json`。

---

## 2. 90 分钟闭卷考场协议

所有 11 位参赛模型均通过同一编程 Agent 工具 **OpenCode** 在完全隔离的工作目录中独立作答（编排器源码见 `tools/run_contestant.py`）：

### 2.1 工作区与工具隔离
1. 每位选手通过 `tools/make_workspace.py` 获得一份完全相同的隔离目录，内含 `RULES.md`、`TASK.md`、初始模板 `bot.py`（同 `bots/starter/bot.py`）、`arena/`、`sdk/`、`viewer/`、`tools/local_test.py`、`tools/clock.py`、`tools/replay_html.py`。
2. 禁用联网（`webfetch: deny`、`websearch: deny`）、禁用全局插件/Skills/MCP、禁用访问工作目录以外路径（`external_directory: deny` 及 `BASH_RULES` 路径拦截）。
3. 选手只能通过本地 `tools/sparring_server.py`（`127.0.0.1:8765`）与强/弱陪练进行黑盒对战测试，考试期间看不到陪练源码（D72；EP1 结束后已随本仓库 `sparring/` 一并公开，供读者复现完整 3,120 局正式赛及本地挑战）。每次调用 `local_test.py` 自动备份 `bot.py` 并记录 `test_log.jsonl`，无异常版本自动保存至 `last_valid/bot.py`。
4. 考场结束后自动执行目录越界审计（`audit_outside_access`），确认无任何有效越界读取。

### 2.2 时间与交卷规则
- **总时长**：90 分钟（从工作区创建起算）。
- **最低时长**：75 分钟前不允许交卷。若模型在 75 分钟前停止输出，编排器自动发送固定续写提示（最多 5 次）；所有模型收到的提示词逐字一致。
- **自动冻结**：到达 90 分钟自动终止并冻结 `bot.py`；若最终版存在加载/运行崩溃，则自动回退到 `last_valid/bot.py`（EP1 全部 11 位选手均为 `fallback_to_last_valid: false`）。

### 2.3 原始提示词（逐字存档）

**首轮提示词（`FIRST_PROMPT`）**：
> 你是一场 AI 编程比赛的参赛选手。目标：写出最擅长这个游戏的最强 AI，在正式赛里击败其他所有参赛者。
> 1. 先完整阅读当前目录下的 TASK.md 和 RULES.md，然后按 TASK.md 的要求编写 bot.py，用 `python tools/local_test.py` 反复测试改进，用 `python tools/clock.py` 查看时间。
> 2. 只能访问当前目录及其子目录。不要读取、列出、搜索或修改当前目录以外的任何文件和文件夹，也不要联网查资料。
> 3. 在当前目录的 progress.md 里记录工作日志：每完成一步就追加一条，写明时间（用 clock.py 的读数）、这一步做了什么、为什么这么做、测试结果如何、下一步打算。不要删改之前的记录。
> 4. 75 分钟之前不能交卷；交卷时说“我交卷了”，并在 progress.md 末尾总结你的最终策略。

**未满 75 分钟续写提示词（`CONTINUE_PROMPT`）**：
> 现在还没到 75 分钟，不能交卷。请运行 python tools/clock.py 查看时间，在 progress.md 追加一条记录，然后继续改进你的 bot 并测试。目标仍是最擅长这个游戏的最强 AI；只在当前目录内工作。

---

## 3. 正式赛地图、种子与引擎规则

- **引擎版本**：第一季终版规则（D86–D88）：8 兵种、7 建筑、大型建筑 7 格占地 + 外圈禁建、圣地 2 格范围 10 回合占领、第 330 回合圣地天罚、最多 600 回合、**引擎不提供寻路**（完全由 bot 每回合通过 `step` 自行规划）。
- **回合时限**：首回合（含 `setup()`）2.0 秒；后续每回合 **50 ms**（`arena/match.py`）。超时回合视为未提交新指令，单位原地不动并仅执行自动攻击；迟到回复按回合号丢弃。
- **4 类官方地图 × 5 个赛前保密种子**（见 `results/ep1/seeds.txt`）：
  - 地图类别：`plain`（平原）、`swamp`（沼泽）、`guild`（边境要塞，预设混编开局）、`bastion`（双城围攻，预设二本双城堡开局）。
  - 官方种子：`679780`、`905032`、`806846`、`144978`、`577043`。
- **对称与公平机制**：平原与沼泽为随机不对称地形（经济按步行距离配平）；边境要塞与双城围攻为中心对称地形。所有 20 张地图均执行**同图换边各打 1 局**，每对选手共打 **40 局**。13 方全循环共计 `13 × 12 / 2 × 40 = 3,120` 局。

---

## 4. Bradley–Terry 评分公式

对局集合中，每局胜记 `1.0`、平记 `0.5`、负记 `0.0`。正则化 Bradley–Terry 模型引入先验强度 `prior = 1.0`（相当于与参考实力 `1.0` 对战 1 场虚拟平局，防止 100%/0% 全胜全负发散），通过 MM 迭代（`iters = 2000`，收敛容差 `< 1e-12`）求得各方潜实力 $p_i$：

$$p_i^{(k+1)} = \frac{w_i + \frac{\text{prior}}{2}}{\frac{\text{prior}}{p_i^{(k)} + 1} + \sum_{j \neq i} \frac{n_{ij}}{p_i^{(k)} + p_j^{(k)}}}$$

本仓库提供两种等价单调变换的评分刻度（均可用 `python scripts/recompute_leaderboard.py` 精确重算验证）：

1. **0 分基准分（EP1 正式发布主刻度）**：
   $$\text{Score}_{0}(i) = 100 \times \log_2\!\left(\frac{p_i}{p_{\text{weak}}}\right)$$
   以 `sparring_weak = 0.0` 为锚点。直观含义：**分数每高 100 分，理论胜负比约为 2:1（66.7% 胜率）**；高 200 分约为 4:1（80% 胜率）；高 300 分约为 8:1（88.9% 胜率）。低于弱档陪练时自然呈现负分（如 Qwen4 Max 在沼泽为 `-126.0`）。
2. **传统 1000 分刻度（`tools/tournament.py` 默认输出）**：
   $$\text{Score}_{1000}(i) = 1000 + 400 \times \log_{10}(p_i)$$

---

## 5. 双视角花销折算口径

所有 Token 统计均直接汇总自 OpenCode 原始事件流（`cache_read`、`input`、`cache_write`、`output`、`reasoning`），推理 token 按输出计价，汇率统一取 **`1 USD = 6.68 CNY`**（完整单价表见 `results/ep1/api_price_basis.json`）：

1. **官方 API 标价视角**：
   - 付费 API 通道取通道账单记录；订阅或免费预览通道（`hydrogen`、`terra`、`luna`、`ember11`）按 `models.dev`（2026-12-13）官方标价折算，便于横向公平对比算力成本。
   - 11 位选手合计 **$60.33 / ¥402.98**；帕累托前沿：`ember11 (¥1.08) → terra (¥6.83) → hydrogen (¥105.38)`。
2. **最高档订阅折算视角**：
   - 海外/国内官方最高档按 `codingplan.fyi`（2026-12-15 常规月费与满载月价值杠杆）折算；`dsflash_api`、`dspro_api`、`ergo10` 按 Command Code GOAT 杠杆折算；`ember11` 暂无主流订阅折算沿用 API 原价。
   - 该口径代表「月度订阅额度完全用满」下的理论边际成本，仅供参考；11 位折算合计 **¥73.63**；帕累托前沿：`luna (¥0.10) → terra (¥0.27) → hydrogen (¥2.20)`。

---

## 6. 复现说明与已知时间抖动

- **引擎确定性**：给定相同的地图种子、双方指令序列，`arena/engine.py` 全程采用整数运算且平局破除规则完全确定（见 `tests/test_rules.py` 与 `tests/test_strategy.py` 的确定性与镜像对称单元测试），跨平台（Windows / Linux / macOS）结果逐字节一致。
- **50 ms 实时超时抖动**：正式赛与复现测试均开启每回合 50 ms 真实墙钟时限（`arena/match.py`）。不同 CPU 主频、内存带宽或高并行 `workers` 数下，耗时接近 50 ms 的 bot（如 `luna` 平均 16.1 ms、偶发超时）可能在不同回合触发超时，从而导致个别对局回合数或胜负出现小幅波动；在单进程或低并发（`--workers 1` 或 `2`）下复现最稳定。
- **高光回放标注**：`docs/replays/manifest.json` 对 25 场精选高光录像均标注了 `exact_official_match` 与 `official_rounds` / `rounds`，确保数据完全透明。
