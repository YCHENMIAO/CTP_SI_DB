#include "VolumeProfile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <unordered_set>

VolumeProfileBuildResult BuildVolumeProfile(std::vector<MarketTick> ticks,
                                            std::int64_t targetBarStart,
                                            double priceTick) {
  VolumeProfileBuildResult result;
  VolumeProfile &profile = result.profile;
  profile.barStartMs = targetBarStart;
  profile.priceTick = priceTick;
  profile.binSize = priceTick * 0.5;
  result.validPriceTick = std::isfinite(profile.binSize) && profile.binSize > 0.0;
  if (!result.validPriceTick)
    return result;

  std::stable_sort(ticks.begin(), ticks.end(), [](const MarketTick &a,
                                                  const MarketTick &b) {
    return MakeTickOrderKey(a) < MakeTickOrderKey(b);
  });
  std::unordered_set<TickId> seen;
  std::map<std::int64_t, VolumeProfileLevel> levels;
  const MarketTick *previous = nullptr;
  bool initialized = false;
  for (const MarketTick &tick : ticks) {
    if (!seen.insert(tick.tickId).second) {
      ++result.duplicateCount;
      continue;
    }
    const bool inTarget = MinuteStart(tick.eventTimeMs) == targetBarStart;
    if (!inTarget) {
      if (tick.eventTimeMs < targetBarStart)
        previous = &tick;
      continue;
    }

    std::int64_t delta = tick.volume;
    if (previous != nullptr &&
        std::string_view(previous->tradingDay) == tick.tradingDay &&
        tick.volume >= previous->volume)
      delta = tick.volume - previous->volume;
    delta = std::max<std::int64_t>(delta, 0);

    const TickOrderKey key = MakeTickOrderKey(tick);
    if (!initialized) {
      initialized = true;
      profile.tradingDay = tick.tradingDay;
      profile.symbol = tick.symbol;
      profile.firstKey = key;
    }
    profile.lastKey = key;
    profile.totalVolume += delta;

    const bool validBook = std::isfinite(tick.bidPrice1) &&
                           std::isfinite(tick.askPrice1) &&
                           tick.bidPrice1 > 0.0 &&
                           tick.askPrice1 >= tick.bidPrice1;
    if (delta == 0) {
      // Quote-only snapshots do not create empty VP levels.
    } else if (!validBook) {
      profile.unclassifiedVolume += delta;
    } else {
      const double midpoint = (tick.bidPrice1 + tick.askPrice1) * 0.5;
      const long double raw = static_cast<long double>(midpoint) /
                              static_cast<long double>(profile.binSize);
      if (raw > std::numeric_limits<std::int64_t>::max() ||
          raw < std::numeric_limits<std::int64_t>::min()) {
        profile.unclassifiedVolume += delta;
      } else {
        const auto index = static_cast<std::int64_t>(std::llround(raw));
        auto &level = levels[index];
        level.levelIndex = index;
        level.price = static_cast<double>(index) * profile.binSize;
        level.volume += delta;
        ++level.tickCount;
      }
    }
    previous = &tick;
  }
  for (auto &[index, level] : levels)
    profile.levels.push_back(level);
  return result;
}
