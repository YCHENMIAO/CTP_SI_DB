#include "VolumeProfile.h"
#include "InstrumentMetadata.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <random>

namespace {
MarketTick Tick(TickId id, std::int64_t event, std::int64_t recv,
                std::int64_t volume, double bid, double ask,
                const char *day = "20260824") {
  MarketTick tick{};
  tick.tickId = id; tick.eventTimeMs = event; tick.recvTimeMs = recv;
  tick.volume = volume; tick.bidPrice1 = bid; tick.askPrice1 = ask;
  std::strcpy(tick.tradingDay, day); std::strcpy(tick.symbol, "IF2609");
  return tick;
}
}

int main() {
  InstrumentMetadataStore metadata;
  double storedTick = 0.0;
  assert(!metadata.getPriceTick("IF2609", storedTick));
  metadata.setPriceTick("IF2609", 0.2);
  assert(metadata.getPriceTick("IF2609", storedTick) && storedTick == 0.2);
  std::vector<MarketTick> ticks{
      Tick(9, 119900, 1, 100, 99, 101), // predecessor only
      Tick(1, 120100, 2, 103, 100, 102),
      Tick(2, 120200, 3, 108, 101, 103),
      Tick(3, 120300, 4, 110, 0, 0),
      Tick(2, 120200, 3, 108, 101, 103)};
  const auto expected = BuildVolumeProfile(ticks, 120000, 2.0);
  assert(expected.validPriceTick);
  assert(expected.duplicateCount == 1);
  assert(expected.profile.totalVolume == 10);
  assert(expected.profile.unclassifiedVolume == 2);
  assert(expected.profile.levels.size() == 2);
  assert(expected.profile.levels[0].price == 101);
  assert(expected.profile.levels[0].volume == 3);
  assert(expected.profile.levels[1].price == 102);
  assert(expected.profile.levels[1].volume == 5);
  assert(expected.profile.firstKey.tickId == 1);
  assert(expected.profile.lastKey.tickId == 3);

  std::mt19937 random(7);
  for (int iteration = 0; iteration < 20; ++iteration) {
    std::shuffle(ticks.begin(), ticks.end(), random);
    const auto actual = BuildVolumeProfile(ticks, 120000, 2.0);
    assert(actual.profile.totalVolume == expected.profile.totalVolume);
    assert(actual.profile.unclassifiedVolume == expected.profile.unclassifiedVolume);
    assert(actual.profile.levels.size() == expected.profile.levels.size());
    for (std::size_t i = 0; i < actual.profile.levels.size(); ++i) {
      assert(actual.profile.levels[i].levelIndex == expected.profile.levels[i].levelIndex);
      assert(actual.profile.levels[i].volume == expected.profile.levels[i].volume);
    }
  }

  // Missing predecessor treats the first cumulative value as a new segment.
  const auto noBaseline = BuildVolumeProfile(
      {Tick(1, 120100, 2, 7, 100, 101)}, 120000, 1.0);
  assert(noBaseline.profile.totalVolume == 7);
  assert(noBaseline.profile.levels[0].price == 100.5);

  // A cumulative reset never creates negative volume.
  const auto reset = BuildVolumeProfile(
      {Tick(1, 119900, 1, 100, 99, 100),
       Tick(2, 120100, 2, 4, 100, 101)}, 120000, 1.0);
  assert(reset.profile.totalVolume == 4);
  assert(!BuildVolumeProfile(ticks, 120000, 0.0).validPriceTick);
}
