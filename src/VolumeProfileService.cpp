#include "VolumeProfileService.h"

#include "InstrumentMetadata.h"

#include <algorithm>
#include <cctype>
#include <sstream>

#ifdef CTP_HAS_DDB_API
#include <DolphinDB.h>
#endif

struct VolumeProfileService::Client {
#ifdef CTP_HAS_DDB_API
  dolphindb::DBConnection connection;
#endif
  bool connected = false;
};

VolumeProfileService::VolumeProfileService(
    const DDBConfig &config, MarketDataViewService &marketData,
    const InstrumentMetadataStore &metadata, std::size_t cacheCapacity)
    : config_(config), marketData_(marketData), metadata_(metadata),
      capacity_(std::max<std::size_t>(cacheCapacity, 8)),
      client_(std::make_unique<Client>()) {}
VolumeProfileService::~VolumeProfileService() { stop(); }

bool VolumeProfileService::start() {
  if (running_.exchange(true)) return true;
  thread_ = std::thread(&VolumeProfileService::run, this);
  return true;
}
void VolumeProfileService::stop() {
  if (!running_.exchange(false)) return;
  condition_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void VolumeProfileService::requestProfile(const std::string &symbol,
                                          std::int64_t barStartMs) {
  if (symbol.empty() || barStartMs <= 0) return;
  marketData_.requestTicks(symbol, 50'000);
  const Key key{symbol, barStartMs};
  std::lock_guard lock(mutex_);
  auto &entry = cache_[key];
  entry.access = ++accessClock_;
  const auto now = std::chrono::steady_clock::now();
  if (!entry.loading &&
      (now >= entry.nextLocalBuild || now >= entry.nextDdbQuery)) {
    entry.loading = true;
    requests_.push_back(key);
    condition_.notify_one();
  }
  evictLocked();
}

void VolumeProfileService::prefetchProfiles(
    const std::string &symbol, const std::vector<std::int64_t> &barStarts) {
  for (const auto start : barStarts) requestProfile(symbol, start);
}

std::optional<VolumeProfile>
VolumeProfileService::buildLocal(const Key &key) const {
  double priceTick = 0.0;
  if (!metadata_.getPriceTick(key.symbol, priceTick)) return std::nullopt;
  const auto snapshot = marketData_.getSnapshot(key.symbol, 50'000);
  auto result = BuildVolumeProfile(snapshot.ticks, key.barStartMs, priceTick);
  if (result.profile.symbol.empty()) return std::nullopt;
  result.profile.state = MinuteBarState::Provisional;
  return result.profile;
}

VolumeProfileSnapshot VolumeProfileService::getProfile(
    const std::string &symbol, std::int64_t barStartMs) const {
  const Key key{symbol, barStartMs};
  CacheEntry entry;
  bool found = false;
  {
    std::lock_guard lock(mutex_);
    const auto it = cache_.find(key);
    if (it != cache_.end()) {
      it->second.access = ++accessClock_;
      entry = it->second;
      found = true;
    }
  }
  VolumeProfileSnapshot result;
  result.error = entry.error;
  if (entry.confirmed) {
    result.profile = entry.confirmed;
    result.status = ViewDataStatus::Ready;
    if (entry.provisional &&
        (entry.provisional->firstKey != entry.confirmed->firstKey ||
         entry.provisional->lastKey != entry.confirmed->lastKey ||
         entry.provisional->totalVolume != entry.confirmed->totalVolume))
      result.reconciliationMismatches = 1;
  } else if (entry.provisional) {
    result.profile = entry.provisional;
    result.status = entry.loading ? ViewDataStatus::Loading
                                  : entry.error.empty() ? ViewDataStatus::LiveOnly
                                                        : ViewDataStatus::Partial;
  } else {
    result.status = entry.loading ? ViewDataStatus::Loading
                                  : !entry.error.empty() ? ViewDataStatus::Error
                                                         : ViewDataStatus::LiveOnly;
    if (!found && result.error.empty()) result.error = "PriceTick unavailable";
  }
  return result;
}

void VolumeProfileService::setPinned(const std::string &symbol,
                                     std::int64_t barStartMs, bool pinned) {
  std::lock_guard lock(mutex_);
  cache_[Key{symbol, barStartMs}].pinned = pinned;
}

void VolumeProfileService::evictLocked() {
  while (cache_.size() > capacity_) {
    auto victim = cache_.end();
    for (auto it = cache_.begin(); it != cache_.end(); ++it) {
      if (it->second.pinned || it->second.loading) continue;
      if (victim == cache_.end() || it->second.access < victim->second.access)
        victim = it;
    }
    if (victim == cache_.end()) break;
    cache_.erase(victim);
  }
}

void VolumeProfileService::run() {
  while (running_) {
    Key key;
    {
      std::unique_lock lock(mutex_);
      condition_.wait(lock, [&]{ return !running_ || !requests_.empty(); });
      if (!running_) break;
      key = std::move(requests_.front()); requests_.pop_front();
    }
    const auto local = buildLocal(key);
    bool queryDdb = false;
    {
      std::lock_guard lock(mutex_);
      const auto found = cache_.find(key);
      queryDdb = found != cache_.end() &&
                 std::chrono::steady_clock::now() >= found->second.nextDdbQuery;
    }
    VolumeProfile profile; std::string error;
    const bool success = queryDdb && queryProfile(key, profile, error);
    std::lock_guard lock(mutex_);
    auto &entry = cache_[key]; entry.loading = false;
    entry.provisional = local;
    const auto systemNowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const bool localRecent = key.barStartMs >= MinuteStart(systemNowMs) - 60'000;
    entry.nextLocalBuild = std::chrono::steady_clock::now() +
                           (localRecent ? std::chrono::milliseconds(100)
                                        : std::chrono::minutes(5));
    if (success) { entry.confirmed = std::move(profile); entry.error.clear();
      entry.nextDdbQuery = std::chrono::steady_clock::now() +
                        (localRecent ? std::chrono::seconds(1)
                                : std::chrono::minutes(5)); }
    else if (queryDdb) { entry.error = std::move(error);
      entry.nextDdbQuery = std::chrono::steady_clock::now() + config_.reconnectBackoff; }
    evictLocked();
  }
}

bool VolumeProfileService::queryProfile(const Key &key, VolumeProfile &profile,
                                        std::string &error) {
#ifdef CTP_HAS_DDB_API
  try {
    if (!std::all_of(key.symbol.begin(), key.symbol.end(), [](unsigned char c) {
          return std::isalnum(c) || c == '_' || c == '.' || c == '-'; })) {
      error = "invalid symbol"; return false;
    }
    if (!client_->connected)
      client_->connected = client_->connection.connect(config_.host, config_.port,
                                                        config_.user, config_.password);
    if (!client_->connected) { error = "DolphinDB connection failed"; return false; }
    std::ostringstream manifestSql;
    manifestSql << "select top 1 tradingDay,symbol,barStart,revision,priceTick,binSize,"
      "totalVolume,unclassifiedVolume,levelCount,firstEventTime,firstRecvTime,firstTickId,"
      "lastEventTime,lastRecvTime,lastTickId from loadTable(\"" << config_.schema.database
      << "\",`" << config_.schema.vpManifestTable << ") where symbol=`" << key.symbol
      << " and barStart=timestamp(" << key.barStartMs << ") order by revision desc";
    auto manifest = client_->connection.run(manifestSql.str());
    if (manifest->getForm() != dolphindb::DF_TABLE || manifest->rows() == 0 ||
        manifest->columns() != 15) { error = "VP not confirmed"; return false; }
    const dolphindb::DATA_TYPE manifestTypes[] = {
        dolphindb::DT_DATE, dolphindb::DT_SYMBOL, dolphindb::DT_TIMESTAMP,
        dolphindb::DT_LONG, dolphindb::DT_DOUBLE, dolphindb::DT_DOUBLE,
        dolphindb::DT_LONG, dolphindb::DT_LONG, dolphindb::DT_INT,
        dolphindb::DT_TIMESTAMP, dolphindb::DT_TIMESTAMP, dolphindb::DT_LONG,
        dolphindb::DT_TIMESTAMP, dolphindb::DT_TIMESTAMP, dolphindb::DT_LONG};
    for (int column = 0; column < 15; ++column)
      if (manifest->getColumn(column)->getType() != manifestTypes[column]) {
        error = "Unexpected VP manifest column type"; return false;
      }
    profile.tradingDay = manifest->getColumn(0)->getString(0);
    profile.symbol = manifest->getColumn(1)->getString(0);
    profile.barStartMs = manifest->getColumn(2)->getLong(0);
    profile.revision = static_cast<std::uint64_t>(manifest->getColumn(3)->getLong(0));
    profile.priceTick = manifest->getColumn(4)->getDouble(0);
    profile.binSize = manifest->getColumn(5)->getDouble(0);
    profile.totalVolume = manifest->getColumn(6)->getLong(0);
    profile.unclassifiedVolume = manifest->getColumn(7)->getLong(0);
    const auto levelCount = manifest->getColumn(8)->getInt(0);
    profile.firstKey = {manifest->getColumn(9)->getLong(0), manifest->getColumn(10)->getLong(0),
                        static_cast<TickId>(manifest->getColumn(11)->getLong(0))};
    profile.lastKey = {manifest->getColumn(12)->getLong(0), manifest->getColumn(13)->getLong(0),
                       static_cast<TickId>(manifest->getColumn(14)->getLong(0))};
    std::ostringstream detailSql;
    detailSql << "select levelIndex,priceLevel,volume,tickCount from loadTable(\""
      << config_.schema.database << "\",`" << config_.schema.vpTable << ") where symbol=`"
      << key.symbol << " and barStart=timestamp(" << key.barStartMs << ") and revision="
      << profile.revision << " order by levelIndex";
    auto details = client_->connection.run(detailSql.str());
    if (details->getForm() != dolphindb::DF_TABLE || details->columns() != 4 ||
        details->rows() != levelCount) { error = "Incomplete VP revision"; return false; }
    const dolphindb::DATA_TYPE detailTypes[] = {
        dolphindb::DT_LONG, dolphindb::DT_DOUBLE,
        dolphindb::DT_LONG, dolphindb::DT_INT};
    for (int column = 0; column < 4; ++column)
      if (details->getColumn(column)->getType() != detailTypes[column]) {
        error = "Unexpected VP detail column type"; return false;
      }
    profile.levels.reserve(details->rows());
    for (int row = 0; row < details->rows(); ++row)
      profile.levels.push_back({details->getColumn(0)->getLong(row),
                                details->getColumn(1)->getDouble(row),
                                details->getColumn(2)->getLong(row),
                                static_cast<std::uint32_t>(details->getColumn(3)->getInt(row))});
    profile.state = MinuteBarState::Confirmed;
    return true;
  } catch (const std::exception &e) { client_->connected = false; error = e.what(); return false; }
#else
  (void)key; (void)profile; error = "DolphinDB C++ SDK was not found at build time"; return false;
#endif
}
