# 订单流计算与存储

## 操作

在 UbuntuDev 的项目根目录执行。采集与离线重算共用 wal/collector.lock，避免重复写入。首次部署或数据库重启后可先运行部署命令恢复订阅。

```bash
./run_futures.sh --check-config
./run_futures.sh --deploy
./start_market_data.sh
```

启动脚本登录行情柜台，前台运行。原始快照存储和订单流计算分开，订单流计算与 DDB 写入分线程。合约清单来自 config/futures.csv。品种参数由 config/instruments.csv 按生效日匹配。TL 采用 0.01 最小价格变动和 10000 成交额换算乘数。缺失参数时继续保存原始快照。

## 实时写入和分钟聚合

- config/orderflow_writer.conf 在采集启动时读取。订单流 Tick 在合约间合批，默认最多 500 行或等待 5 毫秒。上传和插入仍是同步调用，订阅消费及流日志落盘进度每 100 毫秒批量检查。128 个未确认批次时暂停发送，超时或积压超限时派生路径可以停止，原始快照继续采集。此时应在停采后按受影响日期补算，或重启采集使恢复标记生效。
- C++ 保留实时分钟缓存。实时写入只发 orderflow_tick_stream。启动预热或原始行情回补可直接写 orderflow_tick，再将受影响分钟交给 DDB。预热先于实时修正提交，启动时可能等待历史读取。
- orderflow_tick_to_dfs 负责持久化。orderflow_tick_to_dfs_minutes_v1 把受影响的交易日、合约、分钟和流表进度写入共享键值表 orderflow_tick_stream_pending_v1。它不是流表。
- orderflow_tick_to_dfs_drain_v1 是常驻后台作业，占用一个批处理作业线程。每 250 毫秒检查一次，等到分钟结束两秒且持久化订阅追上后，按时间顺序从 LAST 批表重新聚合。相同分钟新修正会再次触发，VP 读取最大 revision。四表依次写入，查询期间可能短暂不同步。
- DDB 节点重启后运行 ./build/rebuild_orderflow --deploy 或启动采集重新部署。订阅从保留的流日志最早位置重建待处理键，可能生成新的 VP 版本。超过日志保留期的缺口需从原始快照补算。部署不启动 CTP。更新脚本前需在维护窗口停旧任务，重复部署会复用已有任务。
- tests/check_flow_minutes.dos 比对隔离库的 TL2703 样本和正式历史基准。运行隔离回放后等待待处理表归零再校验。tests/stop_flow_fixture.dos 仅关闭隔离订阅和后台作业。

## 历史回放

```bash
# 只读试算，不写数据库
./rebuild_orderflow.sh --preview TL2703 20260917 20260917
# 从原始快照重建 V1 Tick 和分钟数据
./rebuild_orderflow.sh --rebuild TL2703 20260917 20260917
# 从已保存的 V1 Tick 重新聚合分钟表
./rebuild_orderflow.sh --quick TL2703 20260917 20260917
```

日期包含起止日。合约参数可以为 ALL。历史回算直接批写，避免将历史数据推送到实时流。按合约和交易日加载，由 DDB flowReplayV1 调用和在线相同的 flowMinuteV1。中断时可重跑受影响的日期。quick 要求已有完整订单流 Tick。全库一致性检查脚本为 scripts/verify_orderflow.dos，适用于暂停采集且已完成回算的 V1 库。

## 计算口径

- 交易日和自然日来自 CTP。EventTime 与 barStart 在 DDB 中采用交易所本地墙钟时间。日内第一条缺少前值时仅设基准，盘中启动先读同日原始数据。订单流 Tick 没有本机接收时刻，新聚合分钟的 firstRecvTime 和 lastRecvTime 留空。分钟表 firstTickId 和 lastTickId 使用合约内事件毫秒值，避免对随机哈希做差分压缩。
- 快照按合约及交易日独立处理。同时间戳最后一条有效，替换时同步重算下一条增量。V1 复用 FootprintCore 的 AllocateInterval，盘口上移优先买、下移优先卖，其余情况沿用旧价位偏好。主动买卖及气泡为区间推算。无成交仍保留 Tick，无法分类的成交单列。
- QualityFlags 按位包含 1 缺少基准、2 累计量回退、4 未分类、8 最新价无效、16 成交额不可用。BookState 为 -1 未判断，0 上移、1 下移、2 变宽、3 变窄、4 不变。
- Tick 稀疏数组 PriceLevels、BuyVolumes、SellVolumes 按整数档位递增。足迹数组从 baseLevel 起按一档连续排列。DDB 空数组以单个 LONG NULL 表示，读取时跳过。分类量等于主动买与主动卖之和。分钟 volume 包含未分类量，footprint_1m.totalVolume 和 VP 明细只包含分类量。
- TL 开盘前、午休和收盘后只更新报价且无成交的分钟不生成 K 线，有成交的集合竞价等分钟仍保留。最后一分钟由定时器在结束两秒后确认。Live::minute 与 Live::recent 提供进程内分钟及区间气泡数据，尚未接入 WebSocket。
- 实时仅 ctp_snapshot_stream 和 orderflow_tick_stream 使用流表。orderflow_tick 的排序键为 ExchangeID、InstrumentID、AlgorithmVersion、EventTime，保留 LAST。DDB 聚合任务写入 bar_1m、footprint_1m、vp_1m、vp_1m_manifest 四张批表。VP 明细先写入，读者按同合约同分钟最新已提交 revision 查询，勿跨版本求和。
- 订单流写入失败重试，原始快照 WAL 独立。wal/orderflow-recovery 标记待复核合约日，重启会重新读取原始快照。多表没有跨表原子提交，进程中断或队列异常后可用 --rebuild 复核。请勿在实盘期间用 --fixture，隔离验证需要先执行 tests/orderflow_fixture.dos。
- 浏览器历史数据使用 bar_1m、footprint_1m 和 orderflow_tick。

