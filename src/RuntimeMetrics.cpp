#include "RuntimeMetrics.h"
#include <atomic>
#include <mutex>
namespace {
std::atomic<std::uint64_t> rejected{0}, strategyDrops{0}, ddbDrops{0},
    ddbFailures{0};
std::mutex mutex;
QueueMetrics queues;
DDBWriterMetrics ddb;
WalMetrics wal;
} // namespace
PipelineMetrics SnapshotPipelineMetrics() {
  std::lock_guard<std::mutex> lock(mutex);
  PipelineMetrics r{queues, ddb, wal, rejected.load()};
  return r;
}
void SetQueueMetrics(const QueueMetrics &v) {
  std::lock_guard<std::mutex> lock(mutex);
  queues = v;
}
void SetDDBWriterMetrics(const DDBWriterMetrics &v) {
  std::lock_guard<std::mutex> lock(mutex);
  ddb = v;
}
void SetWalMetrics(const WalMetrics &v) {
  std::lock_guard<std::mutex> lock(mutex);
  wal = v;
}
void RecordRejectedTick(TickRejectReason) { rejected.fetch_add(1); }
void RecordStrategyQueueDrop() { strategyDrops.fetch_add(1); }
void RecordDdbQueueDrop() { ddbDrops.fetch_add(1); }
void RecordDdbFailure() { ddbFailures.fetch_add(1); }
