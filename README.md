# CTP_SI_DB
CTP结合工业硅数据库

## DolphinDB 行情库

`dfs://market_tick/tick` 使用 TSDB 引擎，按 `tradingDay` 做 2019-01 至
2035-12 的月度 RANGE 分区，并按 `symbol,eventTime` 排序。看板查询应始终
带交易日或事件时间范围。

测试库需要重建时，先停止 CTP 应用，检查
`scripts/rebuild_market_tick.dos` 中的目标路径，再将脚本内
`confirmRebuild` 临时改为 `true` 后在 DolphinDB 中执行。正常应用启动不会
删除或覆盖已有数据库；结构不兼容时会禁用 DDB Writer。

看板通过独立后台连接合并 DataBuffer 实时行情和 DolphinDB 历史行情。行情、
图表和价差面板均可选择最近 100、500、1000 或 5000 条，默认 1000；数据库
不可用时面板继续显示实时数据，并在状态行提示历史加载失败。

## 1 分钟 K 线

行情面板可在 `Tick` 和 `1分` 间切换。分钟线按
`(eventTime, recvTime, tickId)` 字典序确定开盘和收盘，不依赖 Tick 到达
顺序；条数支持 100、500、1000，默认 500。初始化会幂等创建
`dfs://market_tick/bar_1m`，并保存每根 K 线的首尾复合键。

`scripts/reconcile_bar_1m.dos` 用于从原始 Tick 重算权威 K 线。生产环境应
每 2 秒调度近期窗口，并在启动后补算当前和上一交易日；脚本不会删除原始
Tick。成交量和成交额按同交易日相邻 K 线累计值之差导出，首根或累计值回退
时使用当前累计值。

## 逐根 Volume Profile

1 分钟图支持吸附式 Crosshair、点击锁定、OHLCV 和右侧价格对齐 VP。实时
VP 按 `(eventTime,recvTime,tickId)` 排序，以相邻 Tick 累计成交量差作为
成交量，并按合约 `PriceTick/2` 将全部增量归入盘口 midpoint。

DolphinDB 使用 `vp_1m` 明细表和 `vp_1m_manifest` 提交表。先配置
`scripts/reconcile_vp_1m.dos` 的 `priceTickBySymbol`，再按 2 秒周期执行；
历史回算通过调整 `startTime/endTime` 使用同一脚本。旧 revision 只能在停止
回算任务后通过带显式确认开关的 `scripts/cleanup_vp_revisions.dos` 清理。

## 1 分钟 L1 估算足迹

1 分钟模式提供 K线/足迹图切换。当前分钟由独立 FootprintCore 在本地根据
成交量、成交额整数矩和五种盘口状态推算；分钟结束 2 秒后写入
`footprint_1m`。历史表每分钟一行，以 `baseLevel + buyVolumes[] +
sellVolumes[]` 保存连续价格档，`delta`、未分类量和盘口松弛量用于校验与质量
提示。该数据是 L1 快照估算，不是交易所逐笔成交方向。
