#pragma once
#include "DDBConfig.h"
#include <string>

struct DDBInitResult {
  // available 只代表初始化脚本本次执行成功；失败不会阻止 CTP 主链路启动。
  bool available = false;
  // false 表示服务端对象存在但结构不兼容，Writer 不应继续写入。
  bool writerEnabled = true;
  std::string error;
};
// 仅在程序启动阶段使用，负责幂等创建流表、月度 TSDB 表和落库订阅。
class DDBInitializer {
public:
  explicit DDBInitializer(const DDBConfig &);
  DDBInitResult initialize();
  bool connect();
  bool ensureStreamTable();
  bool ensureDfsDatabase();
  bool ensureDfsTickTable();
  bool validateStreamSchema();
  bool validateDfsSchema();
  bool ensurePersistenceSubscription();
  bool isSubscriptionRunning();
  bool restartSubscription();
  // 生成一次性提交给 DolphinDB 服务端的多行脚本，便于日志定位具体行号。
  std::string buildInitializationScript() const;

private:
  DDBConfig config_;
  bool connected_ = false;
  bool writerEnabled_ = true;
  std::string error_;
};
