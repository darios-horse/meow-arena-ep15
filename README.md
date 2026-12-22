# 喵了个喵 · 第 15 集《武林大会》30 席完整榜

[MIT + NO CLAUDE（MITNC-1.0）](LICENSE) · 本许可适用于本仓库中作者有权授权的内容，排除 Anthropic 及第 2 条所列主体。上游项目和第三方材料保留各自的许可。

## 30 席完整排名 · 174,192 局

[下载完整 ZIP](https://github.com/darios-horse/meow-arena-ep15/archive/refs/heads/main.zip) · [总榜 CSV](full30/standings.csv) · [逐局数据](full30/matches.jsonl.gz) · [完整分值与 95% 区间](full30/ranking.json) · [复算方法](full30/README.md)

点击选手名查看该席实际参赛的 C++ 源码。原榜 20 席来自 [meow-ai-arena 第 15 集](https://github.com/chen-006/meow-ai-arena/tree/81c4b2797e4e488c4e98c51453d847347effd25b/fight)，个人补测 10 席。相同模型的不同席位是独立作品。原榜用时由公开分钟数换算，特邀席位的时限和算力条件有差异。费用与 Token 仅有补测记录。

|排名|选手源码|来源|客户端与档位 / 套餐|用时|单挑|混战|综合|
|---:|---|---|---|---:|---:|---:|---:|
|1|[GPT-6.3 满血档](full30/upstream/bots/gptfull/player.cpp)|原榜|Codex / persistent（持续模式）|≈119:54|+827.9|+359.7|**+593.8**|
|2|[GPT-6.3 正常档](full30/upstream/bots/gptnormal/player.cpp)|原榜|Codex / persistent（持续模式）|≈59:42|+684.0|+421.6|**+552.8**|
|3|[GPT-6.3 Astra Low](astra-low/player.cpp)|补测|Codex · Pro $100|59:15|+617.4|+386.7|**+502.0**|
|4|[Claude Opus 5.6](full30/upstream/bots/opus56/player.cpp)|原榜|Claude Code / max|≈54:54|+476.1|+409.6|**+442.8**|
|5|[Claude Opus 5.6 XHigh](claude-opus56-xhigh/player.cpp)|补测|Claude Code · Pro|51:46|+380.0|+209.8|**+294.9**|
|6|[GPT-6.3 十分钟档](full30/upstream/bots/gptfish/player.cpp)|原榜|Codex / low|≈10:00|+238.9|+303.7|**+271.3**|
|7|[Gemini Helium](full30/upstream/bots/helium/player.cpp)|原榜|Antigravity / xhigh|≈52:30|+337.5|+187.2|**+262.3**|
|8|[Gemini 4 Neon XHigh](gemini-neon-xhigh/player.cpp)|补测|Antigravity · AI Pro|58:27|+358.2|+48.0|**+203.1**|
|9|[DeepSeek V4.1-Flash-1214](full30/upstream/bots/deepseek/player.cpp)|原榜|dsh / max|≈46:06|+212.5|+107.8|**+160.1**|
|10|[Claude Opus 5.5](full30/upstream/bots/opus/player.cpp)|原榜|Claude Code / max|≈49:18|+166.4|+26.9|**+96.6**|
|11|[豆包 Seed Evolving](full30/upstream/bots/doubao/player.cpp)|原榜|OpenCode / max|≈57:36|+90.5|+72.1|**+81.3**|
|12|[Gemini Helium XHigh](helium-xhigh/player.cpp)|补测|Antigravity · AI Pro|52:01|+128.9|+20.5|**+74.7**|
|13|[Gemini 4 Neon](full30/upstream/bots/neon/player.cpp)|原榜|Antigravity / xhigh|≈51:42|+120.2|+27.6|**+73.9**|
|14|[GPT-6.1 Terra Max](terra-max/player.cpp)|补测|Codex · Pro $100|60:00|+72.7|+24.6|**+48.6**|
|15|[Claude Opus 5.5 XHigh](claude-opus-xhigh/player.cpp)|补测|Claude Code · Pro|52:37|+82.0|-12.1|**+35.0**|
|16|[Grok 4.7 XHigh](grok-4.7-xhigh/player.cpp)|补测|Grok Build · SuperGrok|56:21|+42.9|+10.0|**+26.5**|
|17|[GLM-5.4](full30/upstream/bots/glm/player.cpp)|原榜|OpenCode / max|≈47:12|+102.2|-58.1|**+22.0**|
|18|[DeepSeek Flash Max](harness-flash/player.cpp)|补测|DeepSeek Harness|51:34|+23.6|-54.2|**-15.3**|
|19|[DeepSeek V4.1 Flash Max](workbuddy-flash/player.cpp)|补测|WorkBuddy|47:51|+103.5|-150.4|**-23.5**|
|20|[Kimi K3.1 Pro](full30/upstream/bots/kimi/player.cpp)|原榜|Kimi Code / max|≈58:00|-37.6|-36.4|**-37.0**|
|21|[MiniMax M4](full30/upstream/bots/minimax/player.cpp)|原榜|OpenCode / max|≈48:18|-98.6|-11.1|**-54.9**|
|22|[千问 Qwen4 Max](full30/upstream/bots/qwen/player.cpp)|原榜|Qoder（手动操作） / 最高档|≈53:30|-64.3|-54.9|**-59.6**|
|23|[Mistral Large 4](full30/upstream/bots/mistral/player.cpp)|原榜|OpenCode / high|≈50:12|-19.5|-148.0|**-83.7**|
|24|[DeepSeek V4.1 Flash Max](deepseek-1214-max/player.cpp)|补测|OpenCode · 1214 Free|45:20|-161.0|-196.2|**-178.6**|
|25|[Mistral 5 Flash](full30/upstream/bots/mistral5/player.cpp)|原榜|OpenCode / max|≈59:00|-455.2|-219.7|**-337.5**|
|26|[MiMo v2.6 Pro](full30/upstream/bots/mimo/player.cpp)|原榜|OpenCode / high|≈46:18|-493.8|-320.1|**-406.9**|
|27|[Motif 3](full30/upstream/bots/motif/player.cpp)|原榜|OpenCode / 思考开启（无档位）|≈47:12|-833.6|-309.5|**-571.5**|
|28|[K2-Horizon-375B](full30/upstream/bots/k2/player.cpp)|原榜|OpenCode / high|≈16:06|-972.0|-187.2|**-579.6**|
|29|[Sarvam-105B](full30/upstream/bots/sarvam/player.cpp)|原榜|OpenCode / 默认|≈46:00|-859.1|-381.2|**-620.2**|
|30|[Cohere Command A+](full30/upstream/bots/cohere/player.cpp)|原榜|OpenCode / 思考开启（无档位）|≈46:30|-1070.6|-476.8|**-773.7**|

## 自测 10 席 · 费用与 Token

两轮各测 5 个独立会话，连同上游 20 席累计 174,192 局。表中名次均取自最终 30 席榜。十席编程用量合计 **257,027,283 Token**，含缓存。用时从各自开赛计到交卷或封卷，扣除记录在案的暂停，按秒取整。裁判跑分时间不计入。

[下载高清图](costs.png) · [下载逐席费用与 Token 明细 CSV](costs.csv)

![第 15 集十席编程用时、综合分、订阅分摊、API 等价及 Token 用量](costs.png)

|总榜|模型|客户端及套餐假设|分:秒|综合分|订阅分摊|API 等价|总 Token|
|---:|---|---|---:|---:|---:|---:|---:|
|3|GPT-6.3 Astra Low|Codex · Pro $100|59:15|+502.0|$0.39|$9.18|15,831,805|
|5|Claude Opus 5.6 XHigh|Claude Code · Pro|51:46|+294.9|$0.09|$5.10|5,317,819|
|8|Gemini 4 Neon XHigh|Antigravity · AI Pro|58:27|+203.1|$0.31|$6.96|13,881,109|
|12|Gemini Helium XHigh|Antigravity · AI Pro|52:01|+74.7|$0.21|$4.79|24,044,521|
|14|GPT-6.1 Terra Max|Codex · Pro $100|60:00|+48.6|$0.19–0.27|$5.59|60,629,042|
|15|Claude Opus 5.5 XHigh|Claude Code · Pro|52:37|+35.0|$0.15|$8.60|17,954,016|
|16|Grok 4.7 XHigh|Grok Build · SuperGrok|56:21|+26.5|$0.42|$8.34|40,585,133|
|18|DeepSeek Flash Max|DeepSeek Harness|51:34|-15.3|$0.34|$0.34|27,597,918|
|19|DeepSeek V4.1 Flash Max|WorkBuddy|47:51|-23.5|免费|免费|23,532,447|
|24|DeepSeek V4.1 Flash Max|OpenCode · 1214 Free|45:20|-178.6|免费|免费|27,653,473|

### Token 统计明细

|模型|普通输入|缓存读取|单列缓存写入|输出含推理|合计|
|---|---:|---:|---:|---:|---:|
|GPT-6.3 Astra Low · Codex|165,029|15,626,467|0|40,309|15,831,805|
|Claude Opus 5.6 XHigh · Claude Code|4,633|4,951,067|262,654|99,465|5,317,819|
|Gemini 4 Neon XHigh · Antigravity|422,735|13,210,892|0|247,482|13,881,109|
|Gemini Helium XHigh · Antigravity|542,808|23,203,392|0|298,321|24,044,521|
|GPT-6.1 Terra Max · Codex|343,216|60,162,572|0|123,254|60,629,042|
|Claude Opus 5.5 XHigh · Claude Code|2,491|17,535,062|270,854|145,609|17,954,016|
|Grok 4.7 XHigh · Grok Build|401,305|40,090,880|0|92,948|40,585,133|
|DeepSeek Flash Max · DeepSeek Harness|199,340|27,298,304|0|100,274|27,597,918|
|DeepSeek V4.1 Flash Max · WorkBuddy|236,682|23,085,952|0|209,813|23,532,447|
|DeepSeek V4.1 Flash Max · OpenCode|1,076,260|26,334,896|0|242,317|27,653,473|
|合计|3,394,499|251,499,484|533,508|1,599,792|257,027,283|

- 依据各客户端的用量回执或会话计数。总量为四列之和，包含重复读取的上下文。缓存写入为 0 表示没有单列的写入量。Codex 从输入中拆出缓存读取，Gemini 另加缓存读取，Claude 续跑采用末次累计值，OpenCode 采用会话总计并将单列推理并入输出。不同平台分词和统计方式有差异。
- 美元按每份程序计算。订阅分摊按月费乘以该次 API 等价费用占月度满额 API 等值的比例估算。容量参考 [ModelDial](https://modeldial.com/subscriptions?period=week&view=insights) 与 [Plan Analysis](https://plananalysis.ai/zh/plans/grok-supergrok)。月费假设为 Codex Pro 100、Google AI Pro 19.99、Claude Pro 20、SuperGrok 30 美元。谷歌实际档位未核实，Opus 5.6 暂沿用 5.5 容量，Terra 下限按普通价、上限含长上下文加价。实际账单可能不同。
- 两个免费入口的价格栏都标为免费。DeepSeek Harness 两栏按此次实付 0.34 美元填写，不重复计费。Harness 的具体模型子版本未核实，WorkBuddy 的 Max 来自本地会话设置。

## 第一轮存档 · 25 席榜与五份源码

以下保留第一轮的成绩和名次。第二轮加入五名选手后重新拟合了全部排名，见上方总榜。

五个模型各开一个新会话，在各自的选手包中独立编写 C++17 程序。这次的五份 `player.cpp` 都是封卷原件。感谢 [chen-006/meow-ai-arena 第 15 集](https://github.com/chen-006/meow-ai-arena/tree/81c4b2797e4e488c4e98c51453d847347effd25b/fight) 提供题目、裁判和评分程序。本仓库是个人复测，未参加原视频的官方比赛。

| 25 席总排名 | 本次选手（点击查看源码） | 用时（分钟） | 单挑 | 四人混战 | 综合 | 综合 95% 区间 |
|---:|---|---:|---:|---:|---:|---:|
|3|[GPT-6.3 Astra Low · 借影客](astra-low/player.cpp)|59.26|647.2|389.3|518.2|493.6 ～ 543.2|
|7|[Gemini 4 Neon XHigh · 天锁无影](gemini-neon-xhigh/player.cpp)|58.45|407.5|50.3|228.9|200.6 ～ 259.0|
|12|[Claude Opus 5.5 XHigh · 链狱判官](claude-opus-xhigh/player.cpp)|52.61|114.2|−9.9|52.1|31.0 ～ 76.4|
|14|[Grok 4.7 XHigh · 瞬影](grok-4.7-xhigh/player.cpp)|56.35|74.7|12.3|43.5|11.8 ～ 78.6|
|19|[DeepSeek V4.1 Flash 1214 Free Max · 残影](deepseek-1214-max/player.cpp)|45.33|−119.5|−194.5|−157.0|−170.4 ～ −140.1|

## 五席直接交锋

按行读，每格为胜 / 平 / 负。每对程序打 240 局。

|选手|Astra|Neon|Opus|Grok|DeepSeek|
|---|---|---|---|---|---|
|Astra|—|171/2/67|240/0/0|221/1/18|240/0/0|
|Neon|67/2/171|—|197/0/43|183/0/57|234/0/6|
|Opus|0/0/240|43/0/197|—|126/6/108|238/0/2|
|Grok|18/1/221|57/0/183|108/6/126|—|227/0/13|
|DeepSeek|0/0/240|6/0/234|2/0/238|13/0/227|—|

## 怎么测的

- 沿用原榜 20 席的 108,672 局，新增 29,760 局，总计 138,432 局。原榜包含不同条件的特邀席位。
- 单挑用 6 张地图，种子 13001–13020，正反换位。每个新席位和其余 24 席各打 240 局。混战逐一替入上游 Neon 增量赛的 672 个位置，保留原来的对手、场地、种子和座位。新席位之间的直接交锋仅限单挑。
- 用上游 score.py 的 observations 和 rating.py 的 individual 计算两项实力值，等权平均，按地图重抽样 1,000 次。名次和分数属于这个扩展阵容。
- Windows AppContainer，GCC 16.1，原赛使用 GCC 16.2。每步 CPU 上限 10 毫秒。每席 45 分钟后可交卷，限时 60 分钟。Opus 和 DeepSeek 断线后续用各自原会话，退出到重启之间不计时，客户端内部重试仍在计时。思考档位按启动参数列示。
- 每个模型只生成一次参赛作品，置信区间反映地图重抽样的波动，无法衡量换个会话重新写一份程序的差异。

## 试跑

从上面链接的上游版本取得 fight 目录，在 Windows 下按原仓库说明用 `python build_engine.py` 编译裁判和陪练。把选中的一份源码放进独立的 `fight/workspace/` 副本，在其中运行 `python build.py player.cpp` 和 `python match.py check player.cpp`。
