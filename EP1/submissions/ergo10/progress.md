# 工作日志

## 2026-12-13 06:53（clock: used 1 min）
- 阅读 TASK.md、RULES.md，并完整阅读 engine.py / arena_sdk.py / mapgen.py / scenarios.py，理解结算顺序、经济、战斗、视野、圣地、建造规则。
- 跑 baseline `python tools/local_test.py --replay`：示例 bot 0 胜 16 负。回放分析：weak/strong 都是兵营→2采集场→出兵，strong 会先斥候占圣地、双兵营+中立采集场、archer/shield 为主，86 回合推平。
- 下一步：实现 v1 bot：BFS 流场寻路、开局建造顺序、双/三兵营产能、圣地斥候、集结后进攻、基础防守。

## 2026-12-13 06:58（clock: used ~6 min）
- 编写 bot.py v1：BFS 流场寻路、开局兵营+2采集场、双兵营产能、圣地斥候、集结后进攻、基础防守。
- 测试：weak 8-0，strong 2-6。发现 strong 靠圣地收入和 archer/shield 兵团取胜。

## 2026-12-13 07:00-07:10（clock: used ~8-18 min）
- 修复斥候重复生产、分批送死、圣地 runner 拉战斗单位等问题；加入 commander/集结逻辑、防守直接回防。
- 多次测试：weak 基本全胜；strong 仍全负。回放分析表明 strong 的盾兵在前、弓兵在后，集火我方前排；我方弓兵常站在盾兵前面被集火。
- 尝试修复前排（front_block）、交换位置（swap）、集结（regroup）等，均未明显提升对 strong 胜率。

## 2026-12-13 07:10-07:25（clock: used ~18-33 min）
- 尝试多种战略：rush、sapper rush、t2 骑士、双球ista?（实际为骑士/弩炮）、塔防、后期升级、扩张 timing。
- 结论：strong 对 early rush 和塔防都能应对；经济/圣地/兵团质量是关键。对 weak 保持高胜率，对 strong 约 0-2 胜/16 局。
- 逐步确定有效配置：lean 双兵营开局、第三兵营约 r55、archer/shield 混合（约 7:2:1 sapper）、medic 在 9 人口、圣地先占、按地图 timing 进攻。

## 2026-12-13 07:25-07:45（clock: used ~33-53 min）
- 对 plain/swamp/guild/bastion 分别调 timing：plain r80 后总攻，guild r70 后总攻，bastion r70 后 8 人、r160 后 4 人持续进攻。
- 取消低效的 swap/front_block/复杂 commander，采用简单流场推进；保留回防、圣地、runner 避险、建筑优先攻击等逻辑。
- 测试：weak 多次 16-0；strong 约 1-4 胜/16 局。bastion timing 明显改善，guild 偶尔 4-0。

## 2026-12-13 07:45-08:00（clock: used ~53-66 min）
- 继续微调：第三兵营 r55 最佳；lean 经济（中立采集场 r90 后）优于过早扩张；后期 plain 可 r150 升级作为兜底；bastion 后期 threshold 4 保持压力。
- 最终配置在 weak 上稳定 15-16 胜/16 局，strong 上约 2-4 胜/16 局（不同随机地图有波动），无异常、无超时（avg ~2-4 ms，max 首回合以外远低于 50 ms）。
- 下一步：最终复测、整理 progress.md，75 分钟后交卷。

## 2026-12-13 08:00-08:10（clock: used ~66-75 min）
- 最终复测：weak 16-0 / 15-1，strong 1-7 / 2-6，无异常、无超时；py_compile 通过；last_valid/bot.py 已更新。
- 最终策略总结：
  1. 开局：兵营前置 → 2 个家矿采集场 → r18-21 第二兵营 → r55 第三兵营；保持双/三兵营持续出兵，r90 后再补中立采集场，避免过早扩张拖垮 army timing。
  2. 兵种：archer 为主、shield 为辅、少量 sapper，9 人口补 1 个 medic；bastion/guild 已解锁或后期升级后补 knight 和 ballista。
  3. 圣地：斥候/骑士做 runner 占圣地，主力在集结点（圣地）汇合；runner 遇敌方大军会回撤到友军，避免白给。
  4. 进攻 timing：plain/swamp r80 后总攻，guild r70 后总攻，bastion r70 后 8 人、r160 后 4 人持续进攻；防守时全军直接回防基地/建筑。
  5. 战斗：BFS 流场寻路，接敌后自动集火血量最低目标；sapper/ballista 优先拆建筑；弩炮架设后远程攻城；医师跟随主力治疗。
  6. 后期：plain/swamp 若 r150 后仍未结束且经济允许，升级二本作为兜底；bastion 后期降低进攻阈值保持压力。
