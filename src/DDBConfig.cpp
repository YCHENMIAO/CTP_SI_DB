#include "DDBConfig.h"
#include <charconv>
namespace {
// std::from_chars 不抛异常，适合在启动配置阶段给出统一错误信息。
template <class T>
bool Parse(const std::map<std::string, std::string> &v, const char *k, T &o) {
  auto i = v.find(k);
  if (i == v.end())
    return true;
  auto r =
      std::from_chars(i->second.data(), i->second.data() + i->second.size(), o);
  return r.ec == std::errc{};
}
} // namespace
bool LoadDDBConfig(const std::map<std::string, std::string> &v, DDBConfig &c,
                   std::string &e) {
  // 字符串配置直接覆盖默认值；密码只保存，不在日志中输出。
  auto text = [&](const char *k, std::string &o) {
    auto i = v.find(k);
    if (i != v.end())
      o = i->second;
  };
  text("ddbHost", c.host);
  text("ddbUser", c.user);
  text("ddbPassword", c.password);
  text("ddbWalPath", c.wal.path);
  text("ddbStreamTable", c.schema.streamTable);
  text("ddbDatabase", c.schema.database);
  text("ddbTickTable", c.schema.tickTable);
  text("ddbMinuteBarTable", c.schema.minuteBarTable);
  text("ddbVpTable", c.schema.vpTable);
  text("ddbVpManifestTable", c.schema.vpManifestTable);
  text("ddbFootprintTable", c.schema.footprintTable);
  text("ddbSubscription", c.schema.subscription);
  // chrono duration 不能直接交给 from_chars，先解析为毫秒整数。
  long long flush = c.flushInterval.count(),
            backoff = c.reconnectBackoff.count();
  if (!Parse(v, "ddbPort", c.port) || !Parse(v, "ddbBatchSize", c.batchSize) ||
      !Parse(v, "ddbQueueCapacity", c.queueCapacity) ||
      !Parse(v, "ddbRetryCount", c.retryCount) ||
      !Parse(v, "ddbFlushIntervalMs", flush) ||
      !Parse(v, "ddbReconnectBackoffMs", backoff)) {
    e = "DolphinDB numeric configuration is invalid";
    return false;
  }
  c.flushInterval = std::chrono::milliseconds(flush);
  c.reconnectBackoff = std::chrono::milliseconds(backoff);
  return ValidateDDBConfig(c, e);
}
bool ValidateDDBConfig(const DDBConfig &c, std::string &e) {
  // 拒绝会造成空批次、忙循环或无效 DolphinDB 对象名的配置。
  if (c.host.empty() || c.port <= 0 || c.port > 65535 || c.batchSize == 0 ||
      c.queueCapacity < 2 || c.retryCount < 0 ||
      c.flushInterval.count() <= 0 || c.reconnectBackoff.count() <= 0 ||
      c.schema.streamTable.empty() ||
      c.schema.database.empty() || c.schema.tickTable.empty() ||
      c.schema.minuteBarTable.empty() || c.schema.vpTable.empty() ||
      c.schema.vpManifestTable.empty() || c.schema.footprintTable.empty()) {
    e = "DolphinDB configuration is outside valid bounds";
    return false;
  }
  return true;
}
