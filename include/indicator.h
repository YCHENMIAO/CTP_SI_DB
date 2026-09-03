#pragma once
#include "MarketTick.h"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

struct IndicatorConfig {
  std::size_t volatilityWindow = 10000;
};
struct RollingStats {
  std::deque<double> values;
  double sum = 0.0;
  double sumSquares = 0.0;
  std::size_t capacity = 10000;
};
struct InstrumentState {
  MarketTick latest{};
  TickId lastTickId = 0;
  std::int64_t lastEventTimeMs = 0;
  double lastMidPrice = 0.0;
  RollingStats returns;
};
enum class SpreadDirection { MidA_MidB, SellA_BuyB, BuyA_SellB };
struct SpreadDefinition {
  std::string key, legA, legB;
  SpreadDirection direction = SpreadDirection::MidA_MidB;
};
struct SignalSnapshot {
  std::string key;
  std::int64_t eventTimeMs = 0;
  double spread = 0.0, volatility = 0.0;
  bool ready = false;
};
struct InstrumentSnapshot {
  MarketTick tick{};
  double volatility = 0.0;
  std::size_t returnCount = 0;
  bool ready = false;
};

class IndicatorEngine {
public:
  explicit IndicatorEngine(const IndicatorConfig &config = {});
  void onTick(const MarketTick &);
  bool latestSignal(std::string_view, SignalSnapshot &) const;
  bool latestInstrumentStats(std::string_view, InstrumentSnapshot &) const;
  void configureSpreads(std::vector<SpreadDefinition>);
  static bool GetMidprice(const MarketTick &, double &);
  static bool Getspread(const MarketTick &, double &);
  static bool Getmeanprice(const std::vector<double> &, double &);
  static bool Getstd(const std::vector<double> &, double &);
  static bool Get_Mon_spread(const MarketTick &, const MarketTick &, double &);
  static bool GetSellABuyBSpread(const MarketTick &, const MarketTick &,
                                 double &);
  static bool GetBuyASellBSpread(const MarketTick &, const MarketTick &,
                                 double &);

private:
  bool updateInstrumentWindow(InstrumentState &, const MarketTick &);
  void updateAffectedSpreads(std::string_view);
  void pushRollingReturn(RollingStats &, double);
  static double rollingVariance(const RollingStats &);
  static double rollingVolatility(const RollingStats &);
  static bool calculateExecutableSpread(const MarketTick &, const MarketTick &,
                                        SpreadDirection, double &);
  IndicatorConfig config_;
  mutable std::mutex mutex_;
  std::map<std::string, InstrumentState, std::less<>> instruments_;
  std::vector<SpreadDefinition> spreads_;
  std::map<std::string, SignalSnapshot, std::less<>> signals_;
};

using CIndicator = IndicatorEngine;
