# 陪练基准（Sparring Baselines）

本目录包含 EP1 正式赛使用的两档固定基准陪练完整源码（不占 AI 名次，仅作为实力标尺与评分锚点）：

| 目录 | 正式赛代号 | 定位 | 0 分基准评分 | 传统 BT | 3,120 局战绩 | 策略特点 |
|---|---|---|---:|---:|---|---|
| `sparring/weak/bot.py` | `sparring_weak` | 弱档陪练（0 分锚点） | **0.0** | 328.3 | 29 / 0 / 451 | 固定兵营与双采集开局、按固定比例补兵；先抢近侧圣地，攒兵沿单路推进。 |
| `sparring/strong/bot.py` | `sparring_strong` | 强档陪练（实力标杆） | **793.4** | 1283.6 | 378 / 0 / 102 | 经济扩矿、看敌方兵种克制出兵、攒兵力优势（约 1.2×）再集结推进、零溢出精准集火、严控圣地并适时升二本立前线城堡与补弩炮；天罚临近且圣地落后时全军压上。 |

## 考场隔离与赛后开源说明

- **考场阶段（D72）**：90 分钟闭卷考试期间，参赛 AI **无法看到陪练源码**，只能通过隔离运行的 `tools/sparring_server.py`（`127.0.0.1:8765`）黑盒对测，防止模型直接读取或照抄陪练逻辑。
- **赛后开源**：EP1 结束后，两档陪练源码随本仓库完整公开，方便社区直接挑战强档陪练，并完整复现 13 方 × 3,120 局的 EP1 正式循环赛。

## 快速单挑强档陪练

```bash
# 用你自己的 bot（或仓库里任意 AI）挑战强档陪练并导出 3D 回放
python scripts/reproduce.py --match bots/vanguard sparring_strong --theme plain --seed 806846 --html

# 一键与强弱双档陪练打满 4 类地图换边对测（生成离线 3D Arena.html）
python scripts/reproduce.py --smoke --bots bots/vanguard sparring_strong sparring_weak --seeds 806846
```
