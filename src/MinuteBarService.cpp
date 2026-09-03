#include "MinuteBarService.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <sstream>

#ifdef CTP_HAS_DDB_API
#include <DolphinDB.h>
#endif

struct MinuteBarService::Client {
#ifdef CTP_HAS_DDB_API
  dolphindb::DBConnection connection;
#endif
  bool connected = false;
};

MinuteBarService::MinuteBarService(const DDBConfig &config,
                                   MarketDataViewService &marketData)
    : config_(config), marketData_(marketData),
      client_(std::make_unique<Client>()) {}

MinuteBarService::~MinuteBarService() { stop(); }

bool MinuteBarService::start() {
  if (running_.exchange(true))
    return true;
  thread_ = std::thread(&MinuteBarService::run, this);
  return true;
}

void MinuteBarService::stop() {
  if (!running_.exchange(false))
    return;
  condition_.notify_all();
  if (thread_.joinable())
    thread_.join();
}

std::size_t MinuteBarService::tickRequestLimit(std::size_t barLimit) {
  return std::min<std::size_t>(50'000,
                               std::max<std::size_t>(5'000, barLimit * 20));
}

void MinuteBarService::requestBars(const std::string &symbol,
                                   std::size_t limit) {
  if (symbol.empty() || limit == 0)
    return;
  // Raw ticks are only used for the current/unconfirmed tail.
  marketData_.requestTicks(symbol, tickRequestLimit(limit));
  std::lock_guard lock(mutex_);
  CacheEntry &entry = cache_[symbol];
  const auto now = std::chrono::steady_clock::now();
  if (entry.loading || (entry.requestedLimit >= limit && now < entry.nextQuery))
    return;
  entry.loading = true;
  entry.requestedLimit = std::max(entry.requestedLimit, limit);
  requests_.push_back({symbol, entry.requestedLimit});
  condition_.notify_one();
}

std::vector<MinuteBar>
MinuteBarService::aggregate(const std::vector<MarketTick> &ticks,
                            std::size_t limit) {
  std::map<std::int64_t, MinuteBarAggregator> buckets;
  for (const auto &tick : ticks) {
    const auto start = MinuteStart(tick.eventTimeMs);
    buckets.try_emplace(start, start).first->second.add(tick);
  }

  std::vector<MinuteBar> result;
  const std::size_t skip = buckets.size() > limit ? buckets.size() - limit : 0;
  std::size_t index = 0;
  for (const auto &[start, aggregator] : buckets) {
    if (index++ < skip)
      continue;
    MinuteBar bar = aggregator.bar();
    bar.state = std::next(buckets.find(start)) == buckets.end()
                    ? MinuteBarState::Provisional
                    : MinuteBarState::PendingConfirmation;
    result.push_back(std::move(bar));
  }
  return result;
}

MinuteBarSnapshot MinuteBarService::getSnapshot(const std::string &symbol,
                                                std::size_t limit) const {
  const auto ticks = marketData_.getSnapshot(symbol, tickRequestLimit(limit));
  auto local = aggregate(ticks.ticks, limit);
  CacheEntry cached;
  {
    std::lock_guard lock(mutex_);
    const auto found = cache_.find(symbol);
    if (found != cache_.end())
      cached = found->second;
  }

  std::map<std::int64_t, MinuteBar> merged;
  for (MinuteBar bar : cached.history) {
    bar.state = MinuteBarState::Confirmed;
    merged[bar.barStartMs] = std::move(bar);
  }
  std::size_t mismatches = 0;
  for (MinuteBar bar : local) {
    const auto confirmed = merged.find(bar.barStartMs);
    if (confirmed != merged.end()) {
      if (confirmed->second.firstKey != bar.firstKey ||
          confirmed->second.lastKey != bar.lastKey)
        ++mismatches;
      continue; // Never mix fields: the complete confirmed record wins.
    }
    merged[bar.barStartMs] = std::move(bar);
  }

  MinuteBarSnapshot result;
  result.symbol = symbol;
  result.requestedLimit = limit;
  result.reconciliationMismatches = mismatches;
  const std::size_t skip = merged.size() > limit ? merged.size() - limit : 0;
  std::size_t index = 0;
  for (auto &[start, bar] : merged)
    if (index++ >= skip)
      result.bars.push_back(std::move(bar));
  result.error = cached.error;
  result.status = cached.loading
                      ? ViewDataStatus::Loading
                      : !cached.error.empty()
                            ? (result.bars.empty() ? ViewDataStatus::Error
                                                   : ViewDataStatus::Partial)
                            : !cached.history.empty() ? ViewDataStatus::Ready
                                                      : ticks.status;
  return result;
}

void MinuteBarService::run() {
  while (running_) {
    Request request;
    {
      std::unique_lock lock(mutex_);
      condition_.wait(lock,
                      [&] { return !running_ || !requests_.empty(); });
      if (!running_)
        break;
      request = std::move(requests_.front());
      requests_.pop_front();
    }
    std::vector<MinuteBar> history;
    std::string error;
    const bool success = queryBars(request, history, error);
    std::lock_guard lock(mutex_);
    CacheEntry &entry = cache_[request.symbol];
    entry.loading = false;
    if (success) {
      entry.history = std::move(history);
      entry.error.clear();
      // Poll the authoritative tail so a pending local candle is replaced
      // shortly after the reconciler commits it.
      entry.nextQuery = std::chrono::steady_clock::now() +
                        std::chrono::seconds(1);
    } else {
      entry.error = std::move(error);
      entry.nextQuery = std::chrono::steady_clock::now() +
                        config_.reconnectBackoff;
    }
  }
}

bool MinuteBarService::queryBars(const Request &request,
                                 std::vector<MinuteBar> &output,
                                 std::string &error) {
#ifdef CTP_HAS_DDB_API
  try {
    if (!std::all_of(request.symbol.begin(), request.symbol.end(),
                     [](unsigned char c) {
                       return std::isalnum(c) || c == '_' || c == '.' ||
                              c == '-';
                     })) {
      error = "invalid symbol";
      return false;
    }
    if (!client_->connected)
      client_->connected = client_->connection.connect(
          config_.host, config_.port, config_.user, config_.password);
    if (!client_->connected) {
      error = "DolphinDB connection failed";
      return false;
    }
    std::ostringstream query;
    query << "select top " << request.limit
          << " tradingDay,symbol,exchange,barStart,open,high,low,close,"
             "cumVolume,cumTurnover,openInterest,tickCount,firstEventTime,"
             "firstRecvTime,firstTickId,lastEventTime,lastRecvTime,lastTickId "
             "from loadTable(\""
          << config_.schema.database << "\",`" << config_.schema.minuteBarTable
          << ") where symbol=`" << request.symbol
          << " order by barStart desc";
    auto table = client_->connection.run(query.str());
    if (table->getForm() != dolphindb::DF_TABLE || table->columns() != 18) {
      error = "Unexpected DolphinDB bar_1m query schema";
      return false;
    }
    const dolphindb::DATA_TYPE expected[] = {
        dolphindb::DT_DATE,      dolphindb::DT_SYMBOL,    dolphindb::DT_SYMBOL,
        dolphindb::DT_TIMESTAMP, dolphindb::DT_DOUBLE,    dolphindb::DT_DOUBLE,
        dolphindb::DT_DOUBLE,    dolphindb::DT_DOUBLE,    dolphindb::DT_LONG,
        dolphindb::DT_DOUBLE,    dolphindb::DT_DOUBLE,    dolphindb::DT_LONG,
        dolphindb::DT_TIMESTAMP, dolphindb::DT_TIMESTAMP, dolphindb::DT_LONG,
        dolphindb::DT_TIMESTAMP, dolphindb::DT_TIMESTAMP, dolphindb::DT_LONG};
    for (int column = 0; column < 18; ++column) {
      if (table->getColumn(column)->getType() != expected[column]) {
        error = "Unexpected DolphinDB bar_1m column type";
        return false;
      }
    }
    output.reserve(table->rows());
    for (int row = table->rows() - 1; row >= 0; --row) {
      MinuteBar bar;
      bar.initialized = true;
      bar.state = MinuteBarState::Confirmed;
      bar.tradingDay = table->getColumn(0)->getString(row);
      bar.tradingDay.erase(
          std::remove_if(bar.tradingDay.begin(), bar.tradingDay.end(),
                         [](unsigned char c) { return !std::isdigit(c); }),
          bar.tradingDay.end());
      bar.symbol = table->getColumn(1)->getString(row);
      bar.exchange = table->getColumn(2)->getString(row);
      bar.barStartMs = table->getColumn(3)->getLong(row);
      bar.open = table->getColumn(4)->getDouble(row);
      bar.high = table->getColumn(5)->getDouble(row);
      bar.low = table->getColumn(6)->getDouble(row);
      bar.close = table->getColumn(7)->getDouble(row);
      bar.cumVolume = table->getColumn(8)->getLong(row);
      bar.cumTurnover = table->getColumn(9)->getDouble(row);
      bar.openInterest = table->getColumn(10)->getDouble(row);
      bar.tickCount = table->getColumn(11)->getLong(row);
      bar.firstKey = {table->getColumn(12)->getLong(row),
                      table->getColumn(13)->getLong(row),
                      static_cast<TickId>(table->getColumn(14)->getLong(row))};
      bar.lastKey = {table->getColumn(15)->getLong(row),
                     table->getColumn(16)->getLong(row),
                     static_cast<TickId>(table->getColumn(17)->getLong(row))};
      if (bar.firstKey <= bar.lastKey &&
          MinuteStart(bar.firstKey.eventTimeMs) == bar.barStartMs &&
          MinuteStart(bar.lastKey.eventTimeMs) == bar.barStartMs)
        output.push_back(std::move(bar));
    }
    return true;
  } catch (const std::exception &exception) {
    client_->connected = false;
    error = exception.what();
    return false;
  }
#else
  (void)request;
  (void)output;
  error = "DolphinDB C++ SDK was not found at build time";
  return false;
#endif
}
