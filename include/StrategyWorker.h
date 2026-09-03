#pragma once
#include "DataBuffer.h"
#include "indicator.h"
#include <atomic>
#include <thread>

class StrategyWorker {
public:
  StrategyWorker(CDataBuffer &b, IndicatorEngine &i)
      : buffer_(b), indicator_(i) {}
  ~StrategyWorker() { stop(); }
  bool start();
  void stop();
  void run();
  void processTick(const MarketTick &);

private:
  CDataBuffer &buffer_;
  IndicatorEngine &indicator_;
  std::atomic<bool> running_{false};
  std::thread thread_;
};
