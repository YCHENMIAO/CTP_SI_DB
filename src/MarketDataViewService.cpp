#include "MarketDataViewService.h"

#include "DataBuffer.h"
#include "MinuteBar.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_map>

#ifdef CTP_HAS_DDB_API
#include <DolphinDB.h>
#endif

namespace {
bool TickLess(const MarketTick &a, const MarketTick &b) {
  return MakeTickOrderKey(a) < MakeTickOrderKey(b);
}

bool ValidSymbol(const std::string &symbol) {
  return !symbol.empty() &&
         std::all_of(symbol.begin(), symbol.end(), [](unsigned char c) {
           return std::isalnum(c) || c == '_' || c == '.' || c == '-';
         });
}

void ShiftMonth(int &year, int &month, int delta) {
  int value = year * 12 + month - 1 + delta;
  year = value / 12;
  month = value % 12 + 1;
}

void FormatDateDays(int days, char (&out)[9]) {
  days += 719468;
  const int era = (days >= 0 ? days : days - 146096) / 146097;
  const unsigned doe = static_cast<unsigned>(days - era * 146097);
  const unsigned yoe =
      (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int year = static_cast<int>(yoe) + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned day = doy - (153 * mp + 2) / 5 + 1;
  const unsigned month = mp + (mp < 10 ? 3 : -9);
  year += month <= 2;
  year = std::clamp(year, 0, 9999);
  const int monthValue = std::clamp(static_cast<int>(month), 1, 12);
  const int dayValue = std::clamp(static_cast<int>(day), 1, 31);
  out[0] = static_cast<char>('0' + year / 1000);
  out[1] = static_cast<char>('0' + year / 100 % 10);
  out[2] = static_cast<char>('0' + year / 10 % 10);
  out[3] = static_cast<char>('0' + year % 10);
  out[4] = static_cast<char>('0' + monthValue / 10);
  out[5] = static_cast<char>('0' + monthValue % 10);
  out[6] = static_cast<char>('0' + dayValue / 10);
  out[7] = static_cast<char>('0' + dayValue % 10);
  out[8] = '\0';
}
} // namespace

struct MarketDataViewService::Client {
#ifdef CTP_HAS_DDB_API
  dolphindb::DBConnection connection;
#endif
};

MarketDataViewService::MarketDataViewService(const DDBConfig &config,
                                             CDataBuffer &buffer)
    : config_(config), buffer_(buffer), client_(std::make_unique<Client>()) {}
MarketDataViewService::~MarketDataViewService() { stop(); }

bool MarketDataViewService::start() {
  bool expected = false;
  if (!running_.compare_exchange_strong(expected, true))
    return false;
  thread_ = std::thread(&MarketDataViewService::run, this);
  return true;
}

void MarketDataViewService::stop() {
  if (!running_.exchange(false))
    return;
  condition_.notify_all();
  if (thread_.joinable())
    thread_.join();
}

void MarketDataViewService::requestTicks(const std::string &symbol,
                                         std::size_t limit) {
  if (symbol.empty() || limit == 0)
    return;
  std::vector<MarketTick> live;
  buffer_.GetRecentTicks(symbol, limit, live);
  if (live.size() >= limit)
    return;
  std::lock_guard<std::mutex> lock(mutex_);
  auto &entry = cache_[symbol];
  entry.requestedLimit = std::max(entry.requestedLimit, limit);
  if (entry.history.size() >= limit || entry.loading || entry.exhausted ||
      std::chrono::steady_clock::now() < entry.nextRetry)
    return;
  entry.loading = true;
  entry.error.clear();
  requests_.push_back({symbol, entry.requestedLimit});
  condition_.notify_one();
}

MarketDataSnapshot
MarketDataViewService::getSnapshot(const std::string &symbol,
                                   std::size_t limit) const {
  MarketDataSnapshot result;
  result.symbol = symbol;
  result.requestedLimit = limit;
  std::vector<MarketTick> live;
  if (!symbol.empty())
    buffer_.GetRecentTicks(symbol, limit, live);
  std::vector<MarketTick> history;
  bool loading = false, exhausted = false;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = cache_.find(symbol);
    if (it != cache_.end()) {
      history = it->second.history;
      loading = it->second.loading;
      exhausted = it->second.exhausted;
      result.error = it->second.error;
    }
  }
  result.ticks = mergeTicks(history, live, limit);
  std::set<TickId> liveIds;
  for (const auto &tick : live)
    liveIds.insert(tick.tickId);
  for (const auto &tick : result.ticks) {
    if (liveIds.count(tick.tickId))
      ++result.liveCount;
    else
      ++result.historyCount;
  }
  if (!result.error.empty())
    result.status = ViewDataStatus::Error;
  else if (loading)
    result.status = ViewDataStatus::Loading;
  else if (result.ticks.size() >= limit)
    result.status = ViewDataStatus::Ready;
  else if (exhausted)
    result.status = ViewDataStatus::Partial;
  else
    result.status = ViewDataStatus::LiveOnly;
  return result;
}

std::vector<MarketTick> MarketDataViewService::mergeTicks(
    const std::vector<MarketTick> &history, const std::vector<MarketTick> &live,
    std::size_t limit) {
  std::unordered_map<TickId, MarketTick> unique;
  unique.reserve(history.size() + live.size());
  for (const auto &tick : history)
    unique[tick.tickId] = tick;
  for (const auto &tick : live)
    unique[tick.tickId] = tick;
  std::vector<MarketTick> merged;
  merged.reserve(unique.size());
  for (const auto &[id, tick] : unique)
    merged.push_back(tick);
  std::sort(merged.begin(), merged.end(), TickLess);
  if (merged.size() > limit)
    merged.erase(merged.begin(), merged.end() - static_cast<std::ptrdiff_t>(limit));
  return merged;
}

bool MarketDataViewService::connect() {
#ifdef CTP_HAS_DDB_API
  try {
    connected_ = client_->connection.connect(config_.host, config_.port,
                                              config_.user, config_.password);
  } catch (...) {
    connected_ = false;
  }
#else
  connected_ = false;
#endif
  return connected_;
}

bool MarketDataViewService::queryRange(const std::string &symbol, int startYear,
                                       int startMonth, int endYear, int endMonth,
                                       std::size_t limit,
                                       std::vector<MarketTick> &output,
                                       std::string &error) {
#ifdef CTP_HAS_DDB_API
  if (!ValidSymbol(symbol)) {
    error = "Invalid contract symbol";
    return false;
  }
  try {
    if (!connected_ && !connect()) {
      error = "Unable to connect to DolphinDB";
      return false;
    }
    char start[16]{}, end[16]{};
    std::snprintf(start, sizeof(start), "%04d.%02d.01", startYear, startMonth);
    std::snprintf(end, sizeof(end), "%04d.%02d.01", endYear, endMonth);
    std::ostringstream sql;
    sql << "select top " << limit
        << " tickId,tradingDay,actionDay,symbol,exchange,eventTime,recvTime,"
           "lastPrice,volume,turnover,openInterest,bidPrice1,bidVolume1,"
           "askPrice1,askVolume1 from loadTable(\""
        << config_.schema.database << "\",`" << config_.schema.tickTable
        << ") where tradingDay >= " << start << " and tradingDay < " << end
        << " and symbol=`" << symbol
        << " order by eventTime desc,recvTime desc,tickId desc";
    auto table = client_->connection.run(sql.str());
    if (table->getForm() != dolphindb::DF_TABLE || table->columns() != 15) {
      error = "Unexpected DolphinDB tick query schema";
      return false;
    }
    const dolphindb::DATA_TYPE expectedTypes[] = {
        dolphindb::DT_LONG,      dolphindb::DT_DATE,
        dolphindb::DT_DATE,      dolphindb::DT_SYMBOL,
        dolphindb::DT_SYMBOL,    dolphindb::DT_TIMESTAMP,
        dolphindb::DT_TIMESTAMP, dolphindb::DT_DOUBLE,
        dolphindb::DT_LONG,      dolphindb::DT_DOUBLE,
        dolphindb::DT_DOUBLE,    dolphindb::DT_DOUBLE,
        dolphindb::DT_INT,       dolphindb::DT_DOUBLE,
        dolphindb::DT_INT};
    for (int column = 0; column < 15; ++column) {
      if (table->getColumn(column)->getType() != expectedTypes[column]) {
        error = "Unexpected DolphinDB tick column type at index " +
                std::to_string(column);
        return false;
      }
    }
    for (dolphindb::INDEX row = 0; row < table->rows(); ++row) {
      MarketTick tick{};
      tick.tickId = static_cast<TickId>(table->getColumn(0)->getLong(row));
      FormatDateDays(table->getColumn(1)->getInt(row), tick.tradingDay);
      FormatDateDays(table->getColumn(2)->getInt(row), tick.actionDay);
      std::snprintf(tick.symbol, sizeof(tick.symbol), "%s",
                    table->getColumn(3)->getString(row).c_str());
      std::snprintf(tick.exchange, sizeof(tick.exchange), "%s",
                    table->getColumn(4)->getString(row).c_str());
      tick.eventTimeMs = table->getColumn(5)->getLong(row);
      tick.recvTimeMs = table->getColumn(6)->getLong(row);
      tick.lastPrice = table->getColumn(7)->getDouble(row);
      tick.volume = table->getColumn(8)->getLong(row);
      tick.turnover = table->getColumn(9)->getDouble(row);
      tick.openInterest = table->getColumn(10)->getDouble(row);
      tick.bidPrice1 = table->getColumn(11)->getDouble(row);
      tick.bidVolume1 = table->getColumn(12)->getInt(row);
      tick.askPrice1 = table->getColumn(13)->getDouble(row);
      tick.askVolume1 = table->getColumn(14)->getInt(row);
      if (tick.tickId != 0 && tick.symbol[0] != '\0' && tick.eventTimeMs > 0)
        output.push_back(tick);
    }
    return true;
  } catch (const std::exception &e) {
    connected_ = false;
    error = e.what();
    return false;
  }
#else
  (void)symbol; (void)startYear; (void)startMonth; (void)endYear;
  (void)endMonth; (void)limit; (void)output;
  error = "DolphinDB C++ SDK was not found at build time";
  return false;
#endif
}

void MarketDataViewService::loadHistory(const Request &request) {
  std::vector<MarketTick> loaded;
  std::string error;
  bool exhausted = false;
  std::time_t now = std::time(nullptr);
  std::tm local{};
  localtime_r(&now, &local);
  int endYear = local.tm_year + 1900, endMonth = local.tm_mon + 1;
  ShiftMonth(endYear, endMonth, 1);
  while (loaded.size() < request.limit) {
    int startYear = endYear, startMonth = endMonth;
    ShiftMonth(startYear, startMonth, -3);
    if (startYear < 2019) {
      startYear = 2019;
      startMonth = 1;
    }
    std::vector<MarketTick> page;
    if (!queryRange(request.symbol, startYear, startMonth, endYear, endMonth,
                    request.limit, page, error))
      break;
    loaded.insert(loaded.end(), page.begin(), page.end());
    if (startYear == 2019 && startMonth == 1) {
      exhausted = true;
      break;
    }
    endYear = startYear;
    endMonth = startMonth;
  }
  loaded = mergeTicks({}, loaded, request.limit);
  std::lock_guard<std::mutex> lock(mutex_);
  auto &entry = cache_[request.symbol];
  if (error.empty()) {
    entry.history = mergeTicks(entry.history, loaded, entry.requestedLimit);
    entry.exhausted = exhausted || entry.history.size() < request.limit;
    entry.error.clear();
  } else {
    entry.error = error;
    entry.nextRetry = std::chrono::steady_clock::now() +
                      config_.reconnectBackoff;
  }
  entry.loading = false;
  if (error.empty() && entry.requestedLimit > request.limit &&
      !entry.exhausted) {
    entry.loading = true;
    requests_.push_back({request.symbol, entry.requestedLimit});
    condition_.notify_one();
  }
}

void MarketDataViewService::run() {
  while (running_.load()) {
    Request request;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      condition_.wait(lock, [&] { return !running_.load() || !requests_.empty(); });
      if (!running_.load())
        break;
      request = std::move(requests_.front());
      requests_.pop_front();
    }
    loadHistory(request);
  }
}

const char *ViewDataStatusLabel(ViewDataStatus status) {
  switch (status) {
  case ViewDataStatus::LiveOnly: return "仅实时";
  case ViewDataStatus::Loading: return "加载历史中";
  case ViewDataStatus::Ready: return "实时+历史";
  case ViewDataStatus::Partial: return "历史不足";
  case ViewDataStatus::Error: return "历史加载失败";
  }
  return "";
}
