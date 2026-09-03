#include "MarketDataViewService.h"

#include <cassert>
#include <cstring>
#include <iostream>

MarketTick Tick(TickId id, std::int64_t event, std::int64_t recv,
                double price) {
  MarketTick tick{};
  tick.tickId = id;
  tick.eventTimeMs = event;
  tick.recvTimeMs = recv;
  tick.lastPrice = price;
  std::strcpy(tick.symbol, "TEST");
  return tick;
}

int main() {
  std::vector<MarketTick> history{Tick(1, 100, 100, 1),
                                  Tick(2, 200, 200, 2),
                                  Tick(4, 200, 201, 4)};
  std::vector<MarketTick> live{Tick(2, 200, 200, 22),
                               Tick(3, 300, 300, 3)};
  auto merged = MarketDataViewService::mergeTicks(history, live, 10);
  assert(merged.size() == 4);
  assert(merged[0].tickId == 1);
  assert(merged[1].tickId == 2 && merged[1].lastPrice == 22);
  assert(merged[2].tickId == 4);
  assert(merged[3].tickId == 3);

  auto limited = MarketDataViewService::mergeTicks(history, live, 2);
  assert(limited.size() == 2);
  assert(limited[0].tickId == 4 && limited[1].tickId == 3);
  std::cout << "market data view tests passed\n";
}
