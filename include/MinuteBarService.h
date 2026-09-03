#pragma once

#include "DDBConfig.h"
#include "MarketDataViewService.h"
#include "MinuteBar.h"

#include <atomic>
#include <condition_variable>
#include <chrono>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct MinuteBarSnapshot {
  std::string symbol;
  std::size_t requestedLimit = 0;
  std::vector<MinuteBar> bars;
  ViewDataStatus status = ViewDataStatus::LiveOnly;
  std::string error;
  std::size_t reconciliationMismatches = 0;
};

class MinuteBarService {
public:
  MinuteBarService(const DDBConfig &, MarketDataViewService &);
  ~MinuteBarService();
  bool start();
  void stop();
  void requestBars(const std::string &, std::size_t);
  MinuteBarSnapshot getSnapshot(const std::string &, std::size_t) const;

  static std::vector<MinuteBar> aggregate(const std::vector<MarketTick> &,
                                          std::size_t);

private:
  struct CacheEntry {
    std::vector<MinuteBar> history;
    std::size_t requestedLimit = 0;
    bool loading = false;
    std::string error;
    std::chrono::steady_clock::time_point nextQuery{};
  };
  struct Request { std::string symbol; std::size_t limit = 0; };
  struct Client;

  static std::size_t tickRequestLimit(std::size_t);
  void run();
  bool queryBars(const Request &, std::vector<MinuteBar> &, std::string &);

  DDBConfig config_;
  MarketDataViewService &marketData_;
  std::unique_ptr<Client> client_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::map<std::string, CacheEntry, std::less<>> cache_;
  std::deque<Request> requests_;
  std::atomic<bool> running_{false};
  std::thread thread_;
};
