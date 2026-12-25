#pragma once
#include "MinuteBar.h"
#include <cstdint>
#include <string>
#include <vector>

enum class FootprintBookState { Up, Down, Widening, Narrowing, Stationary };

struct FootprintBar {
  std::string tradingDay, symbol;
  std::int64_t barStartMs = 0;
  double priceTick = 0.0;
  int volumeMultiple = 0;
  std::int64_t baseLevel = 0;
  std::vector<std::int64_t> buyVolumes, sellVolumes;
  std::int64_t delta = 0, totalVolume = 0, unclassifiedVolume = 0;
  int maximumExpansionTicks = 0;
  std::int64_t queueSlackVolume = 0;
  int algorithmVersion = 1;
  TickOrderKey sourceLastKey{};
  MinuteBarState state = MinuteBarState::Provisional;
};

struct FootprintBuildResult {
  FootprintBar bar;
  std::size_t duplicateCount = 0;
  std::size_t solvedIntervals = 0;
  std::size_t unresolvedIntervals = 0;
  bool validMetadata = false;
};

FootprintBookState ClassifyFootprintBook(const MarketTick&, const MarketTick&);
bool ValidateFootprintBar(const FootprintBar&, std::string* error = nullptr);
FootprintBuildResult BuildFootprint(std::vector<MarketTick>, std::int64_t,
                                    double, int);

#include <map>
struct IntervalAllocation {
  std::map<int64_t,std::pair<int64_t,int64_t>> levels;
  int expansion=0;
  int64_t slack=0;
};
IntervalAllocation AllocateInterval(const MarketTick&,const MarketTick&,int64_t,double,double,int);
