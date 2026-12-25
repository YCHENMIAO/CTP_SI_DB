#pragma once

#include "ThostFtdcUserApiStruct.h"

#include <cstdint>

using TickId = std::uint64_t;

struct MarketTick {
  TickId tickId = 0;
  char tradingDay[9]{};
  char actionDay[9]{};
  char symbol[31]{};
  char exchange[9]{};
  std::int64_t eventTimeMs = 0;
  std::int64_t recvTimeMs = 0;
  double lastPrice = 0.0;
  std::int64_t volume = 0;
  double turnover = 0.0;
  double openInterest = 0.0;
  double bidPrice1 = 0.0;
  std::int32_t bidVolume1 = 0;
  double askPrice1 = 0.0;
  std::int32_t askVolume1 = 0;
};

struct TickValidationConfig {
  bool requireTopBook = true;
  bool rejectCrossedBook = true;
  double maximumPrice = 1.0e12;
};

enum class TickRejectReason : std::uint8_t {
  None,
  NullInput,
  MissingSymbol,
  InvalidTimestamp,
  InvalidLastPrice,
  InvalidTopBook,
  CrossedBook,
  InvalidVolume
};

bool NormalizeMarketTick(const CThostFtdcDepthMarketDataField &source,
                         std::int64_t recvTimeMs,
                         const TickValidationConfig &config,
                         MarketTick &destination, TickRejectReason &reason);
bool IsValidMarketTick(const MarketTick &tick,
                       const TickValidationConfig &config,
                       TickRejectReason &reason);
std::int64_t BuildEventTimeMs(const char *actionDay, const char *tradingDay,
                              const char *updateTime, int updateMillisec);
TickId BuildTickId(const MarketTick &tick);
double MidPrice(const MarketTick &tick);
std::int64_t CurrentReceiveTimeMs();
