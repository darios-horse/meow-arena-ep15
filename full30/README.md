# 30 席离线复算

下载并解压整个仓库，在仓库根目录执行以下命令。需要 Python 3.9 或更新版本，只用标准库。

    python full30/verify.py
    python full30/verify.py --quick

第一条会核对 30 份源码摘要、全部名次、三项分数、CSV 和按地图重抽样 1,000 次的分数区间。第二条跳过重抽样。脚本只读取已有对局，不执行选手程序。若要运行某位选手，请使用[原版 Windows 裁判和沙箱](https://github.com/chen-006/meow-ai-arena/tree/81c4b2797e4e488c4e98c51453d847347effd25b/fight)，程序入口见 roster.json。

## 数据组成

- original 为上游 108,672 局，round1 为第一轮 29,760 局，round2a 和 round2b 分别为 20,736 与 15,024 局。仅追加对局，合并后重新拟合全榜。文件顺序沿用最终评分时的读取顺序，id 是合并后的行号。
- matches.jsonl.gz 每行一局，包含参赛 ID、地图、种子、模式、步数、座次、名次、击杀、状态和超时等计分与检查字段。mode 0 为单挑，1 为四人混战。选手 ID 区分大小写，dsH 是 OpenCode，dsh 是 Harness。
- 单挑按胜负计分。混战按名次给 3、2、1、0 分，并列均分，每击杀加 1 分，再做两两比较。两项分别拟合 Bradley–Terry 实力值并等权平均。地图重抽样只反映地图波动。每名补测选手单挑 6,960 局、混战 672 局。混战沿用上游 Neon 增量赛的对手和座位，新增席位之间只在单挑直接交锋。
- roster.json 存放选手 ID、署名、计时、相对路径、统一为 LF 后的 SHA-256 及抽签种子。原榜设备和时限见[原赛说明](https://github.com/chen-006/meow-ai-arena/blob/81c4b2797e4e488c4e98c51453d847347effd25b/fight/CONDITIONS.md)。

## 来源和许可

[上游固定版本](https://github.com/chen-006/meow-ai-arena/tree/81c4b2797e4e488c4e98c51453d847347effd25b/fight) © 2026 meow-ai-arena contributors。upstream 目录中的原榜 20 份选手源码、fight.hpp、评分模块，以及逐局数据和榜单中的上游材料保留[原 MIT 许可](upstream/LICENSE)，不受仓库根目录附加排除条款约束。其余有权授权的原创部分见[仓库许可](../LICENSE)。
