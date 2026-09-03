#pragma once
#include <chrono>
#include <cstddef>
#include <map>
#include <string>

// DolphinDB 中流表、DFS 表和订阅任务的逻辑名称。
// 这些名称会被 DDBInitializer 拼入服务端初始化脚本。
struct DDBSchemaConfig {
  std::string streamTable = "tick_stream", database = "dfs://market_tick",
              tickTable = "tick", subscription = "ctp_tick_to_dfs",
              minuteBarTable = "bar_1m", vpTable = "vp_1m",
              vpManifestTable = "vp_1m_manifest",
              footprintTable = "footprint_1m";
};
// 当前进程使用的临时 WAL 路径。首版不承诺跨进程重启恢复。
struct WalConfig {
  std::string path = "./flow/ddb_runtime.wal";
};
// DolphinDB 旁路的完整运行配置。
// batchSize 和 flushInterval 满足任一条件时，Writer 都会刷新当前批次。
struct DDBConfig {
  std::string host = "127.0.0.1", user = "admin", password = "123456";//默认密码未修改
  int port = 8848;
  std::size_t batchSize = 500;
  std::chrono::milliseconds flushInterval{100}, reconnectBackoff{1000};
  int retryCount = 3;
  std::size_t queueCapacity = 65536;
  DDBSchemaConfig schema;
  WalConfig wal;
};
// 从 account.local.txt 解析后的键值表中读取 ddb* 配置；缺失项保留默认值。
bool LoadDDBConfig(const std::map<std::string, std::string> &, DDBConfig &,
                   std::string &);
// 在启动线程前校验端口、容量、时间间隔和表名等基本约束。
bool ValidateDDBConfig(const DDBConfig &, std::string &);
