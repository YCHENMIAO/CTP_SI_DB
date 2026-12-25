# CTP 期货足迹 Gateway

项目根目录为 ~/projects/CTP_SI_DB/CTP_Futurehub 。本服务使用 C++20、OpenSSL、DolphinDB C++ SDK 和原足迹实验室的 JavaScript 图表。只读 dfs://market_tick，生产端不需要 Python。未安装 Boost.Beast，网络层使用 Linux poll 和非阻塞 socket，只服务本地看板，勿反向代理至外网。

## 启停

在 UbuntuDev 项目根目录执行 ./start_gateway.sh 即可编译并前台启动。浏览器打开 http://127.0.0.1:8904/ 。前台 Ctrl+C 正常退出。后台运行方式为

    tmux new-session -d -s gw_8904 './start_gateway.sh'
    tmux send-keys -t gw_8904 C-c

同一节点只运行一个正式 Gateway，避免重复订阅。服务没有设置开机启动。修改配置或网页静态文件后重启 Gateway。保留 8903 演示服务。原采集器和期权项目独立运行。

- config/gateway.conf 包含端口、合约清单路径、缓存和核对周期。合约清单沿用 collector/config/futures.csv。第一版按 TL 日盘及北京时间处理。合约代码在清单内须唯一。扩展其他交易所前需要交易日历、夜盘时段及跨市场同名合约适配。
- config/ddb.local.conf 仅包含四个 DolphinDB 参数，权限 600，Git 忽略。换机器时参照 ddb.example.conf 设置。当前复用已有数据库账号的权限，建议部署时使用只读和订阅专用账号。
- /api/health 区分服务、数据库连接、订阅和数据新鲜度。age 为 -1 表示进程启动后该路尚无新数据。idle 按工作日和 TL 日盘时段推断，未纳入节假日。页面上行情时间为最后事件的北京时间，盘口只展示本次启动后收到的快照。

## 数据路径

- db.hpp 维护 gateway_snapshot 与 gateway_orderflow 两条常驻订阅。原有原始快照、订单流及分钟聚合的三个内部订阅不变。断开网页只释放页面连接。回放模式只查历史数据。
- model.hpp 和 engine.hpp 按合约处理 V1 Tick。DDB EventTime 使用交易所墙钟毫秒，前端统一用 UTC 格式原样显示。每个合约保留约 5 分钟 Tick 及 30 根分钟柱。重复消息幂等，修正重建受影响的分钟，patch 传价位绝对值、删除列表及基准版本。旧分钟修正查持久化结果。正负成交气泡来自快照区间分价估算，无法识别真实单笔委托。
- history.hpp 管理查询队列、相同请求合并、10 秒缓存和方案 B 摘要核对。跨分钟内存闭柱，正常每 10 分钟一次批量摘要。启动或恢复时补查最近约 5 分钟 Tick，较旧数据依据分钟表核验。摘要不能证明每个价位一致，长时间缺口和批表仍未追上时需检查源数据。超过 5 秒的日内时间跳跃作为疑似缺口，低成交合约可能误报。
- http.hpp 和 main.cpp 负责回环地址、Host 和 Origin 检查、静态资源及 WebSocket 发送积压上限。/api/contracts 返回白名单，/api/footprint?symbol=TL2703&limit=500 按 before 秒向前翻页，/api/bar 返回最新单柱，/api/snapshot 返回缓存盘口，/api/bubbles 按 symbol、from、to、min 查询。/ws?symbol=TL2703 按当前合约推送。
- ../web/footprint.js 负责版本合并、重连和按可视时间块查询气泡。按合约隔离画线和设置。切换合约重载并回到最新。

## 隔离验证

在根目录执行 ./start_gateway.sh --replay --port 18904 。使用 TL2703 在 2026-09-17 的历史快照与 V1 Tick，按 500 毫秒一条复制为 100 个独立回放合约。无 CTP 登录，无流表写入。回放结束后需重启回放进程。

在 gateway 目录执行以下命令。浏览器测试需要本机安装 Playwright 和 Chromium，browser_test.py 同时使用 8904 和 18904。测试临时浏览器的标注不写入个人浏览器。

    cmake --build build --target verify
    build/verify
    ../../CTP_FuturesHub/.venv-web/bin/python tests/browser_test.py
    ../../CTP_FuturesHub/.venv-web/bin/python tests/load_test.py

verify 逐分钟对比 OHLC、总量、买卖及未分类量、每价位足迹和已提交 VP，同时检查重复、修正、慢连接阈值及缺口。load_test 每组采样 16 秒，用 Chromium 双 requestAnimationFrame 估计 Gateway 收到回放行至绘制的耗时，不含 CTP 网络和流表传输。回放数据同源，不代表 100 个真实独立合约的分布。

正式上线前仍要在可连接 CTP 的交易时段验证两路订阅的真实延迟、单路断流恢复、跨分钟与长时间断流补查、开启和关闭网关时采集入库积压及数据库资源变化。不要在生产表注入模拟记录。

### 最终构建的回放结果

- 7,938 条 Tick、251 根柱、3,883 手，逐柱差异 0，已提交 VP 的 438 个分钟价位完全一致。
- 10 页同合约 P95 / P99 为 64 / 86 ms，10 页不同合约为 64 / 83 ms。两组各 320 次绘制，均为 400 行每秒，采样窗口内新增查询和队列丢弃均为 0。回放进程峰值常驻内存 21,780 KiB。未测全时段峰值。
- 实际历史页面由 500 根翻至 530 根，网页重连后仍为 530 根。TL2703 的水平线在 TL2706 不可见，返回 TL2703 后恢复，切换后跟随已开启。隔离回放页面验证了盘口五行和气泡请求。
