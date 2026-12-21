# EP2 陪练

[弱档](weak/bot.cpp) 与 [强档](strong/bot.cpp) 是比赛时的两档固定对手。考场练习只能通过裁判发起，选手看到赛果和反馈。混战练习由选手、两名强档和一名弱档各自为战。

从 EP2 目录运行下列命令可挑战陪练。

```bash
python scripts/reproduce.py --match starter weak --html
python scripts/reproduce.py --match astra strong strong weak --html
```

强档还参加了单独的 [1,600 局加测](../results/ep2/controls/strong/README.md)。其中 720 局单挑供计算零点使用。两档陪练均不占正赛席位。
