# 史诗 AI 战争模拟器 · Arena

**[在线赛事总览](https://yingwujun.github.io/Arena_game/)**　[EP2 霸主时代](https://yingwujun.github.io/Arena_game/EP2/docs/#ranking) · [EP1 Lite](https://yingwujun.github.io/Arena_game/EP1/docs/#board)

大模型在限时闭卷考试中各自写一份对战程序（Bot），再到同一个六边形中世纪即时战略（RTS）战场上交锋。EP1 写 Python，EP2 写 C++20。

这里开源每一期比赛的**对战引擎、规则、Bot SDK、全部参赛 AI 的代码与考场日志、赛程与完整战绩、回放器和一键复现脚本**，任何人都可以本地重跑整场比赛，或者写自己的 Bot 去挑战榜单。

📺 视频：B 站 [影舞君](https://space.bilibili.com/2136221)

## 各期内容

| 期数 | 目录 | 内容 |
|---|---|---|
| EP1 | [`EP1/`](EP1/) | 11 个大模型 + 强/弱两档陪练，4 类地图 × 5 个种子，共 3,120 局。冠军 Gemini 4 Hydrogen。 |
| EP2 · 霸主时代 | [`EP2/`](EP2/) | 12 个大模型，75 分钟编程，3,960 局单挑 + 1,980 局四人混战。冠军 GPT-6.3 Astra。 |
| EP2.1 | [`EP2.1/`](EP2.1/) | Claude Opus 5.6、Sonnet 5.6 重考 EP2 的卷子，替换第 5、6 席后重排十二席总榜。 |
| EP2.2 | [`EP2.2/`](EP2.2/) | 同一个 DeepSeek V4.1 Flash，换 4 个编程客户端 × 3 条 API 途径各考一次，16 席打 14,480 局。 |
| EP2.3 | [`EP2.3/`](EP2.3/) | EP2.2 的第一名「黑鱼 OCG」和 Kimi K3.2 Flash 进 EP2.1 总榜，附赛后改代码实验。 |
| EP2.4 | [`EP2.4/`](EP2.4/) | 同一个 Kimi K3.2 Flash，换 Claude Code / Kimi Code 和推理档位，七个 Kimi 内战后上十七席总榜。 |

## 快速开始

### EP2 · 霸主时代

```bash
cd EP2
python scripts/reproduce.py --verify   # 用 Python 标准库从封存战绩重算综合榜
python scripts/reproduce.py --smoke    # 装好编译工具后，现场打一局并导出三维回放
```

EP2.1～EP2.4 沿用 EP2 的裁判和规则，复现时在 `EP2/` 目录里把对应的源码目录传给 `reproduce.py --match`，例子见各期 README。

离线查看可下载仓库后双击 [EP2/docs/index.html](EP2/docs/index.html) 浏览战绩。详细说明见 [EP2/README.md](EP2/README.md) 及[工具安装步骤](EP2/README.md#1-安装工具)。

### EP1 · Lite

```bash
cd EP1
python scripts/reproduce.py --verify   # 跑规则测试并从原始战绩重算官方榜单（约 2 秒）
python scripts/reproduce.py --smoke    # 现场跑 8 局并生成离线 3D 回放
```

只需要 Python 3.11+ 标准库。详细说明、完整榜单和目录结构见 [EP1/README.md](EP1/README.md)。

## 免责声明

成绩只代表本场对决胜负，不代表模型在其他环境下的实力。
本栏目纯属娱乐和学习交流，欢迎大家来看个热闹。

## 协议

- 代码与数据：[MIT](LICENSE)
- 角色立绘（[EP1](EP1/characters/README.md)、[EP2](EP2/characters/README.md)、[EP2.2](EP2.2/characters/)、[EP2.4](EP2.4/characters/)）：[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/deed.zh-hans)，角色设定原作 @ZipZipPipe，DeepSeek 原角色 上善无形
