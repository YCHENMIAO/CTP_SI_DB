# CTP 订单流行情中心 V2

用 CTP 深度行情在浏览器中查看 **1 分钟足迹、五档盘口、成交量分布与 Delta**。行情采集、看板服务和只读交易查询分别运行。只看行情时无需登录交易柜台。

[看板操作](#看板操作) · [系统架构](#系统架构) · [启动与验证](#启动与验证) · [常见问题](#常见问题)

![足迹实验室 TL2703 看板，展示分价买卖量、区间 VP、成交气泡及锚定 VWAP](docs/assets/footprint-v2.png)

**读图示例**　截图中十字光标位于北京时间 14:53、价格 119.16。该价位卖 0 手、买 0 手，右上角同时显示整根柱成交 303 手、Δ +189。将光标移到同一柱的 119.18，格子显示卖 24、买 143，该档 Δ 为 +119。两处读数对应不同的统计范围。

> V2 根据相邻快照估算区间成交方向和分价数量。气泡内的手数也来自区间估算，不能据此识别真实的单笔市价单。盈亏比工具只做图上标注，不会发出交易指令。

## 看板操作

| 位置 | 怎么用 |
| --- | --- |
| 顶部合约栏 | 选择 `TL2703` 或 `TL2706`，展开「五档盘口」。切换合约后回到最新位置。当前周期为 1 分钟，`1 Tick` 表示每格一个最小价格变动，调大档位可合并相邻价位。 |
| 足迹主图 | 每档左侧红色 SELL 为估算主动卖量，右侧绿色 BUY 为估算主动买量。柱下的 Δ 为买量减卖量，Vol 为该分钟总成交量。黄色 POC 标出统计范围内成交量最大的价位。 |
| 左侧工具栏 | 选择矩形、趋势线、测量尺或订单流工具。选中标注后可拖动端点或整体移动。磁吸可辅助定位到开高低收、POC 和价格档。 |
| 右上角 | 「图层」管理标注，「设置」调整失衡阈值、VP、Delta 和成交气泡，「帮助」查看快捷键。最右侧按钮切换全屏。 |
| 底部状态栏 | 查看数据时间、连接状态和缺口提示。向左拖动查看历史时后台继续更新，点击「加载历史」向前翻页，点击「回到最新」恢复最新视窗。 |

### 在图上比较一段行情

1. 按 **P** 选择固定区间 VP，在图上指定起止位置，查看成交量集中在哪些价格。按 **D** 切换到固定区间 Delta 工具，画出同一区间，比较各价位的净买卖量。
2. 按 **W** 选择锚定 VWAP，点击希望开始计算的位置。按 **S** 框选时间与价格范围，查看区间订单流统计。
3. 按 **L** 或 **K** 放置多头或空头盈亏比标注。拖动目标线和止损线调整距离，点方向按钮可反转多空。

| 常用绘图 | 快捷键 | 编辑 | 快捷键 |
| --- | --- | --- | --- |
| 趋势线 / 水平线 | `Alt+T` / `Alt+H` | 撤销 / 重做 | `Ctrl+Z` / `Ctrl+Y` |
| 水平射线 / 垂直线 | `Alt+R` / `Alt+V` | 删除选中标注 | `Delete` |
| 矩形 / 文字 / 测量尺 | `R` / `T` / `M` | 退出绘图 | `Esc` |

## 系统架构

### 1. 从 CTP 快照到 DolphinDB 分钟表

```mermaid
flowchart TB
    MD["CTP 行情前置"] --> API
    subgraph COL["① C++ 采集器 · futures_collector"]
        API["MdApi 登录与合约订阅"] --> N["快照标准化 · 48 个字段与五档盘口"]
        N --> RQ["原始快照队列"]
        RQ --> WR["快照批量写入"]
        WR <--> WAL["本地 WAL · 重放未投递记录"]
        N --> FQ["订单流计算队列"]
        FQ --> ENG["累计量差分 · 方向与分价估算"]
        ENG --> FW["订单流 Tick 合批写入"]
    end
    subgraph DB["② DolphinDB · dfs://market_tick 与共享流表"]
        RS["ctp_snapshot_stream"] -->|持久化订阅| RAW[("ctp_snapshot")]
        FS["orderflow_tick_stream"] -->|持久化订阅| TICK[("orderflow_tick")]
        FS -->|分钟订阅| P["待处理分钟键 · pending_v1"]
        P --> JOB["后台聚合 · 等待闭柱及持久化追平"]
        TICK --> JOB
        JOB --> B[("bar_1m")]
        JOB --> F[("footprint_1m")]
        JOB --> V[("vp_1m 与 vp_1m_manifest")]
    end
    WR --> RS
    FW --> FS
    RAW -.->|离线重算| RE["C++ rebuild_orderflow"]
    RE -.-> TICK
    RE -.-> P
    classDef raw fill:#dbeafe,stroke:#2563eb,color:#172554
    classDef flow fill:#d1fae5,stroke:#059669,color:#064e3b
    class RQ,WR,WAL,RS,RAW raw
    class FQ,ENG,FW,FS,TICK,P,JOB,B,F,V flow
```

- **原始行情优先。** 快照存储和订单流计算分别排队。品种参数缺失或派生写入失败时，原始快照可以继续保存，之后按日期重算。
- **只有两张实时流表。** `orderflow_tick_stream_pending_v1` 是记录待处理分钟的共享键值表。分钟任务默认每 250 毫秒检查一次，待分钟结束约 2 秒且持久化进度追平后，从去重后的 Tick 批表重算。
- **分钟结果允许修正。** 四张分钟表依次写入，短时间内可能进度不同。读取持久化 VP 时要结合版本清单，避免重复统计旧版价位。

### 2. 从实时订阅和历史查询到浏览器

```mermaid
flowchart TB
    S["ctp_snapshot_stream"] -->|常驻订阅| BOOK
    T["orderflow_tick_stream"] -->|常驻订阅| LIVE
    B[("bar_1m 与 footprint_1m")] --> HIST
    O[("orderflow_tick")] --> HIST
    subgraph GW["③ C++ Gateway · 127.0.0.1:8904"]
        BOOK["最新快照与五档盘口"] --> WS["WebSocket 推送"]
        LIVE["按合约维护当前分钟和分价明细"] --> PATCH["基准版本 · 价位绝对值 · 删除列表"]
        PATCH --> WS
        HIST["历史分页 · 区间气泡 · 恢复补查"] --> HTTP["HTTP 查询"]
        HIST --> CHECK["分钟摘要核对"]
        CHECK -->|纠正差异| LIVE
    end
    subgraph WEB["④ JavaScript · 足迹实验室"]
        WS --> STORE["按合约与分钟合并版本"]
        HTTP --> STORE
        STORE --> CHART["足迹 · 盘口 · 气泡"]
        STORE --> PROFILE["单柱及区间 VP / Delta"]
        STORE --> DRAW["绘图标注与区间统计"]
    end
```

浏览器首次打开时先取历史数据，随后按版本更新变化的价位。Gateway 常驻订阅两张流表，多个网页共享同一份实时缓存。关闭网页不会停止行情采集。

Gateway 默认保存约 5 分钟 Tick 和 30 根分钟柱，每 10 分钟批量核对摘要。网页按可视范围加载历史气泡，区间 VP 由图上的分价数据汇总。日内时间跳跃超过 5 秒会标记疑似缺口，低活跃合约也可能触发。原始行情从未收到的时段需要另行补源。

### 3. 独立的只读 Trader

```mermaid
flowchart LR
    TD["CTP 交易前置"] --> SPI["TraderSpi 回调复制"]
    subgraph TR["⑤ C++ futures_trader · TD-1 / TD-2"]
        SPI --> Q["事件队列"]
        Q --> S["TraderSession 认证与登录"]
        S --> SCH["QueryScheduler 串行调度"]
        S --> A["结算状态、资金、持仓和明细"]
        S --> I["全市场普通期货合约"]
        A --> SNAP["只读内存快照"]
        I --> SNAP
        I --> C["交易日 CSV 缓存"]
    end
    SCH -->|只读查询| TD
```

Trader 与行情采集、数据库和网页独立运行。默认查询间隔至少 1.1 秒，资金与持仓各约 10 秒刷新一次。完整批次成功后才更新快照，查询失败会标记旧值过期。**V2 尚未把账户数据接入 8904，也未开放委托、撤单或自动确认结算。** 查询全市场合约不会扩大行情订阅范围。

## 启动与验证

以下命令在 Linux 或 WSL 的 **`CTP_Futurehub/`** 目录执行。使用 C++20 编译器、CMake、OpenSSL 开发库和仓库中的 Linux CTP SDK。采集器和 Gateway 还需要 DolphinDB C++ SDK，将头文件放入 `vendor/ddb/include/`，动态库放入 `vendor/ddb/lib/libDolphinDBAPI.so`。

> **数据库前提**　部署脚本会检查已有的 `dfs://market_tick/ctp_snapshot`。需先准备符合 [分区校验](collector/ddl/00_validate_market_tick.dos) 和 [快照结构校验](collector/ddl/01_validate_ctp_snapshot.dos) 的 TSDB 表及覆盖当前交易日的分区。空白节点不能直接跳到启动命令。

### 1. 准备私有配置

按需复制模板，已有文件请保留。填写后将私有文件权限设为 `600`，不要提交真实账号、密码、授权码或前置地址。

| 组件 | 模板 → 本地文件 | 内容 |
| --- | --- | --- |
| Collector | [account.example.csv](collector/config/account.example.csv) → `collector/config/account.local.txt` | CTP 行情登录、行情前置、DolphinDB 连接 |
| Gateway | [ddb.example.conf](gateway/config/ddb.example.conf) → `gateway/config/ddb.local.conf` | 建议使用具备读取和流订阅权限的账号 |
| Trader（可选） | [account.example.csv](trader/config/account.example.csv) → `trader/config/account.local.txt` | 交易前置、登录与客户端认证 |

采集器与 Gateway 共用 [futures.csv](collector/config/futures.csv)，默认订阅 TL2703、TL2706。修改后重启两项服务。品种最小价位和乘数见 [instruments.csv](collector/config/instruments.csv)。V2 按北京时间和 TL 日盘处理，扩展夜盘品种还需适配时段与交易日历。

### 2. 编译并离线检查

```bash
cmake -S collector -B collector/build -DCMAKE_BUILD_TYPE=Release
cmake --build collector/build -j2
ctest --test-dir collector/build -E integration --output-on-failure
./collector/run_futures.sh --check-config
```

### 3. 启动行情与看板

首次部署或数据库重启后，在维护窗口执行部署命令。该命令会写入数据库对象并恢复订阅，不登录 CTP。先确认配置指向目标节点。

```bash
./collector/run_futures.sh --deploy
```

分别在两个终端运行以下命令。采集器会登录行情柜台，Gateway 脚本会编译并启动本机服务。已有实例时请勿重复启动。

```bash
# 终端 A
./collector/start_market_data.sh
```

```bash
# 终端 B
./start_gateway.sh
```

打开 [TL2703 看板](http://127.0.0.1:8904/?symbol=TL2703) 或 [健康检查](http://127.0.0.1:8904/api/health)。服务只供本机访问。各终端用 `Ctrl+C` 停止。

### 4. 单独验证只读 Trader（可选）

```bash
cmake -S trader -B trader/build -DBUILD_TESTING=ON
cmake --build trader/build -j2
ctest --test-dir trader/build --output-on-failure
./trader/start_trader.sh --check-config
```

上述命令不登录柜台。需要联网时，`./trader/start_trader.sh --verify` 会登录并等待五项数据就绪，最多等待 60 秒。

`./trader/start_trader.sh --run` 用于持续运行。

## 常见问题

| 现象 | 先检查什么 |
| --- | --- |
| 有历史足迹，五档盘口为空 | 盘口依赖 Gateway 启动后收到的实时快照。查看健康检查中的 `subscribed`、`snapshots` 和 `snapshotAgeMs`。年龄为 -1 表示尚未收到数据。 |
| 行情价格变化，足迹不更新 | 比较 `snapshots` 和 `ticks` 是否都在增长，再检查订单流写入、合约参数和分钟任务。 |
| 页面显示「等待行情」或「缺口待核对」 | 先确认交易时段。截图中的历史柱仍可查看，底部提示表示实时数据需要核对。检查 `gap`、`gapFrom`、`gapTo` 及原始快照覆盖范围。 |

## 源码与运维文档

[行情采集与 WAL](collector/docs/collector.md) · [订单流与历史重算](collector/docs/orderflow.md) · [Gateway 接口与回放](gateway/README.md) · [Trader 配置与恢复](trader/README.md) · [网页入口](web/footprint.html) · [绘图交互](web/drawing-controller.js)
