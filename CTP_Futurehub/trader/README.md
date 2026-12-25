# 独立只读 Trader · TD-2

只使用本项目 trader/config 内的文件和 vendor/ctp。无 MD、DDB、Gateway、旧版 GUI 依赖。允许认证、登录和查询结算确认状态、资金、持仓、持仓明细及合约。没有自动确认、下单或撤单功能。

## 构建与检查

在 CTP_Futurehub 下执行。

```bash
cmake -S trader -B trader/build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build trader/build -j2
ctest --test-dir trader/build --output-on-failure
./trader/start_trader.sh --check-config
```

默认脚本仅检查配置。显式运行 `./trader/start_trader.sh --run` 会登录交易柜台。运行 `./trader/start_trader.sh --verify` 也会连接柜台，最多等待 60 秒，五项数据就绪返回 0（包括有效当日合约缓存），异常返回 1，超时或中止返回 2。Ctrl+C 或 SIGTERM 正常停止。VS Code 的 Trader 启动项分别提供离线检查和只读登录。进程锁 runtime/trader.lock 限制单实例，runtime/flow 只用于交易会话。

- config/account.local.txt 需为本人所有，权限 600，字段见 account.example.csv。更换账号前先停止进程，修改后重启，账户和持仓数据仅驻留内存。
- config/trader.conf 各参数有中文说明，修改后重启。默认隐藏金额和持仓。show_private=1 仅向交互终端输出私有字段，注意终端录屏。启动脚本只将状态和计数写入 logs/trader.log。
- 向本实例 PID 发送 SIGHUP 手动刷新资金、持仓和明细。重复刷新合并。正常启动后按结算状态、资金、持仓、明细、合约的顺序发起请求，合约缓存有效时跳过合约查询。
- 结算查询比较柜台 TradingDay 和 ConfirmDate。夜盘或节假日日期可能不同，未匹配仅表示未查到同日记录。每次登录查询一次。
- 合约数据来自全市场查询，保留普通期货，不改变 MD 订阅。缓存为 cache/instruments.csv 和 instruments.meta.json，按登录交易日及校验值复用。按 GB18030 转 UTF-8，名称中 CSV 特殊字符替换为空格。切换柜台环境前应将旧缓存移出 cache。
- 资金按柜台返回行分别计算，净盈亏为平仓盈亏加持仓盈亏减手续费。权益非正时不显示比例。持仓按交易所、合约、投资单元、方向、套保、日期类型区分。SHFE、INE 区分今昨行，其余从总量减今仓计算剩余历史仓。原始行保留。
- 资金和持仓默认各 10 秒一次，从批次完成起计。数量、成本或分组变化会触发明细刷新。若成交后汇总完全未变，可手动刷新明细。资金、持仓、明细独立取样，不保证时间完全一致。

## 异常与恢复

TraderSpi 复制回调入队，由主循环串行处理。TraderSession 在完整批次返回后发布不可变快照，空仓成功清空，失败保留旧值并标 stale。每类数据都有时间和错误标记。断线后整体过期，SDK 重连后重新认证查询。跨交易日登录时丢弃旧快照。

QueryScheduler 限制单个在途请求，发送流控 -2/-3 和查询超时按配置退避。旧请求号回调丢弃。查询失败不会终止整个会话，资金和持仓继续周期刷新。认证或登录失败退出，避免循环试密码。前置尚未连通时等待 SDK 重试。会话层 -10 表示响应无效，-11 表示超时，-12 表示批次校验或本地保存失败。

## 离线验证

tests/session.cpp 通过只暴露七个允许接口的模拟 API 驱动真实回调路径。测试使用独立的临时目录，不读取账户配置，不访问柜台或正式缓存。
