#pragma once

#include "MarketTick.h"

#include <compare>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>

struct TickOrderKey {
  std::int64_t eventTimeMs = 0;
  std::int64_t recvTimeMs = 0;
  TickId tickId = 0;

  auto operator<=>(const TickOrderKey &) const = default;
};

TickOrderKey MakeTickOrderKey(const MarketTick &tick);
int CompareTickOrderKey(const TickOrderKey &lhs, const TickOrderKey &rhs);
std::int64_t MinuteStart(std::int64_t eventTimeMs);

enum class MinuteBarState { Provisional, PendingConfirmation, Confirmed };

struct MinuteBar {
  std::string tradingDay;
  std::string symbol;
  std::string exchange;
  std::int64_t barStartMs = 0;
  double open = 0.0;
  double high = 0.0;
  double low = 0.0;
  double close = 0.0;
  std::int64_t cumVolume = 0;
  double cumTurnover = 0.0;
  double openInterest = 0.0;
  std::uint64_t tickCount = 0;
  TickOrderKey firstKey{};
  TickOrderKey lastKey{};
  MinuteBarState state = MinuteBarState::Provisional;
  bool initialized = false;
};

enum class MinuteBarUpdate { Inserted, Updated, Duplicate, Conflict, WrongMinute };

class MinuteBarAggregator {
public:
  explicit MinuteBarAggregator(std::int64_t barStartMs = 0);
  MinuteBarUpdate add(const MarketTick &tick);
  const MinuteBar &bar() const { return bar_; }
  std::uint64_t conflictCount() const { return conflictCount_; }

private:
  MinuteBar bar_;
  std::unordered_set<TickId> tickIds_;
  std::unordered_map<TickId, MarketTick> payloads_;
  std::uint64_t conflictCount_ = 0;
};
