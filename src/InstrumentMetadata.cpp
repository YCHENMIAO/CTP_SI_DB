#include "InstrumentMetadata.h"

#include <cmath>

void InstrumentMetadataStore::clear() {
  std::lock_guard lock(mutex_);
  priceTicks_.clear();
  volumeMultiples_.clear();
}

void InstrumentMetadataStore::setInstrument(std::string_view symbol,
                                            double priceTick,
                                            int volumeMultiple) {
  if (symbol.empty() || !std::isfinite(priceTick) || priceTick <= 0.0 ||
      volumeMultiple <= 0) return;
  std::lock_guard lock(mutex_);
  const std::string key(symbol);
  priceTicks_[key] = priceTick;
  volumeMultiples_[key] = volumeMultiple;
}

void InstrumentMetadataStore::setPriceTick(std::string_view symbol,
                                           double priceTick) {
  if (symbol.empty() || !std::isfinite(priceTick) || priceTick <= 0.0)
    return;
  std::lock_guard lock(mutex_);
  priceTicks_[std::string(symbol)] = priceTick;
}

bool InstrumentMetadataStore::get(std::string_view symbol,
                                  Metadata &metadata) const {
  std::lock_guard lock(mutex_);
  const std::string key(symbol);
  const auto tick = priceTicks_.find(key);
  const auto multiple = volumeMultiples_.find(key);
  if (tick == priceTicks_.end() || multiple == volumeMultiples_.end()) return false;
  metadata = {tick->second, multiple->second};
  return true;
}

bool InstrumentMetadataStore::getPriceTick(std::string_view symbol,
                                           double &priceTick) const {
  std::lock_guard lock(mutex_);
  const auto found = priceTicks_.find(std::string(symbol));
  if (found == priceTicks_.end())
    return false;
  priceTick = found->second;
  return true;
}
