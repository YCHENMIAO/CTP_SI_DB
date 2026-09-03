#include "DataBuffer.h"
#include "MarketDataViewService.h"

#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>

int main() {
  if (std::getenv("DDB_INTEGRATION") == nullptr)
    return 77;
  CDataBuffer buffer;
  DDBConfig config;
  MarketTick live{};
  live.tickId = 9900000000000002ULL;
  live.eventTimeMs = 1787475000500LL;
  live.recvTimeMs = 1787475000501LL;
  live.lastPrice = 222.0;
  std::strcpy(live.symbol, "VIEWTEST");
  buffer.PublishTick(live);

  MarketDataViewService service(config, buffer);
  service.start();
  service.requestTicks("VIEWTEST", 3);
  MarketDataSnapshot snapshot;
  for (int i = 0; i < 100; ++i) {
    snapshot = service.getSnapshot("VIEWTEST", 3);
    if (snapshot.status == ViewDataStatus::Ready ||
        snapshot.status == ViewDataStatus::Error)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  service.stop();
  assert(snapshot.status == ViewDataStatus::Ready);
  assert(snapshot.ticks.size() == 3);
  assert(snapshot.liveCount == 1 && snapshot.historyCount == 2);
  bool liveWon = false;
  for (const auto &tick : snapshot.ticks)
    if (tick.tickId == live.tickId && tick.lastPrice == 222.0)
      liveWon = true;
  assert(liveWon);
  std::cout << "market data view integration tests passed\n";
}
