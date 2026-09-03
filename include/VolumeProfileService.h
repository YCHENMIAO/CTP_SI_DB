#pragma once

#include "DDBConfig.h"
#include "MarketDataViewService.h"
#include "VolumeProfile.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

class InstrumentMetadataStore;

struct VolumeProfileSnapshot {
  std::optional<VolumeProfile> profile;
  ViewDataStatus status = ViewDataStatus::LiveOnly;
  std::string error;
  std::size_t reconciliationMismatches = 0;
};

class VolumeProfileService {
public:
  VolumeProfileService(const DDBConfig &, MarketDataViewService &,
                       const InstrumentMetadataStore &,
                       std::size_t cacheCapacity = 256);
  ~VolumeProfileService();
  bool start();
  void stop();
  void requestProfile(const std::string &, std::int64_t barStartMs);
  void prefetchProfiles(const std::string &,
                        const std::vector<std::int64_t> &barStarts);
  VolumeProfileSnapshot getProfile(const std::string &,
                                   std::int64_t barStartMs) const;
  void setPinned(const std::string &, std::int64_t barStartMs, bool pinned);

private:
  struct Key {
    std::string symbol;
    std::int64_t barStartMs = 0;
    auto operator<=>(const Key &) const = default;
  };
  struct CacheEntry {
    std::optional<VolumeProfile> confirmed;
    std::optional<VolumeProfile> provisional;
    bool loading = false;
    std::string error;
    std::chrono::steady_clock::time_point nextLocalBuild{};
    std::chrono::steady_clock::time_point nextDdbQuery{};
    std::uint64_t access = 0;
    bool pinned = false;
  };
  struct Client;

  void run();
  bool queryProfile(const Key &, VolumeProfile &, std::string &);
  std::optional<VolumeProfile> buildLocal(const Key &) const;
  void evictLocked();

  DDBConfig config_;
  MarketDataViewService &marketData_;
  const InstrumentMetadataStore &metadata_;
  std::size_t capacity_;
  std::unique_ptr<Client> client_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  mutable std::map<Key, CacheEntry> cache_;
  std::deque<Key> requests_;
  std::atomic<bool> running_{false};
  std::thread thread_;
  mutable std::uint64_t accessClock_ = 0;
};
