#include "DDBWriter.h"
#include <cstdio>
#include <iostream>
#ifdef CTP_HAS_DDB_API
#include <DolphinDB.h>
#endif
namespace {
// DolphinDB DATE 的底层值是从 1970-01-01 开始的天数。
// 这里使用纯整数算法，避免本地时区和夏令时影响交易日。
int DateDays(const char *text) {
  int y = 0, m = 0, d = 0;
  if (std::sscanf(text, "%4d%2d%2d", &y, &m, &d) != 3)
    return 0;
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int>(doe) - 719468;
}
} // namespace
struct DDBWriter::Client {
  // PImpl 隔离 DolphinDB SDK 类型，使无 SDK 的降级构建不依赖其头文件。
#ifdef CTP_HAS_DDB_API
  dolphindb::DBConnection connection;
#endif
};
DDBWriter::DDBWriter(const DDBConfig &c, CDataBuffer &b)
    : config_(c), buffer_(b), wal_(c.wal), client_(std::make_unique<Client>()),
      lastFlush_(std::chrono::steady_clock::now()) {
  batch_.reserve(c.batchSize);
}
DDBWriter::~DDBWriter() { stop(); }
bool DDBWriter::start() {
  bool expected = false;
  if (!running_.compare_exchange_strong(expected, true))
    return false;
  // WAL 打开失败不会阻止本地主链路；真正写失败时会体现在指标中。
  wal_.open();
  thread_ = std::thread(&DDBWriter::run, this);
  return true;
}
void DDBWriter::stop() {
  if (!running_.exchange(false))
    return;
  buffer_.NotifyConsumers();
  // 唤醒可能正在等待队列数据的 Writer，并等待尾批次处理完毕。
  if (thread_.joinable())
    thread_.join();
  wal_.close();
}
bool DDBWriter::connect() {
  bool ok = false;
#ifdef CTP_HAS_DDB_API
  try {
    ok = client_->connection.connect(config_.host, config_.port, config_.user,
                                     config_.password);
  } catch (...) {
    ok = false;
  }
#endif
  std::lock_guard<std::mutex> l(metricsMutex_);
  metrics_.connected = ok;
  if (ok)
    ++metrics_.reconnects;
  return ok;
}
void DDBWriter::disconnect() {
  std::lock_guard<std::mutex> l(metricsMutex_);
  metrics_.connected = false;
}
bool DDBWriter::reconnectWithBackoff() {
  if (connect())
    return true;
  std::this_thread::sleep_for(config_.reconnectBackoff);
  return false;
}
bool DDBWriter::appendToBatch(const MarketTick &t) {
  batch_.push_back(t);
  return batch_.size() >= config_.batchSize;
}
bool DDBWriter::shouldFlush(TimePoint now) const {
  return !batch_.empty() && (batch_.size() >= config_.batchSize ||
                             now - lastFlush_ >= config_.flushInterval);
}
bool DDBWriter::writeBatchToStream(const std::vector<MarketTick> &ticks) {
#ifdef CTP_HAS_DDB_API
  try {
    // 按 tick_stream 的固定列顺序构造 DolphinDB 列向量和内存表。
    const int n = static_cast<int>(ticks.size());
    std::vector<std::string> names = {
        "tickId",       "tradingDay", "actionDay",  "symbol",    "exchange",
        "eventTime",    "recvTime",   "lastPrice",  "volume",    "turnover",
        "openInterest", "bidPrice1",  "bidVolume1", "askPrice1", "askVolume1"};
    std::vector<dolphindb::ConstantSP> columns = {
        dolphindb::Util::createVector(dolphindb::DT_LONG, n),
        dolphindb::Util::createVector(dolphindb::DT_DATE, n),
        dolphindb::Util::createVector(dolphindb::DT_DATE, n),
        dolphindb::Util::createVector(dolphindb::DT_SYMBOL, n),
        dolphindb::Util::createVector(dolphindb::DT_SYMBOL, n),
        dolphindb::Util::createVector(dolphindb::DT_TIMESTAMP, n),
        dolphindb::Util::createVector(dolphindb::DT_TIMESTAMP, n),
        dolphindb::Util::createVector(dolphindb::DT_DOUBLE, n),
        dolphindb::Util::createVector(dolphindb::DT_LONG, n),
        dolphindb::Util::createVector(dolphindb::DT_DOUBLE, n),
        dolphindb::Util::createVector(dolphindb::DT_DOUBLE, n),
        dolphindb::Util::createVector(dolphindb::DT_DOUBLE, n),
        dolphindb::Util::createVector(dolphindb::DT_INT, n),
        dolphindb::Util::createVector(dolphindb::DT_DOUBLE, n),
        dolphindb::Util::createVector(dolphindb::DT_INT, n)};
    for (int i = 0; i < n; ++i) {
      const auto &t = ticks[i];
      columns[0]->setLong(i, static_cast<long long>(t.tickId));
      columns[1]->setInt(i, DateDays(t.tradingDay));
      columns[2]->setInt(i, DateDays(t.actionDay));
      columns[3]->setString(i, t.symbol);
      columns[4]->setString(i, t.exchange);
      columns[5]->setLong(i, t.eventTimeMs);
      columns[6]->setLong(i, t.recvTimeMs);
      columns[7]->setDouble(i, t.lastPrice);
      columns[8]->setLong(i, t.volume);
      columns[9]->setDouble(i, t.turnover);
      columns[10]->setDouble(i, t.openInterest);
      columns[11]->setDouble(i, t.bidPrice1);
      columns[12]->setInt(i, t.bidVolume1);
      columns[13]->setDouble(i, t.askPrice1);
      columns[14]->setInt(i, t.askVolume1);
    }
    auto table = dolphindb::Util::createTable(names, columns);
    // 一次 upload + 一次 tableInsert 完成整批写入，避免逐 tick 网络往返。
    client_->connection.upload("ctpTickBatch", table);
    client_->connection.run("tableInsert{" + config_.schema.streamTable +
                            "}(ctpTickBatch)");
    return true;
  } catch (...) {
    return false;
  }
#else
  (void)ticks;
  return false;
#endif
}
bool DDBWriter::flushBatch() {
  if (batch_.empty())
    return true;
  // 第一次正常写入加 retryCount 次重试；全部失败后才进入 WAL。
  for (int attempt = 0; attempt <= config_.retryCount; ++attempt) {
    bool connected;
    {
      std::lock_guard<std::mutex> l(metricsMutex_);
      connected = metrics_.connected;
    }
    if (!connected && !connect())
      continue;
    if (writeBatchToStream(batch_)) {
      std::lock_guard<std::mutex> l(metricsMutex_);
      ++metrics_.batchesWritten;
      metrics_.ticksWritten += batch_.size();
      batch_.clear();
      lastFlush_ = std::chrono::steady_clock::now();
      replayRuntimeWal();
      return true;
    }
    disconnect();
  }
  handleWriteFailure(batch_);
  batch_.clear();
  lastFlush_ = std::chrono::steady_clock::now();
  return false;
}
void DDBWriter::handleWriteFailure(const std::vector<MarketTick> &ticks) {
  {
    std::lock_guard<std::mutex> l(metricsMutex_);
    ++metrics_.writeFailures;
  }
  RecordDdbFailure();
  wal_.appendBatch(ticks);
  SetWalMetrics(wal_.metrics());
}
void DDBWriter::replayRuntimeWal() {
  std::vector<MarketTick> pending;
  bool readAny = false;
  bool failed = false;
  while (wal_.readNextBatch(pending)) {
    readAny = true;
    if (!writeBatchToStream(pending)) {
      failed = true;
      break;
    }
    // 只有服务端确认写入后才确认 WAL 记录，保证至少一次交付语义。
    wal_.acknowledgeBatch();
    pending.clear();
  }
  if (readAny && !failed)
    wal_.resetRuntimeWal();
  SetWalMetrics(wal_.metrics());
}
DDBWriterMetrics DDBWriter::metrics() const {
  std::lock_guard<std::mutex> l(metricsMutex_);
  return metrics_;
}
void DDBWriter::run() {
  // 本线程是 ddbTickQueue 的唯一消费者，满足 SPSC 的单消费者约束。
  connect();
  auto lastReconnect = std::chrono::steady_clock::now();
  MarketTick tick;
  for (;;) {
    bool consumed = false;
    while (buffer_.TryPopDdbTick(tick)) {
      appendToBatch(tick);
      consumed = true;
      if (batch_.size() >= config_.batchSize)
        flushBatch();
    }
    const auto now = std::chrono::steady_clock::now();
    if (shouldFlush(now))
      flushBatch();
    bool connected;
    {
      std::lock_guard<std::mutex> l(metricsMutex_);
      connected = metrics_.connected;
    }
    // 即使没有新 tick，也按退避间隔重连并主动回放故障期间的数据。
    if (!connected && now - lastReconnect >= config_.reconnectBackoff) {
      lastReconnect = now;
      if (connect())
        replayRuntimeWal();
    }
    SetQueueMetrics(buffer_.GetQueueMetrics());
    SetDDBWriterMetrics(metrics());
    if (!running_.load() && !consumed)
      break;
    if (!consumed)
      buffer_.WaitForData(std::chrono::milliseconds(10));
  }
  flushBatch();
}
