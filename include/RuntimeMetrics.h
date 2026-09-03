#pragma once
#include "MarketTick.h"
#include <cstdint>

struct QueueMetrics {
  std::uint64_t strategyEnqueued = 0, strategyDropped = 0, ddbEnqueued = 0,
                ddbDropped = 0, strategyDepth = 0, ddbDepth = 0;
};
struct DDBWriterMetrics {
  std::uint64_t batchesWritten = 0, ticksWritten = 0, writeFailures = 0,
                reconnects = 0;
  bool connected = false;
};
struct WalMetrics {
  std::uint64_t batchesAppended = 0, ticksPending = 0, corruptRecords = 0;
};
struct PipelineMetrics {
  QueueMetrics queues;
  DDBWriterMetrics ddb;
  WalMetrics wal;
  std::uint64_t rejectedTicks = 0;
};
PipelineMetrics SnapshotPipelineMetrics();
void SetQueueMetrics(const QueueMetrics &);
void SetDDBWriterMetrics(const DDBWriterMetrics &);
void SetWalMetrics(const WalMetrics &);
void RecordRejectedTick(TickRejectReason);
void RecordStrategyQueueDrop();
void RecordDdbQueueDrop();
void RecordDdbFailure();
