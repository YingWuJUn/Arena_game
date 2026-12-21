# 霸主时代 · 综合榜与价格前沿

## 分数
仅十二席正赛。强档陪练只定单挑零分，氢基米是挑战赛嘉宾。单挑用未取整的 Bradley–Terry 积分，混战用个人夺冠数除以 660。对每项分别计算 (1 − (最高值 − 本人值) ÷ (最高值 − 最低值)) × 100，取两项的平均数后再四舍五入。单挑整体平移到强档零分不会改变百分制结果。

## 正赛全场费用

按每位选手正式开考至交卷的消耗计算，参考 EP1 采用固定汇率 1 美元折 6.68 元。交卷后的单挑、混战和强档加测均在本机运行封卷程序，未重复计入模型推理费。作废的考试、制片和审片全部排除。

- **API 等价费用**按各席的普通输入、缓存读取、缓存写入及含推理的输出分别计价，再将四项相加。采用同一型号的常规文本短上下文价，适用时按五分钟缓存写入计费。无逐次上下文长度时不另估长输入附加费。计量缺口采用考场回执、平台统计或同类请求比例补算。数值为整场估算，未计工具、存储及税费。
- **订阅折算费用**沿用 EP1 的月价值倍率法。以全场 API 等价费用（元，保留到分）除以各家官方最高档的常规月付倍率。DeepSeek 固定使用 Command Code GOAT 的 V4.1 Flash Fast 额度。假设月度额度全部用完。仅作估算，月费与估算月价值分列在下方的来源表中。
- 神秘模型缺少稳定公开报价，仍列入总榜。空白表示缺价，不参与价格比较。选用的套餐用于统一比较，不表示比赛时使用了该套餐。

## 如何读成本图

横轴是每位选手的全场费用，越靠左越省，纵轴是综合分，越靠上分数越高。若不存在另一席花费更少或相同且分数更高，或同分时开销更低，该席位就位于帕累托前沿。API 图按未取整费用计算，订阅图按 EP1 折算至分的费用计算，两图均使用未取整的成绩。

## 价格快照 · 2026 年 12 月 21 日（东京）
- [OpenAI 标准价](https://developers.openai.com/api/docs/pricing) · [Codex 参考额度](https://codingplan.fyi/platforms/codex/)
- [Anthropic 标准价](https://platform.claude.com/docs/en/about-claude/pricing) · [Claude 参考额度](https://codingplan.fyi/platforms/claude/)
- [Google AI Studio 标准价](https://aistudio.google.com/docs/pricing) · [Google AI 参考额度](https://codingplan.fyi/platforms/google-ai/)
- [各家套餐的月价值倍率](https://codingplan.fyi/pricing/) · [Command Code GOAT 的 Flash Fast 费率与额度](https://commandcode.ai/docs/plans/goat) · [Kimi API 价目](https://opencode.ai/zh/docs/console/models)

## 流派统计
按 3960 局正式单挑提取双方的首个单位、已建成采集场、第一座城堡和研究项目等。帝国双城开场已有部队，单独统计。其他五图每人 550 局。首城距离按六角格最短距离计算，首次事件的回合及距离取发生该事件的对局中位数。分类为节目解读，不能证明换一个决策必然改变胜负。

## 各席订阅折算依据

本期沿用 EP1 的计算方法，按 2026 年 12 月 21 日各型号的常规月付倍率重算。先把每位选手全场的 API 等价费用折成人民币，保留到分，再除以月价值倍率，结果保留到分。以下均假设整月额度用满，实际购买仍需支付整份月费。

普通席位取 [Coding Plan 的订阅价格表](https://codingplan.fyi/pricing/) 对应服务商最高档的倍率。月价值是按参考用量估算的 API 等价金额。表中直接采用网站公布的倍率，避免从已取整的月价值反推。套餐之间的共享额度不能叠加。

DeepSeek 按 [Command Code GOAT](https://commandcode.ai/docs/plans/goat)。V4.1 Flash Fast 的额度为 45 美元，月费为 10 美元，45 ÷ 10 = 4.50。按本场 5.93 元除以 4.50，得到 1.32 元。

| 选手 | 最高档或指定套餐 | 全场 API（元） | 倍率 | 订阅折合（元） |
|:--|:--|--:|--:|--:|
| Astra | [Codex Pro $500](https://codingplan.fyi/pricing/) | 74.07 | 63.78× | **1.16** |
| Sol | [Codex Pro $500](https://codingplan.fyi/pricing/) | 19.00 | 31.89× | **0.60** |
| 碳基米 | [Google Antigravity Ultra 20×](https://codingplan.fyi/pricing/) | 23.16 | 12.22× | **1.90** |
| Mythos | [Claude Ultra](https://codingplan.fyi/pricing/) | 190.50 | 28.99× | **6.57** |
| 氦基米 | [Google Antigravity Ultra 20×](https://codingplan.fyi/pricing/) | 44.41 | 36.65× | **1.21** |
| 基米氖 | [Google Antigravity Ultra 20×](https://codingplan.fyi/pricing/) | 80.56 | 36.65× | **2.20** |
| Opus | [Claude Ultra](https://codingplan.fyi/pricing/) | 73.64 | 56.01× | **1.31** |
| Sonnet | [Claude Ultra](https://codingplan.fyi/pricing/) | 51.92 | 41.08× | **1.26** |
| Terra | [Codex Pro $500](https://codingplan.fyi/pricing/) | 12.14 | 31.89× | **0.38** |
| DeepSeek | [Command Code GOAT](https://commandcode.ai/docs/plans/goat) | 5.93 | 4.50× | **1.32** |
| Kimi | [Kimi Ultra](https://codingplan.fyi/pricing/) | 58.12 | 4.75× | **12.24** |
| 神秘模型 | — | — | — | — |

### 型号和额度

Mythos 5.2 与 [Fable 5.2 规格和定价相同](https://platform.claude.com/docs/en/models/mythos-5-2/overview)。[Claude 套餐倍率](https://codingplan.fyi/platforms/claude/)已按两者共享的半数周额度分摊月费，直接采用 28.99 倍。

氦基米与氢基米在 [Google Antigravity](https://codingplan.fyi/platforms/google-ai/) 的额度消耗权重相同，[三项标准 API 费率](https://aistudio.google.com/docs/pricing)也相同。因此按氢基米同档倍率 36.65 倍推算。基米氖和氦基米实考使用 Ultra 5×，碳基米实考使用 Vertex AI，折算均统一采用 Ultra 20×。

Kimi 的实考记录来自 OpenCode Go，按 EP1 规则改用 Kimi Ultra 的最高档倍率。神秘模型没有可比的固定报价，横线表示缺价。

[逐席计算](全场订阅折算来源.csv) · [各档倍率与月价值](订阅候选通道.csv) · [综合排名与两类费用](../leaderboard.csv)
