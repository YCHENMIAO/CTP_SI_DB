#include "MinuteBar.h"

#include <algorithm>
#include <cmath>
#include <cstring>

TickOrderKey MakeTickOrderKey(const MarketTick &tick) {
  return {tick.eventTimeMs, tick.recvTimeMs, tick.tickId};
}

int CompareTickOrderKey(const TickOrderKey &lhs, const TickOrderKey &rhs) {
  if (lhs < rhs)
    return -1;
  if (rhs < lhs)
    return 1;
  return 0;
}

std::int64_t MinuteStart(std::int64_t eventTimeMs) {
  constexpr std::int64_t minute = 60'000;
  if (eventTimeMs >= 0)
    return eventTimeMs - eventTimeMs % minute;
  const auto remainder = eventTimeMs % minute;
  return remainder == 0 ? eventTimeMs : eventTimeMs - remainder - minute;
}

namespace {
bool SamePayload(const MarketTick &a, const MarketTick &b) {
  return a.tickId == b.tickId && a.eventTimeMs == b.eventTimeMs &&
         a.recvTimeMs == b.recvTimeMs && a.lastPrice == b.lastPrice &&
         a.volume == b.volume && a.turnover == b.turnover &&
         a.openInterest == b.openInterest;
}
}

MinuteBarAggregator::MinuteBarAggregator(std::int64_t barStartMs) {
  bar_.barStartMs = barStartMs;
}

MinuteBarUpdate MinuteBarAggregator::add(const MarketTick &tick) {
  const std::int64_t start = MinuteStart(tick.eventTimeMs);
  if (bar_.barStartMs != 0 && start != bar_.barStartMs)
    return MinuteBarUpdate::WrongMinute;

  const auto foundPayload = payloads_.find(tick.tickId);
  if (tickIds_.contains(tick.tickId)) {
    if (foundPayload != payloads_.end() && SamePayload(foundPayload->second, tick))
      return MinuteBarUpdate::Duplicate;
    ++conflictCount_;
    return MinuteBarUpdate::Conflict;
  }

  const TickOrderKey key = MakeTickOrderKey(tick);
  if (!bar_.initialized) {
    bar_.initialized = true;
    bar_.barStartMs = start;
    bar_.tradingDay = tick.tradingDay;
    bar_.symbol = tick.symbol;
    bar_.exchange = tick.exchange;
    bar_.open = bar_.high = bar_.low = bar_.close = tick.lastPrice;
    bar_.cumVolume = tick.volume;
    bar_.cumTurnover = tick.turnover;
    bar_.openInterest = tick.openInterest;
    bar_.firstKey = bar_.lastKey = key;
  } else {
    bar_.high = std::max(bar_.high, tick.lastPrice);
    bar_.low = std::min(bar_.low, tick.lastPrice);
    if (key < bar_.firstKey) {
      bar_.firstKey = key;
      bar_.open = tick.lastPrice;
    }
    if (key > bar_.lastKey) {
      bar_.lastKey = key;
      bar_.close = tick.lastPrice;
      bar_.cumVolume = tick.volume;
      bar_.cumTurnover = tick.turnover;
      bar_.openInterest = tick.openInterest;
    }
  }
  tickIds_.insert(tick.tickId);
  payloads_[tick.tickId] = tick;
  ++bar_.tickCount;
  return bar_.tickCount == 1 ? MinuteBarUpdate::Inserted
                             : MinuteBarUpdate::Updated;
}
