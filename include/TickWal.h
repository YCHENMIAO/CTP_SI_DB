#pragma once
#include "DDBConfig.h"
#include "MarketTick.h"
#include "RuntimeMetrics.h"
#include <cstddef>
#include <fstream>
#include <mutex>
#include <vector>
// DolphinDB 连续重试仍失败时使用的进程内降级日志。
// 每条记录包含版本、长度和校验和，用于拒绝部分写入或损坏记录。
class TickWal {
public:
  explicit TickWal(const WalConfig &);
  ~TickWal();
  bool open();
  bool appendBatch(const std::vector<MarketTick> &);
  bool readNextBatch(std::vector<MarketTick> &);
  // 仅在对应批次成功写入 tick_stream 后推进内存读取位置。
  void acknowledgeBatch();
  void resetRuntimeWal();
  void close();
  WalMetrics metrics() const;

private:
  WalConfig config_;
  mutable std::mutex mutex_;
  std::fstream file_;
  std::streampos readPosition_{0}; // 下一条待回放记录的起点。
  std::streampos nextPosition_{0}; // 当前记录成功解析后的终点。
  WalMetrics metrics_;
};
