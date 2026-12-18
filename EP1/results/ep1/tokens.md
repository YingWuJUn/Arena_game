# EP1 11 位正式选手 Token 消耗与双视角费用表

> 汇率：`1 USD = 6.68 CNY`。API 费用按各厂商官方标价折算（`api_price_basis.json`，推理 token 按输出计价）；订阅折算按 `codingplan.fyi`（2026-12-15 最高档常规月费）与 Command Code GOAT 杠杆折算，假设月度额度充分利用，仅供参考。

| 名次 | 选手 | 模型#档位 | 缓存命中 | 未命中+写缓存 | 输出 | 推理 | 命中率 | API 费用 (¥ / $) | 订阅折算 (¥) | 订阅方案 | 用时 (分) | 本地测试 |
|---:|---|---|---:|---:|---:|---:|---:|---:|---:|---|---:|---:|
| 1 | Gemini 4 Hydrogen (`hydrogen`) | `google-ai-plan/gemini-4-hydrogen#xhigh` | 99,029,974 | 2,365,792 | 416,460 | 223,499 | 97.7% | ¥105.38 ($15.78) | ¥2.20 | Google Antigravity Ultra 20× | 75.4 | 46 |
| 2 | GPT-6.1 Terra (`terra`) | `openai/gpt-6.1-terra#xhigh` | 12,941,824 | 142,494 | 22,660 | 23,950 | 98.9% | ¥6.83 ($1.02) | ¥0.27 | Codex Pro $500 | 87.7 | 485 |
| 3 | Muse Ember 1.1 (`ember11`) | `commandcode/meta/muse-ember-1.1:free#max` | 36,342,072 | 406,441 | 67,837 | 103,258 | 98.9% | ¥1.08 ($0.16) | ¥1.08 | API 原价（暂无折算） | 78.6 | 80 |
| 4 | Claude Sonnet 5.5 (`sonnet55`) | `anthropic/claude-sonnet-5-5#max` | 90,150,309 | 710,828 | 110,526 | 217,111 | 99.2% | ¥93.98 ($14.07) | ¥2.57 | Claude Ultra | 76.1 | 98 |
| 5 | DeepSeek V4.1 Flash (1214) (`dsflash_api`) | `deepseek/deepseek-flash#max` | 148,796,288 | 467,156 | 101,511 | 301,682 | 99.7% | ¥5.07 ($0.76) | ¥0.51 | Command Code GOAT | 76.6 | 119 |
| 6 | Ergo 1.0 (`ergo10`) | `orcarouter/amazon/ergo-1.0#max` | 106,855,040 | 4,728,287 | 209,361 | 0 | 95.8% | ¥57.19 ($8.56) | ¥28.59 | Command Code GOAT | 75.8 | 160 |
| 7 | GPT-6 Luna (`luna`) | `openai/gpt-6-luna#max` | 33,523,712 | 391,502 | 45,914 | 103,421 | 98.8% | ¥3.00 ($0.45) | ¥0.10 | Codex Pro $500 | 75.4 | 56 |
| 8 | Claude Haiku 5.5 (`haiku55`) | `anthropic/claude-haiku-5-5#max` | 33,783,674 | 1,508,548 | 58,376 | 181,067 | 95.7% | ¥20.44 ($3.06) | ¥0.62 | Claude Ultra | 75.9 | 19 |
| 9 | MiniMax M4 (`minimaxm4`) | `orcarouter/minimax/minimax-m4#max` | 32,846,468 | 453,082 | 51,597 | 139,467 | 98.6% | ¥17.35 ($2.60) | ¥7.29 | MiniMax M Plan Scale | 90.0 | 60 |
| 10 | DeepSeek V4 Pro (`dspro_api`) | `deepseek/deepseek-v4-pro#max` | 270,476,160 | 452,752 | 131,172 | 216,015 | 99.8% | ¥46.34 ($6.94) | ¥23.17 | Command Code GOAT | 75.3 | 183 |
| 11 | Qwen4 Max (`qwen4max`) | `orcarouter/qwen/qwen4-max#xhigh` | 69,675,264 | 412,431 | 71,038 | 171,471 | 99.4% | ¥46.33 ($6.94) | ¥7.23 | 阿里·百炼 Token Plan Pro | 77.0 | 82 |
| **合计** | **11 位 AI** | — | **934,420,785** | **12,039,313** | **1,286,452** | **1,680,941** | — | **¥402.98 ($60.33)** | **¥73.63** | — | — | **1388** |
