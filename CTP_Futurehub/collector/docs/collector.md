# 期货快照采集器

实时订单流与分钟批表见 [订单流说明](orderflow.md)。

在 UbuntuDev 的 CTP_Futurehub/collector 目录运行。程序只链接 CTP 行情 API。正式数据源为 config/account.local.txt 中的 MarketFront，独立订阅清单为 config/futures.csv，每行按合约代码、交易所填写。当前订阅 TL2703 和 TL2706。8904 的 Gateway 读取同一份 futures.csv。

## 常用命令

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target futures_collector -j3
./run_futures.sh --check-config
./run_futures.sh --deploy
./start_market_data.sh
```

默认命令仅检查本地配置。部署命令校验既有 DFS 表，并按顺序执行 ddl/00 至 04 创建持久化流表和订阅，不登录 CTP。启动脚本以前台方式登录行情柜台，Ctrl+C 或 SIGTERM 会停止行情并处理尾批。锁位于 wal/collector.lock。DDB 连接在有待投递记录时建立，重连时重新验证流表和订阅。故障停机后可在采集器关闭时执行 `./run_futures.sh --replay`，仅投递已有 WAL。

## 数据约定

- 原始快照经过身份、日期和时刻检查后进入存储队列。仅补全配置可确认的交易所及中金所缺失的 ActionDay。其他无法确认的日期进入 wal/quarantine。交易日范围从 2019 年初至 2036 年初之前。
- 有效的单边和五档不完整快照仍然入库。浮点极值、NaN 和无穷写为空，零挂单量保留。交易日、自然日为 DATE，时分秒为 SECOND，毫秒为 INT。
- 48 列映射见 include/snapshot/Fields.def。keepDuplicates=LAST 由既有表负责，排序键为 TradingDay、ExchangeID、InstrumentID、ActionDay、UpdateMillisec、UpdateTime。回放需显式按 ActionDay、UpdateTime、UpdateMillisec 排序。
- 浏览器从 Gateway 获取历史和实时数据，见 gateway/README.md。
- 本机运行目录 wal/snapshots 保存按编号轮换的 256 MiB 文件，记录为当前 Linux C++ ABI 和 CTP SDK 下的版本化二进制快照。升级结构体或更换 SDK 前先处理积压。CRC 不匹配时保留原段和 .bad 副本并停止投递，检查 checkpoint 后人工修复，不要直接跳过。
- 存储队列默认 131072，500 条或 50 毫秒写 WAL，fdatasync 后可重放。内存队列尚未同步期间的进程崩溃可能丢数据。队列溢出或 WAL 写失败会报错退出。数据库不可用会保留 WAL，按退避策略重连。
- DFS 订阅处理无错误、持久化订阅偏移和流表落盘偏移均覆盖目标批次后才推进本地检查点。已确认且关闭的分段才会清理。该机制提供重试和重放，无法保证每条只投递一次。
- 流表保留 1440 分钟。维护时取消订阅应保留 offset。缺少检查点时从磁盘最早可用位置开始。若检查点落后于保留范围，程序拒绝继续，需要先查验缺口并从备份恢复。
- 本轮不设置后台自启，不增加监控服务。ddl/05_reconcile_snapshot.dos 为可选的只读查询，执行前设置 queryDay。

## 回归验证

`ctest --test-dir build -E integration --output-on-failure` 包括快照校验、队列、WAL 异常退出和损坏检测。需要数据库时先在测试环境执行 tests/create_snapshot_fixture.dos，再运行 `build/snapshot_tests --fixture`。该测试使用专属的 futures_fixture_143754 库与 fixture_stream_143754 流表，验证 48 列、LAST 和重放。

## 流表容量

编辑 config/streams.conf，按 snapshot 与 orderflow 分别设置 initialRows、cacheRows、preloadRows。每个参数的单位和用途见行前注释。执行 ./run_futures.sh --check-config 检查，两个写入器及重算工具均通过同一解析器读取文件。容量参数只在创建流表时生效，--deploy 复用已有表，避免自动丢弃数据或订阅进度。修改已有表应先停写、核对已持久化的记录与订阅偏移并备份，再做受控维护。不要直接删除含有未消费记录的流表。

orderflow_tick_stream 传输 VolumeDelta、BuyVolume、SellVolume、Delta、UnclassifiedVolume、QueueSlackVolume 时用 INT，PriceLevels、BuyVolumes、SellVolumes 用 INT[]。C++ 保留 64 位计算，缩窄前检查范围并排除 INT 空值哨兵。订阅写入时由 DolphinDB 扩为原有 DFS LONG 和 LONG[]，离线重算仍直接批写原类型。分钟表不变。
