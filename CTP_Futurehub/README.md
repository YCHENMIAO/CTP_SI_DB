# CTP订单流行情中心V2版本

包含行情采集、订单流、Gateway、浏览器看板和只读 Trader（TD-1、TD-2）。

构建采集器和 Gateway 前，请在 vendor/ddb/include 和 vendor/ddb/lib 放置 DolphinDB C++ SDK 头文件和 libDolphinDBAPI.so。各组件从 config 目录的 example 模板创建本地配置，采集器和 Trader 使用 account.local.txt，Gateway 使用 ddb.local.conf，权限设置为 600。请勿提交真实凭据。


在 UbuntuDev 打开 CTP_Futurehub.code-workspace。项目包含独立采集器、只读 Trader、Gateway 和浏览器看板，数据库由本地独立服务提供。

| 目录 | 职责 |
| --- | --- |
| [collector](collector/docs/collector.md) | CTP MD 采集、快照 WAL、订单流、DolphinDB 写入和分钟表 |
| [trader](trader/README.md) | 独立 C++ 只读交易会话，结算状态、资金、持仓、明细及期货合约查询 |
| [gateway](gateway/README.md) | 独立 C++ HTTP、WebSocket、历史读取和实时订阅 |
| [web](web/footprint.js) | [浏览器足迹看板](http://127.0.0.1:8904/) |
| common、vendor | 公共代码、CTP 和 DolphinDB SDK |

## 配置与运行

- collector/config/account.local.txt 为本项目私有账户配置，权限 600。gateway/config/ddb.local.conf 仅包含数据库连接参数。凭据修改需要分别维护。
- collector/config/futures.csv 为新版采集及浏览器共用合约清单。修改后重新启动两项服务。
- collector/wal 为独立目录。原采集器保留之前的日志及恢复标记。仅 collector.lock 与原采集器采用同一个文件的硬链接，避免同时采集和回算。不要在运行中删除锁。
- 采集器与 Gateway 分开运行，已有采集实例时不要重复启动。调试前先停止正在运行的采集器。

```bash
cmake -S collector -B collector/build -DCMAKE_BUILD_TYPE=Debug
cmake --build collector/build -j2
ctest --test-dir collector/build -E integration --output-on-failure
./collector/run_futures.sh --check-config
```

在项目根目录用 ./collector/start_market_data.sh 启动行情采集，用 ./start_gateway.sh 启动看板。两者均支持 Ctrl+C 正常退出。
