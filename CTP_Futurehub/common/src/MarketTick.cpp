#include "MarketTick.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <limits>

namespace {
template <std::size_t N>
void CopyText(char (&destination)[N], const char *source) {
  if (source != nullptr)
    std::snprintf(destination, N, "%s", source);
}

bool ValidPrice(double value, double maximum) {
  return std::isfinite(value) && value > 0.0 && value < maximum &&
         value != std::numeric_limits<double>::max();
}

void HashBytes(TickId &hash, const void *data, std::size_t size) {
  const auto *bytes = static_cast<const unsigned char *>(data);
  for (std::size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ULL;
  }
}
} // namespace

std::int64_t CurrentReceiveTimeMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::int64_t BuildEventTimeMs(const char *actionDay, const char *tradingDay,
                              const char *updateTime, int updateMillisec) {
  const bool actionDayPresent = actionDay != nullptr && actionDay[0] != '\0';
  const char *date = actionDayPresent ? actionDay : tradingDay;
  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
  if (date == nullptr || updateTime == nullptr ||
      std::sscanf(date, "%4d%2d%2d", &year, &month, &day) != 3 ||
      std::sscanf(updateTime, "%2d:%2d:%2d", &hour, &minute, &second) != 3 ||
      year < 2000 || month < 1 || month > 12 || day < 1 || day > 31 ||
      hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 ||
      second > 60)
    return 0;

  std::tm local{};
  local.tm_year = year - 1900;
  local.tm_mon = month - 1;
  local.tm_mday = day;
  local.tm_hour = hour;
  local.tm_min = minute;
  local.tm_sec = std::min(second, 59);
  local.tm_isdst = -1;
  if (!actionDayPresent && hour >= 20)
    --local.tm_mday;
  const std::time_t seconds = std::mktime(&local);
  if (seconds < 0)
    return 0;
  return static_cast<std::int64_t>(seconds) * 1000 +
         std::clamp(updateMillisec, 0, 999);
}

TickId BuildTickId(const MarketTick &tick) {
  TickId hash = 1469598103934665603ULL;
  HashBytes(hash, tick.exchange, std::strlen(tick.exchange));
  HashBytes(hash, tick.symbol, std::strlen(tick.symbol));
  HashBytes(hash, tick.actionDay, std::strlen(tick.actionDay));
  HashBytes(hash, &tick.eventTimeMs, sizeof(tick.eventTimeMs));
  HashBytes(hash, &tick.volume, sizeof(tick.volume));
  HashBytes(hash, &tick.turnover, sizeof(tick.turnover));
  HashBytes(hash, &tick.lastPrice, sizeof(tick.lastPrice));
  // DolphinDB LONG is signed. Keeping IDs in its positive range makes the
  // final component of (eventTime, recvTime, tickId) sort identically in C++
  // and DolphinDB.
  return hash & 0x7fffffffffffffffULL;
}

double MidPrice(const MarketTick &tick) {
  return (tick.bidPrice1 + tick.askPrice1) * 0.5;
}

bool IsValidMarketTick(const MarketTick &tick,
                       const TickValidationConfig &config,
                       TickRejectReason &reason) {
  reason = TickRejectReason::None;
  if (tick.symbol[0] == '\0') {
    reason = TickRejectReason::MissingSymbol;
    return false;
  }
  if (tick.eventTimeMs <= 0) {
    reason = TickRejectReason::InvalidTimestamp;
    return false;
  }
  if (!ValidPrice(tick.lastPrice, config.maximumPrice)) {
    reason = TickRejectReason::InvalidLastPrice;
    return false;
  }
  if (tick.volume < 0 || tick.bidVolume1 < 0 || tick.askVolume1 < 0) {
    reason = TickRejectReason::InvalidVolume;
    return false;
  }
  if (config.requireTopBook &&
      (!ValidPrice(tick.bidPrice1, config.maximumPrice) ||
       !ValidPrice(tick.askPrice1, config.maximumPrice))) {
    reason = TickRejectReason::InvalidTopBook;
    return false;
  }
  if (config.rejectCrossedBook && tick.askPrice1 < tick.bidPrice1) {
    reason = TickRejectReason::CrossedBook;
    return false;
  }
  return true;
}

bool NormalizeMarketTick(const CThostFtdcDepthMarketDataField &source,
                         std::int64_t recvTimeMs,
                         const TickValidationConfig &config,
                         MarketTick &destination, TickRejectReason &reason) {
  MarketTick tick{};
  CopyText(tick.tradingDay, source.TradingDay);
  CopyText(tick.actionDay,
           source.ActionDay[0] != '\0' ? source.ActionDay : source.TradingDay);
  CopyText(tick.symbol, source.InstrumentID);
  CopyText(tick.exchange, source.ExchangeID);
  tick.eventTimeMs = BuildEventTimeMs(source.ActionDay, source.TradingDay,
                                      source.UpdateTime, source.UpdateMillisec);
  if (source.ActionDay[0] == '\0' && tick.eventTimeMs > 0) {
    const std::time_t seconds =
        static_cast<std::time_t>(tick.eventTimeMs / 1000);
    std::tm local{};
    localtime_r(&seconds, &local);
    std::strftime(tick.actionDay, sizeof(tick.actionDay), "%Y%m%d", &local);
  }
  tick.recvTimeMs = recvTimeMs;
  tick.lastPrice = source.LastPrice;
  tick.volume = source.Volume;
  tick.turnover = source.Turnover;
  tick.openInterest = source.OpenInterest;
  tick.bidPrice1 = source.BidPrice1;
  tick.bidVolume1 = source.BidVolume1;
  tick.askPrice1 = source.AskPrice1;
  tick.askVolume1 = source.AskVolume1;
  if (!IsValidMarketTick(tick, config, reason))
    return false;
  tick.tickId = BuildTickId(tick);
  destination = tick;
  return true;
}
