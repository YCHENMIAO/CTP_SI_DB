#include "indicator.h"
#include <algorithm>
#include <cmath>

IndicatorEngine::IndicatorEngine(const IndicatorConfig &c) : config_(c) {
  config_.volatilityWindow = std::max<std::size_t>(c.volatilityWindow, 2);
}
bool IndicatorEngine::GetMidprice(const MarketTick &t, double &v) {
  if (!std::isfinite(t.bidPrice1) || !std::isfinite(t.askPrice1) ||
      t.bidPrice1 <= 0 || t.askPrice1 < t.bidPrice1)
    return false;
  v = MidPrice(t);
  return std::isfinite(v);
}
bool IndicatorEngine::Getspread(const MarketTick &t, double &v) {
  if (!GetMidprice(t, v))
    return false;
  v = t.askPrice1 - t.bidPrice1;
  return true;
}
bool IndicatorEngine::Getmeanprice(const std::vector<double> &v, double &o) {
  if (v.empty())
    return false;
  double s = 0;
  for (double x : v)
    s += x;
  o = s / v.size();
  return true;
}
bool IndicatorEngine::Getstd(const std::vector<double> &v, double &o) {
  if (v.size() < 2)
    return false;
  double m = 0;
  Getmeanprice(v, m);
  double s = 0;
  for (double x : v)
    s += (x - m) * (x - m);
  o = std::sqrt(std::max(0.0, s / (v.size() - 1)));
  return true;
}
bool IndicatorEngine::Get_Mon_spread(const MarketTick &a, const MarketTick &b,
                                     double &o) {
  double x, y;
  if (!GetMidprice(a, x) || !GetMidprice(b, y))
    return false;
  o = x - y;
  return true;
}
bool IndicatorEngine::GetSellABuyBSpread(const MarketTick &a,
                                         const MarketTick &b, double &o) {
  double x, y;
  if (!GetMidprice(a, x) || !GetMidprice(b, y))
    return false;
  o = a.askPrice1 - b.bidPrice1;
  return std::isfinite(o);
}
bool IndicatorEngine::GetBuyASellBSpread(const MarketTick &a,
                                         const MarketTick &b, double &o) {
  double x, y;
  if (!GetMidprice(a, x) || !GetMidprice(b, y))
    return false;
  o = a.bidPrice1 - b.askPrice1;
  return std::isfinite(o);
}
void IndicatorEngine::pushRollingReturn(RollingStats &s, double v) {
  if (s.values.size() == s.capacity) {
    double old = s.values.front();
    s.values.pop_front();
    s.sum -= old;
    s.sumSquares -= old * old;
  }
  s.values.push_back(v);
  s.sum += v;
  s.sumSquares += v * v;
}
double IndicatorEngine::rollingVariance(const RollingStats &s) {
  if (s.values.size() < 2)
    return 0;
  double n = s.values.size();
  return std::max(0.0, (s.sumSquares - s.sum * s.sum / n) / (n - 1));
}
double IndicatorEngine::rollingVolatility(const RollingStats &s) {
  return std::sqrt(rollingVariance(s));
}
bool IndicatorEngine::updateInstrumentWindow(InstrumentState &s,
                                             const MarketTick &t) {
  if (t.tickId == s.lastTickId || t.eventTimeMs <= s.lastEventTimeMs)
    return false;
  double mid;
  if (!GetMidprice(t, mid))
    return false;
  if (s.lastMidPrice > 0)
    pushRollingReturn(s.returns, std::log(mid / s.lastMidPrice));
  s.latest = t;
  s.lastTickId = t.tickId;
  s.lastEventTimeMs = t.eventTimeMs;
  s.lastMidPrice = mid;
  return true;
}
void IndicatorEngine::onTick(const MarketTick &t) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto &s = instruments_[t.symbol];
  s.returns.capacity = config_.volatilityWindow;
  if (updateInstrumentWindow(s, t))
    updateAffectedSpreads(t.symbol);
}
bool IndicatorEngine::calculateExecutableSpread(const MarketTick &a,
                                                const MarketTick &b,
                                                SpreadDirection d, double &o) {
  switch (d) {
  case SpreadDirection::MidA_MidB:
    return Get_Mon_spread(a, b, o);
  case SpreadDirection::SellA_BuyB:
    return GetSellABuyBSpread(a, b, o);
  case SpreadDirection::BuyA_SellB:
    return GetBuyASellBSpread(a, b, o);
  }
  return false;
}
void IndicatorEngine::updateAffectedSpreads(std::string_view symbol) {
  for (auto &d : spreads_) {
    if (d.legA != symbol && d.legB != symbol)
      continue;
    auto a = instruments_.find(d.legA), b = instruments_.find(d.legB);
    if (a == instruments_.end() || b == instruments_.end())
      continue;
    double value;
    if (calculateExecutableSpread(a->second.latest, b->second.latest,
                                  d.direction, value)) {
      auto &s = signals_[d.key];
      s.key = d.key;
      s.eventTimeMs =
          std::max(a->second.lastEventTimeMs, b->second.lastEventTimeMs);
      s.spread = value;
      s.volatility = std::max(rollingVolatility(a->second.returns),
                              rollingVolatility(b->second.returns));
      s.ready = a->second.returns.values.size() >= config_.volatilityWindow &&
                b->second.returns.values.size() >= config_.volatilityWindow;
    }
  }
}
bool IndicatorEngine::latestSignal(std::string_view k,
                                   SignalSnapshot &o) const {
  std::lock_guard<std::mutex> lock(mutex_);
  auto i = signals_.find(k);
  if (i == signals_.end())
    return false;
  o = i->second;
  return true;
}
bool IndicatorEngine::latestInstrumentStats(std::string_view k,
                                            InstrumentSnapshot &o) const {
  std::lock_guard<std::mutex> lock(mutex_);
  auto i = instruments_.find(k);
  if (i == instruments_.end())
    return false;
  o.tick = i->second.latest;
  o.returnCount = i->second.returns.values.size();
  o.volatility = rollingVolatility(i->second.returns);
  o.ready = o.returnCount >= config_.volatilityWindow;
  return true;
}
void IndicatorEngine::configureSpreads(std::vector<SpreadDefinition> v) {
  std::lock_guard<std::mutex> lock(mutex_);
  spreads_ = std::move(v);
  signals_.clear();
}
