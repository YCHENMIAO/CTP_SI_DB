#include "StrategyWorker.h"


bool StrategyWorker::start() {
  bool expected = false;
  if (!running_.compare_exchange_strong(expected, true))
    return false;
  thread_ = std::thread(&StrategyWorker::run, this);
  return true;
}

void StrategyWorker::stop() {
  if (!running_.exchange(false))
    return;
  buffer_.NotifyConsumers();
  if (thread_.joinable())
    thread_.join();
}
void StrategyWorker::processTick(const MarketTick &t) {
  buffer_.PublishTick(t);
  indicator_.onTick(t);
}

void StrategyWorker::run() {
  MarketTick t;
  for (;;) {
    if (buffer_.TryPopStrategyTick(t)) {
      processTick(t);
      continue;
    }
    if (!running_.load())
      break;
    buffer_.WaitForData(std::chrono::milliseconds(10));
  }
}
