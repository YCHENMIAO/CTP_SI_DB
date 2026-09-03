# CTP SI DB — L1 足迹图分支

基于 CTP、DolphinDB、Dear ImGui 和 ImPlot 的 Linux C++ 行情看板。当前 `footprint` 分支在原有 Tick、1 分钟 K 线、技术指标和 Volume Profile 基础上，增加了独立的 1 分钟 L1 估算足迹图。

> 足迹中的主动买卖方向由 CTP L1 快照推算，不是交易所逐笔成交真值，不应直接作为实盘下单依据。

## 功能概览

- 接入 CTP 行情和交易前置。
- 保存原始 Tick 到 DolphinDB TSDB。
- 本地实时数据与 DolphinDB 历史数据合并展示。
- Tick、1 分钟 K 线和足迹图切换。
- 1 分钟 OHLC、成交量、成交额、持仓量聚合。
- Volume Profile 与 revision/manifest 提交机制。
- 当前分钟本地实时足迹，结束 2 秒后写入历史表。
- 足迹主图显示 `主动卖 | Delta | 主动买`。
- 足迹柱顶部显示原始分钟增量成交量。
- 底部显示每分钟总 Delta 柱状图及数值。
- 后台查询、计算和写入，不在 GUI 线程执行数据库访问。
- DolphinDB 不可用时保留实时显示并降级运行。
- 单元测试及可选的 DolphinDB 集成测试。
 <img width="2023" height="1280" alt="7942d651e98e6995cd8ae82b91e08814" src="https://github.com/user-attachments/assets/e454abf2-8188-44d0-8ff2-75bebf33ab21" />
<img width="2094" height="1422" alt="625b6bc9bcc0109b472b6d45b89c106e" src="https://github.com/user-attachments/assets/ba0d1400-e9da-4fc6-a897-73fd63339495" />

## 界面

行情面板提供两级视图切换：

```text
Tick | 1分
       └─ K线 | 足迹图（L1估算）
```

K 线模式保留蜡烛图、Crosshair、OHLCV、Vol/OI 和 Volume Profile。足迹模式复用分钟时间轴、价格轴、缩放和拖动：

```text
左侧：主动卖（Bid）
中间：档位 Delta = 主动买 - 主动卖
右侧：主动买（Ask）
顶部：原始分钟 ΔVolume
底部：总 Delta 柱状图
```

正 Delta 使用红色，负 Delta 使用绿色。POC 按聚合显示档中 `buy + sell` 的最大值标记。

为避免大幅跳价产生连续的超长足迹柱，渲染层会：

- 跳过买卖量均为零的价格档；
- 按当前纵轴像素密度自动合并价格档；
- 将单柱显示层数控制在约 60 行以内；
- 使用 `1/2/5/10... tick` 的显示档距；
- 隐藏超出该分钟高低价上下各 8 tick 的异常推算档，并显示 `!` 提示。

这些处理只改变显示，不改变 FootprintCore、历史数组、总成交量或总 Delta。

## 系统架构

```mermaid
flowchart LR
    CTP[CTP L1 行情] --> MD[MdSpi]
    MD --> BUF[DataBuffer]
    BUF --> STR[StrategyWorker]
    BUF --> WR[DDBWriter]
    BUF --> VIEW[MarketDataViewService]
    WR --> DDB[(DolphinDB)]
    DDB --> VIEW
    VIEW --> BAR[MinuteBarService]
    VIEW --> VP[VolumeProfileService]
    VIEW --> FP[FootprintService]
    META[CTP 合约查询<br/>PriceTick / VolumeMultiple] --> VP
    META --> FP
    BAR --> GUI[ImGui / ImPlot 看板]
    VP --> GUI
    FP --> GUI
    VIEW --> GUI
```

主要模块：

| 模块 | 作用 |
| --- | --- |
| `DataBuffer` | 保存近期 Tick，并向策略与数据库写入线程提供独立队列 |
| `MarketDataViewService` | 合并本地实时 Tick 与 DolphinDB 历史 Tick |
| `MinuteBarService` | 生成和读取 1 分钟 K 线 |
| `VolumeProfileService` | 计算、缓存和读取逐分钟 Volume Profile |
| `FootprintCore` | 纯计算模块，根据相邻 L1 快照推算足迹 |
| `FootprintService` | 管理实时计算、历史查询、缓存和延迟写入 |
| `InstrumentMetadataStore` | 线程安全保存 `PriceTick` 和 `VolumeMultiple` |
| `DDBInitializer` | 幂等创建并校验 DolphinDB 数据库、表和流订阅 |
| `DDBWriter` | 批量写入原始 Tick，断线时按配置重试 |
| `MarketPanel` | Tick、K 线、足迹图以及子图的交互与绘制 |

## 足迹算法

### 输入

入口定义在 `include/FootprintCore.h`：

```cpp
FootprintBuildResult BuildFootprint(
    std::vector<MarketTick> ticks,
    std::int64_t barStartMs,
    double priceTick,
    int volumeMultiple);
```

Tick 按 `(eventTime, recvTime, tickId)` 排序，并按 `tickId` 去重。目标分钟前最后一个 Tick 作为第一段累计值基线。

### 整数约束

相邻快照计算：

```text
V = cur.volume - previous.volume
T = cur.turnover - previous.turnover
M = round(T / (VolumeMultiple × PriceTick))
level = round(price / PriceTick)
```

求解结果满足：

```text
Σ volume[level]         = V
Σ level × volume[level] = M
LastPrice 所在档至少分配 1 手
```

当前实现采用确定性的有界整数求解：候选范围单轮最多 17 个价格档，无解时最多向外扩展 8 tick。求解成功后，结合前后盘口状态、买一卖一挂单量及价格位置拆分主动买卖；超出可见挂单量的解释量记录为 `queueSlackVolume`。

以下情况进入 `unclassifiedVolume`，不会强行分配：

- 元数据无效；
- 累计成交量或成交额无法形成有效区间；
- 成交额矩不能映射到允许误差内的整数；
- 盘口或 LastPrice 无效；
- 候选范围或外扩范围内无整数解。

### 输出与方向约定

```cpp
price(i) = (baseLevel + i) * priceTick;
delta    = sum(buyVolumes) - sum(sellVolumes);
```

- `sellVolumes[i]`：推算的主动卖，主图左侧。
- `buyVolumes[i]`：推算的主动买，主图右侧。
- `delta`：主动买合计减主动卖合计。
- `algorithmVersion`：当前为 `1`。
- `state`：当前分钟为 `Provisional`，历史分钟为 `Confirmed`。

## 实时与历史生命周期

1. 当前分钟从 `MarketDataViewService` 读取本地快照并实时重算。
2. `FootprintService` 后台线程约每 100 ms 唤醒，不阻塞 GUI。
3. 新分钟开始后，服务同时检查当前分钟和上一分钟。
4. 上一分钟结束满 2 秒且结果变化时，加入待写队列。
5. DolphinDB 写入失败时保留待写数据，并按重连间隔重试。
6. 历史查询结果与本地结果按 `symbol + barStart` 合并。
7. 同一分钟重新写入时，TSDB 的 `keepDuplicates=LAST` 保留最新记录。

## DolphinDB 数据模型

默认数据库路径为 `dfs://market_tick`，使用 TSDB 引擎，按 `tradingDay` 做 2019-01 至 2036-01 的月度 RANGE 分区。

| 表 | 排序键 | 重复策略 | 用途 |
| --- | --- | --- | --- |
| `tick` | `symbol,eventTime` | `ALL` | 原始 CTP L1 Tick |
| `bar_1m` | `symbol,barStart` | `LAST` | 1 分钟 K 线 |
| `vp_1m` | `symbol,barStart,revision,levelIndex` | `LAST` | VP 明细 |
| `vp_1m_manifest` | `symbol,barStart,revision` | `LAST` | VP 提交记录 |
| `footprint_1m` | `symbol,barStart` | `LAST` | 历史足迹，每分钟一行 |

`footprint_1m` 字段：

```text
tradingDay DATE              symbol SYMBOL
barStart TIMESTAMP           priceTick DOUBLE
volumeMultiple INT           baseLevel LONG
buyVolumes LONG[]            sellVolumes LONG[]
delta LONG                   totalVolume LONG
unclassifiedVolume LONG      queueSlackVolume LONG
expansionTicks INT           algorithmVersion INT
lastEventTime TIMESTAMP      lastRecvTime TIMESTAMP
lastTickId LONG              generatedAt TIMESTAMP
```

应用启动时 `DDBInitializer` 会幂等创建缺失对象并校验已有结构。如果已有表结构不兼容，DolphinDB Writer 会被禁用，避免错误写入；不会自动删除已有数据库。

## 环境要求

- Linux x86_64。
- 支持 C++20 的 GCC 或 Clang。
- CMake 3.16 或更高版本。
- GLFW 3.3、OpenGL 和 pthread。
- 仓库内提供与当前项目匹配的 CTP Linux 头文件和动态库。
- 可选：DolphinDB Server 与 DolphinDB C++ API SDK。

Ubuntu/Debian 可安装基础依赖：

```bash
sudo apt update
sudo apt install build-essential cmake libglfw3-dev libgl1-mesa-dev
```

Dear ImGui 和 ImPlot 已包含在 `thrid_party/`。目录名目前沿用项目中的 `thrid_party` 拼写。

## 配置

### CTP 账号

复制示例文件：

```bash
cp config/account.example.csv config/account.local.txt
```

编辑 `config/account.local.txt`：

```csv
appid,simnow_client_test
authcode,0000000000000000
product,simnow
brokerId,9999
userId,your_user_id
passwd,your_password
MarketFront,tcp://host:port
TradeFront,tcp://host:port
```

`config/account.local.txt` 已加入 `.gitignore`。

### 订阅合约

编辑 `config/contracts.txt`，合约之间使用空格分隔：

```csv
contracts,sc2610 sc2611 IF2610
```

### DolphinDB 与队列参数

以下项目可以追加到 `account.local.txt`；未配置时使用所示默认值：

```csv
ddbHost,127.0.0.1
ddbPort,8848
ddbUser,admin
ddbPassword,123456
ddbDatabase,dfs://market_tick
ddbStreamTable,tick_stream
ddbTickTable,tick
ddbMinuteBarTable,bar_1m
ddbVpTable,vp_1m
ddbVpManifestTable,vp_1m_manifest
ddbFootprintTable,footprint_1m
ddbSubscription,ctp_tick_to_dfs
ddbWalPath,./flow/ddb_runtime.wal
ddbBatchSize,500
ddbQueueCapacity,65536
ddbRetryCount,3
ddbFlushIntervalMs,100
ddbReconnectBackoffMs,1000
volatilityWindow,10000
strategyQueueCapacity,65536
strategySpinMicros,50
```

生产环境必须修改 DolphinDB 默认密码，并限制数据库网络访问。

## 编译

### 不启用 DolphinDB C++ SDK

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

未找到 DolphinDB SDK 时，CMake 会输出警告并编译非阻塞降级实现。程序仍能接收和显示本地实时行情，但历史查询和持久化不可用。

### 启用 DolphinDB C++ SDK

假设 SDK 下包含 `include/DolphinDB.h` 和 `lib/libDolphinDBAPI.so`：

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DDOLPHINDB_SDK_ROOT=/absolute/path/to/dolphindb_cpp_api
cmake --build build -j
```

配置成功后，目标会自动定义 `CTP_HAS_DDB_API=1` 并链接 `DolphinDBAPI`。

## 运行

从仓库根目录运行：

```bash
./build/cpp_task_ctp
```

CMake 会设置构建期 RPATH 指向仓库的 `lib/`。程序会在 `flow/marketflow` 和 `flow/tradeflow` 保存 CTP 流文件。

启动顺序大致为：

1. 读取账号、合约和 DolphinDB 配置。
2. 初始化并校验 DolphinDB。
3. 启动策略、历史查询、分钟线、VP、Footprint 和写入线程。
4. 连接 CTP 行情前置。
5. 行情登录成功后连接交易前置。
6. 查询全部合约，将 `PriceTick` 与 `VolumeMultiple` 写入元数据缓存。
7. 订阅 `contracts.txt` 中的行情并启动 GUI。

足迹图依赖第 6 步的合约元数据。如果交易前置未连接、合约查询失败，或者订阅的合约不在查询结果中，Tick/K 线仍可能显示，但足迹无法计算。

## 测试

构建并运行全部测试：

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j
ctest --test-dir build --output-on-failure
```

主要测试包括：

- Tick 排序、去重和分钟聚合；
- DolphinDB 初始化脚本结构；
- 实时与历史行情合并；
- 1 分钟 K 线；
- Volume Profile；
- Footprint 整数约束、守恒和确定性；
- 可选 DolphinDB 集成检查。

DolphinDB Python 集成测试默认跳过。显式启用方式：

```bash
python3 -m pip install dolphindb
DDB_INTEGRATION=1 \
DDB_HOST=127.0.0.1 \
DDB_PORT=8848 \
DDB_USER=admin \
DDB_PASSWORD='your_password' \
ctest --test-dir build -R ddb_integration_test --output-on-failure
```

## DolphinDB 运维脚本

| 脚本 | 用途 |
| --- | --- |
| `scripts/query_footprint_1m.dos` | 查询历史足迹 |
| `scripts/reconcile_footprint_1m.dos` | 生成历史足迹回算工作单元 |
| `scripts/query_vp_1m.dos` | 查询已提交的 VP revision |
| `scripts/reconcile_vp_1m.dos` | 从原始 Tick 回算 VP |
| `scripts/cleanup_vp_revisions.dos` | 显式确认后清理旧 VP revision |
| `scripts/reconcile_bar_1m.dos` | 从原始 Tick 重算 1 分钟 K 线 |
| `scripts/rebuild_market_tick.dos` | 显式确认后重建测试行情库 |
| `scripts/test_cross_database_query.dos` | 独立的跨库查询验证 |

运行带清理或重建能力的脚本前，必须检查脚本中的数据库路径和确认开关，并先备份生产数据。

## 目录结构

```text
cpp_task_ctp/
├── config/                 # 本地账号示例和订阅合约
├── include/                # C++ 接口、CTP 头文件、GUI 面板接口
│   └── gui/panels/
├── lib/                    # CTP Linux 动态库
├── scripts/                # DolphinDB 查询、回算和维护脚本
├── src/                    # 核心实现
│   └── gui/panels/
├── tests/                  # 单元测试与集成测试
├── thrid_party/            # Dear ImGui、ImPlot
├── CMakeLists.txt
└── README.md
```

## 数据一致性与降级语义

- Tick 排序键：`eventTime, recvTime, tickId`。
- 当前分钟足迹：`Provisional`。
- 已封存或数据库读取的足迹：`Confirmed`。
- 数据库失败但本地仍可计算时，界面保留可用数据并报告 `Partial/Error`。
- 足迹数组长度、非负值、总量和 Delta 在写入前校验。
- 历史足迹采用覆盖更新，不保留 revision；VP 使用独立 revision/manifest 模型。
- `unclassifiedVolume` 不会伪装成主动买或主动卖。

## 已知限制

- 首版只支持 1 分钟足迹。
- CTP L1 快照无法精确恢复交易所逐笔成交方向和完整盘口队列变化。
- Footprint 求解器是有界确定性实现，不引入通用整数规划库；复杂区间可能进入未分类量。
- `reconcile_footprint_1m.dos` 当前负责确定回算范围和工作单元，权威算法仍以 C++ `FootprintCore` 为准。
- 当前进程的 DolphinDB WAL 路径用于运行期缓冲，暂不承诺跨进程崩溃恢复。
- 高级对角失衡、Stacked Imbalance、吸收、Value Area 和多周期足迹尚未实现。

## 安全提示

- 不要提交 `config/account.local.txt`、运行日志或 `flow/` 内容。
- 不要在截图、Issue 或日志中暴露投资者账号、密码和 AuthCode。
- 首次连接生产 DolphinDB 前，应修改默认账号密码并验证表结构。
- 本项目处于开发阶段，不构成投资建议，也不保证交易或行情数据绝对准确。

## 分支

- 当前功能分支：`footprint`
- GitHub 仓库：<https://github.com/YCHENMIAO/CTP_SI_DB>
