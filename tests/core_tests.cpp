#include "MarketTick.h"
#include "MinuteBar.h"
#include "SpscRingBuffer.h"
#include "indicator.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>

int main() {
  CThostFtdcDepthMarketDataField source{};
  std::strcpy(source.TradingDay, "20260820");
  std::strcpy(source.UpdateTime, "21:00:00");
  std::strcpy(source.InstrumentID, "IF2609");
  std::strcpy(source.ExchangeID, "CFFEX");
  source.UpdateMillisec = 250;
  source.LastPrice = 100;
  source.BidPrice1 = 99;
  source.AskPrice1 = 101;
  source.Volume = 10;
  MarketTick tick;
  TickRejectReason reason;
  assert(
      NormalizeMarketTick(source, 123, TickValidationConfig{}, tick, reason));
  assert(std::string(tick.actionDay) == "20260819");
  assert(tick.tickId != 0);
  assert(MidPrice(tick) == 100);
  SpscRingBuffer<int> queue(2);
  assert(queue.tryPush(1));
  assert(queue.tryPush(2));
  assert(!queue.tryPush(3));
  int value = 0;
  assert(queue.tryPop(value) && value == 1);
  IndicatorEngine engine(IndicatorConfig{2});
  engine.onTick(tick);
  tick.tickId++;
  tick.eventTimeMs++;
  tick.bidPrice1 = 100;
  tick.askPrice1 = 102;
  engine.onTick(tick);
  tick.tickId++;
  tick.eventTimeMs++;
  tick.bidPrice1 = 101;
  tick.askPrice1 = 103;
  engine.onTick(tick);
  InstrumentSnapshot snapshot;
  assert(engine.latestInstrumentStats("IF2609", snapshot));
  assert(snapshot.returnCount == 2);
  assert(snapshot.ready);
  assert(std::isfinite(snapshot.volatility));

  MarketTick late = tick;
  late.eventTimeMs = 120500;
  late.recvTimeMs = 500;
  late.tickId = 3;
  late.lastPrice = 103;
  late.volume = 13;
  late.turnover = 1300;
  late.openInterest = 30;
  MarketTick first = late;
  first.eventTimeMs = 120100;
  first.recvTimeMs = 100;
  first.tickId = 1;
  first.lastPrice = 101;
  MarketTick middle = late;
  middle.eventTimeMs = 120300;
  middle.recvTimeMs = 300;
  middle.tickId = 2;
  middle.lastPrice = 99;

  MinuteBarAggregator bars;
  assert(bars.add(late) == MinuteBarUpdate::Inserted);
  assert(bars.add(first) == MinuteBarUpdate::Updated);
  assert(bars.add(middle) == MinuteBarUpdate::Updated);
  assert(bars.bar().open == 101);
  assert(bars.bar().close == 103);
  assert(bars.bar().high == 103);
  assert(bars.bar().low == 99);
  assert(bars.bar().cumVolume == 13);
  assert(bars.bar().openInterest == 30);
  assert(bars.bar().tickCount == 3);
  assert(bars.add(middle) == MinuteBarUpdate::Duplicate);
  middle.lastPrice = 98;
  assert(bars.add(middle) == MinuteBarUpdate::Conflict);
  assert(bars.conflictCount() == 1);

  MarketTick sameEvent = first;
  sameEvent.tickId = 4;
  sameEvent.recvTimeMs = 50;
  sameEvent.lastPrice = 104;
  assert(bars.add(sameEvent) == MinuteBarUpdate::Updated);
  assert(bars.bar().open == 104); // recvTime breaks the event-time tie.

  assert((BuildTickId(first) & 0x8000000000000000ULL) == 0);
  std::cout << "core tests passed\n";
}
