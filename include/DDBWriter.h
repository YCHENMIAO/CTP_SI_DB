#pragma once
#include "DDBConfig.h"
#include "DataBuffer.h"
#include "RuntimeMetrics.h"
#include "TickWal.h"
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <vector>

// ddbTickQueue 的唯一消费者。
// 所有网络连接、数据类型转换、重试和 WAL I/O 都发生在独立线程，绝不阻塞 CTP
// 回调。
class DDBWriter {
public:
  using TimePoint = std::chrono::steady_clock::time_point;
  DDBWriter(const DDBConfig &, CDataBuffer &);
  ~DDBWriter();
  bool start();
  void stop();
  void run();
  bool connect();
  void disconnect();
  bool reconnectWithBackoff();
  // 返回 true 表示批次已经达到 batchSize，应立即刷新。
  bool appendToBatch(const MarketTick &);
  bool shouldFlush(TimePoint) const;
  bool flushBatch();
  bool writeBatchToStream(const std::vector<MarketTick> &);
  void handleWriteFailure(const std::vector<MarketTick> &);
  // 连接恢复后按写入顺序回放本进程产生的 WAL 批次。
  void replayRuntimeWal();
  DDBWriterMetrics metrics() const;

private:
  struct Client;
  DDBConfig config_;
  CDataBuffer &buffer_; // 非拥有引用；生命周期由 main.cpp 保证。
  TickWal wal_;
  std::unique_ptr<Client> client_;
  std::atomic<bool> running_{false};
  std::thread thread_;
  std::vector<MarketTick> batch_; // 启动前 reserve，消费路径不反复扩容。
  TimePoint lastFlush_;
  mutable std::mutex metricsMutex_;
  DDBWriterMetrics metrics_;
};
