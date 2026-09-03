#include "MinuteBarService.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <random>

namespace {
MarketTick Tick(TickId id, std::int64_t event, std::int64_t recv,
                double price, std::int64_t volume) {
  MarketTick tick{};
  tick.tickId = id;
  tick.eventTimeMs = event;
  tick.recvTimeMs = recv;
  tick.lastPrice = price;
  tick.volume = volume;
  tick.turnover = price * volume;
  tick.openInterest = 100 + volume;
  std::strcpy(tick.symbol, "IF2609");
  std::strcpy(tick.exchange, "CFFEX");
  std::strcpy(tick.tradingDay, "20260824");
  return tick;
}
}

int main() {
  std::vector<MarketTick> ordered{
      Tick(1, 120100, 10, 10, 1), Tick(2, 120100, 20, 12, 2),
      Tick(3, 120900, 30, 9, 3), Tick(4, 180100, 40, 15, 4)};
  const auto expected = MinuteBarService::aggregate(ordered, 100);
  assert(expected.size() == 2);
  assert(expected[0].open == 10 && expected[0].close == 9);
  assert(expected[0].high == 12 && expected[0].low == 9);
  assert(expected[0].firstKey.tickId == 1);
  assert(expected[0].lastKey.tickId == 3);
  assert(expected[0].cumVolume == 3);

  std::mt19937 generator(42);
  for (int i = 0; i < 20; ++i) {
    std::shuffle(ordered.begin(), ordered.end(), generator);
    const auto actual = MinuteBarService::aggregate(ordered, 100);
    assert(actual.size() == expected.size());
    assert(actual[0].open == expected[0].open);
    assert(actual[0].close == expected[0].close);
    assert(actual[0].high == expected[0].high);
    assert(actual[0].low == expected[0].low);
    assert(actual[0].firstKey == expected[0].firstKey);
    assert(actual[0].lastKey == expected[0].lastKey);
  }
}
