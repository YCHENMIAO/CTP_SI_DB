#pragma once
#include "ThostFtdcUserApiStruct.h"
#include "SpscRingBuffer.h"
#include <chrono>
#include <cstring>
#include <map>
#include <string>
#include <type_traits>

struct SnapshotMetadata {
    int64_t recvTimeNs, eventTimeMs;
    uint64_t sequence, sessionId;
    uint32_t qualityFlags;
    uint16_t sourceId;
};
enum Quality : unsigned {
    InvalidIdentity=1, InvalidTime=2, MissingPrice=4, Crossed=8,
    FilledExchange=16, FilledDay=32, InvalidVolume=64, MissingBook=128
};
struct CtpSnapshot {
    CThostFtdcDepthMarketDataField raw;
    SnapshotMetadata meta;
    int TradingDayDays, ActionDayDays, seconds;
    bool valid() const {return !(meta.qualityFlags & (InvalidIdentity|InvalidTime));}
};
static_assert(std::is_trivially_copyable_v<CtpSnapshot>);
template<size_t N> std::string_view fieldView(const char (&s)[N]){
    return {s,strnlen(s,N)};
}
struct SnapshotNormalizer {
    std::map<std::string,std::string,std::less<>> exchanges;
    CtpSnapshot make(const CThostFtdcDepthMarketDataField&,uint64_t,uint64_t) const;
};
struct SnapshotDispatcher {
    SpscRingBuffer<CtpSnapshot> storage,invalid{4096};
    explicit SnapshotDispatcher(size_t n):storage(n){}
    bool publish(const CtpSnapshot& s){
        return (s.valid()?storage:invalid).tryPush(s);
    }
};
