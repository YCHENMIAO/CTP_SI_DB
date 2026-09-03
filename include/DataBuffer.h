#ifndef DATA_BUFFER_H
#define DATA_BUFFER_H

#include "MarketTick.h"
#include "RuntimeMetrics.h"
#include "SpscRingBuffer.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

struct BufferInfo {
  MarketTick stLastTick{};
  std::deque<MarketTick> vctTickSeries;
};

class CDataBuffer {
public:
  // 创建行情缓存；maxTickCount 表示每个合约最多保留的最近 tick 数，默认 1000。
  explicit CDataBuffer(std::size_t historyLimit = 10000,
                       std::size_t strategyQueueCapacity = 65536,
                       std::size_t ddbQueueCapacity = 65536);
  bool EnqueueStrategyTick(const MarketTick &, std::chrono::microseconds);
  bool EnqueueDdbTick(const MarketTick &);
  bool TryPopStrategyTick(MarketTick &);
  bool TryPopDdbTick(MarketTick &);
  void PublishTick(const MarketTick &);
  bool GetLatestTick(std::string_view, MarketTick &) const;
  bool GetRecentTicks(std::string_view, std::size_t,
                      std::vector<MarketTick> &) const;
  QueueMetrics GetQueueMetrics() const;
  void NotifyConsumers();
  void RequestStop();
  bool StopRequested() const;
  void WaitForData(std::chrono::milliseconds);

private:
  std::map<std::string, BufferInfo> m_mapBuffer;
  mutable std::mutex m_lockBuffer;
  std::size_t m_maxTickCount;
  SpscRingBuffer<MarketTick> strategyQueue_;
  SpscRingBuffer<MarketTick> ddbQueue_;
  std::atomic<std::uint64_t> strategyEnqueued_{0}, strategyDropped_{0},
      ddbEnqueued_{0}, ddbDropped_{0};
  std::atomic<bool> stopRequested_{false};
  std::mutex waitMutex_;
  std::condition_variable waitCondition_;
};

#endif
