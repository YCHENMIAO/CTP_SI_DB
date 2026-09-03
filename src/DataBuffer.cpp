#include "DataBuffer.h"
#include <algorithm>
CDataBuffer::CDataBuffer(std::size_t history, std::size_t strategyCapacity,
                         std::size_t ddbCapacity)
    : m_maxTickCount(std::max<std::size_t>(history, 1)),
      strategyQueue_(std::max<std::size_t>(strategyCapacity, 1)),
      ddbQueue_(std::max<std::size_t>(ddbCapacity, 1)) {}
bool CDataBuffer::EnqueueStrategyTick(const MarketTick &t,
                                      std::chrono::microseconds b) {
  if (strategyQueue_.pushFor(t, b)) {
    strategyEnqueued_.fetch_add(1);
    NotifyConsumers();
    return true;
  }
  strategyDropped_.fetch_add(1);
  return false;
}
bool CDataBuffer::EnqueueDdbTick(const MarketTick &t) {
  if (ddbQueue_.tryPush(t)) {
    ddbEnqueued_.fetch_add(1);
    NotifyConsumers();
    return true;
  }
  ddbDropped_.fetch_add(1);
  return false;
}
bool CDataBuffer::TryPopStrategyTick(MarketTick &t) {
  return strategyQueue_.tryPop(t);
}
bool CDataBuffer::TryPopDdbTick(MarketTick &t) { return ddbQueue_.tryPop(t); }
void CDataBuffer::PublishTick(const MarketTick &t) {
  std::lock_guard<std::mutex> lock(m_lockBuffer);
  auto &b = m_mapBuffer[t.symbol];
  b.stLastTick = t;
  b.vctTickSeries.push_back(t);
  if (b.vctTickSeries.size() > m_maxTickCount)
    b.vctTickSeries.pop_front();
}
bool CDataBuffer::GetLatestTick(std::string_view s, MarketTick &t) const {
  std::lock_guard<std::mutex> lock(m_lockBuffer);
  auto it = m_mapBuffer.find(std::string(s));
  if (it == m_mapBuffer.end())
    return false;
  t = it->second.stLastTick;
  return true;
}
bool CDataBuffer::GetRecentTicks(std::string_view s, std::size_t n,
                                 std::vector<MarketTick> &out) const {
  std::lock_guard<std::mutex> lock(m_lockBuffer);
  auto it = m_mapBuffer.find(std::string(s));
  if (it == m_mapBuffer.end())
    return false;
  auto &v = it->second.vctTickSeries;
  auto count = std::min(n, v.size());
  out.assign(v.end() - static_cast<std::ptrdiff_t>(count), v.end());
  return true;
}
QueueMetrics CDataBuffer::GetQueueMetrics() const {
  QueueMetrics q;
  q.strategyEnqueued = strategyEnqueued_.load();
  q.strategyDropped = strategyDropped_.load();
  q.ddbEnqueued = ddbEnqueued_.load();
  q.ddbDropped = ddbDropped_.load();
  q.strategyDepth = strategyQueue_.approximateSize();
  q.ddbDepth = ddbQueue_.approximateSize();
  return q;
}
void CDataBuffer::NotifyConsumers() { waitCondition_.notify_all(); }
void CDataBuffer::RequestStop() {
  stopRequested_.store(true);
  NotifyConsumers();
}
bool CDataBuffer::StopRequested() const { return stopRequested_.load(); }
void CDataBuffer::WaitForData(std::chrono::milliseconds timeout) {
  std::unique_lock<std::mutex> lock(waitMutex_);
  waitCondition_.wait_for(lock, timeout);
}
