#pragma once
#include "DDBConfig.h"
#include "FootprintCore.h"
#include "MarketDataViewService.h"
#include <atomic>
#include <condition_variable>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

class InstrumentMetadataStore;
struct FootprintSnapshot { std::vector<FootprintBar> bars; ViewDataStatus status=ViewDataStatus::LiveOnly; std::string error; };

class FootprintService {
public:
  FootprintService(const DDBConfig&,MarketDataViewService&,const InstrumentMetadataStore&);
  ~FootprintService(); bool start(); void stop();
  void requestBars(const std::string&,std::int64_t startMs,std::int64_t endMs);
  FootprintSnapshot getSnapshot(const std::string&,std::int64_t startMs,std::int64_t endMs) const;
private:
  struct Request{std::string symbol;std::int64_t start=0,end=0;}; struct Client;
  void run(); void refreshLive(const std::string&); bool query(const Request&,std::vector<FootprintBar>&,std::string&);
  bool write(const FootprintBar&,std::string&); static bool validSymbol(const std::string&);
  DDBConfig config_;MarketDataViewService& market_;const InstrumentMetadataStore& metadata_;
  std::unique_ptr<Client> client_; mutable std::mutex mutex_;std::condition_variable cv_;
  std::vector<Request> requests_;std::map<std::string,std::map<std::int64_t,FootprintBar>,std::less<>> cache_;
  std::map<std::string,std::string,std::less<>> errors_;std::set<std::string,std::less<>> watched_;
  std::map<std::string,std::chrono::steady_clock::time_point,std::less<>> nextQuery_;
  std::map<std::pair<std::string,std::int64_t>,FootprintBar> pendingWrites_;
  std::atomic<bool> running_{false};std::thread thread_;bool connected_=false;
};
