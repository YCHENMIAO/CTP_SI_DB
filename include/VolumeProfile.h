#pragma once

#include "MinuteBar.h"

#include <cstdint>
#include <string>
#include <vector>

struct VolumeProfileLevel {
  std::int64_t levelIndex = 0;
  double price = 0.0;
  std::int64_t volume = 0;
  std::uint32_t tickCount = 0;
};

struct VolumeProfile {
  std::string tradingDay;
  std::string symbol;
  std::int64_t barStartMs = 0;
  double priceTick = 0.0;
  double binSize = 0.0;
  std::vector<VolumeProfileLevel> levels;
  std::int64_t totalVolume = 0;
  std::int64_t unclassifiedVolume = 0;
  TickOrderKey firstKey{};
  TickOrderKey lastKey{};
  std::uint64_t revision = 0;
  MinuteBarState state = MinuteBarState::Provisional;
};

struct VolumeProfileBuildResult {
  VolumeProfile profile;
  std::size_t duplicateCount = 0;
  bool validPriceTick = false;
};

// ticks may contain the predecessor and ticks from adjacent minutes. Only
// targetBarStart ticks are attributed; earlier ticks provide the cumulative
// volume baseline.
VolumeProfileBuildResult BuildVolumeProfile(std::vector<MarketTick> ticks,
                                            std::int64_t targetBarStart,
                                            double priceTick);

