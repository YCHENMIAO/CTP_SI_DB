#include "TickWal.h"
#include <filesystem>


namespace {
constexpr std::uint32_t Magic = 0x4b435457, Version = 1;
struct Header {
  std::uint32_t magic, version, count, bytes, checksum;
};
std::uint32_t Check(const char *p, std::size_t n) {
  std::uint32_t h = 2166136261U;
  for (std::size_t i = 0; i < n; ++i) {
    h ^= static_cast<unsigned char>(p[i]);
    h *= 16777619U;
  }
  return h;
}
} // namespace

TickWal::TickWal(const WalConfig &c) : config_(c) {}
TickWal::~TickWal() { close(); }
bool TickWal::open() {
  std::lock_guard<std::mutex> l(mutex_);
  std::error_code ec;
  auto parent = std::filesystem::path(config_.path).parent_path();
  if (!parent.empty())
    std::filesystem::create_directories(parent, ec);
  file_.open(config_.path,
             std::ios::in | std::ios::out | std::ios::binary | std::ios::trunc);
  readPosition_ = 0;
  return file_.is_open();
}


bool TickWal::appendBatch(const std::vector<MarketTick> &v) {
  if (v.empty())
    return true;
  std::lock_guard<std::mutex> l(mutex_);
  if (!file_)
    return false;
  Header h{Magic, Version, static_cast<std::uint32_t>(v.size()),
           static_cast<std::uint32_t>(v.size() * sizeof(MarketTick)),
           Check(reinterpret_cast<const char *>(v.data()),
                 v.size() * sizeof(MarketTick))};
  file_.clear();
  file_.seekp(0, std::ios::end);
  file_.write(reinterpret_cast<const char *>(&h), sizeof(h));
  file_.write(reinterpret_cast<const char *>(v.data()), h.bytes);
  file_.flush();
  if (!file_)
    return false;
  ++metrics_.batchesAppended;
  metrics_.ticksPending += v.size();
  return true;
}


bool TickWal::readNextBatch(std::vector<MarketTick> &v) {
  std::lock_guard<std::mutex> l(mutex_);
  if (!file_)
    return false;
  file_.clear();
  file_.seekg(readPosition_);
  Header h{};
  file_.read(reinterpret_cast<char *>(&h), sizeof(h));
  if (!file_)
    return false;
  if (h.magic != Magic || h.version != Version ||
      h.bytes != h.count * sizeof(MarketTick)) {
    ++metrics_.corruptRecords;
    return false;
  }


  v.resize(h.count);
  file_.read(reinterpret_cast<char *>(v.data()), h.bytes);
  if (!file_ ||
      Check(reinterpret_cast<const char *>(v.data()), h.bytes) != h.checksum) {
    ++metrics_.corruptRecords;
    v.clear();
    return false;
  }
  nextPosition_ = file_.tellg();
  return true;
}


void TickWal::acknowledgeBatch() {
  std::lock_guard<std::mutex> l(mutex_);
  readPosition_ = nextPosition_;
}


void TickWal::resetRuntimeWal() {
  std::lock_guard<std::mutex> l(mutex_);
  if (file_)
    file_.close();
  file_.open(config_.path,
             std::ios::in | std::ios::out | std::ios::binary | std::ios::trunc);
  readPosition_ = nextPosition_ = 0;
  metrics_.ticksPending = 0;
}


void TickWal::close() {
  std::lock_guard<std::mutex> l(mutex_);
  if (file_)
    file_.close();
}
WalMetrics TickWal::metrics() const {
  std::lock_guard<std::mutex> l(mutex_);
  return metrics_;
}
