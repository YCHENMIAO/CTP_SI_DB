#pragma once

#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

class InstrumentMetadataStore {
public:
  struct Metadata { double priceTick = 0.0; int volumeMultiple = 0; };
  void clear();
  void setPriceTick(std::string_view symbol, double priceTick);
  void setInstrument(std::string_view symbol, double priceTick, int volumeMultiple);
  bool getPriceTick(std::string_view symbol, double &priceTick) const;
  bool get(std::string_view symbol, Metadata &metadata) const;

private:
  mutable std::mutex mutex_;
  std::unordered_map<std::string, double> priceTicks_;
  std::unordered_map<std::string, int> volumeMultiples_;
};
