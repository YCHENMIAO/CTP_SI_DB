#pragma once

#include "DDBConfig.h"
#include "MarketTick.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class CDataBuffer;

enum class ViewDataStatus { LiveOnly, Loading, Ready, Partial, Error };

struct MarketDataSnapshot {
  std::string symbol;
  std::size_t requestedLimit = 0;
  std::vector<MarketTick> ticks;
  std::size_t liveCount = 0;
  std::size_t historyCount = 0;
  ViewDataStatus status = ViewDataStatus::LiveOnly;
  std::string error;
};

class MarketDataViewService {
public:
  MarketDataViewService(const DDBConfig &, CDataBuffer &);
  ~MarketDataViewService();
  bool start();
  void stop();
  void requestTicks(const std::string &, std::size_t);
  MarketDataSnapshot getSnapshot(const std::string &, std::size_t) const;

  static std::vector<MarketTick>
  mergeTicks(const std::vector<MarketTick> &history,
             const std::vector<MarketTick> &live, std::size_t limit);

private:
  struct CacheEntry {
    std::vector<MarketTick> history;
    std::size_t requestedLimit = 0;
    bool loading = false;
    bool exhausted = false;
    std::string error;
    std::chrono::steady_clock::time_point nextRetry{};
  };
  struct Request {
    std::string symbol;
    std::size_t limit = 0;
  };
  struct Client;

  void run();
  void loadHistory(const Request &);
  bool connect();
  bool queryRange(const std::string &, int, int, int, int, std::size_t,
                  std::vector<MarketTick> &, std::string &);

  DDBConfig config_;
  CDataBuffer &buffer_;
  std::unique_ptr<Client> client_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::map<std::string, CacheEntry, std::less<>> cache_;
  std::deque<Request> requests_;
  std::atomic<bool> running_{false};
  std::thread thread_;
  bool connected_ = false;
};

const char *ViewDataStatusLabel(ViewDataStatus);
