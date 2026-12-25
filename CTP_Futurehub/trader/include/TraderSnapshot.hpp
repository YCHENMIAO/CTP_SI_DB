#pragma once
#include "TraderTypes.hpp"
#include <array>
#include <vector>
#include <memory>
#include <atomic>
#include <optional>
namespace td {
struct Account {
    Money raw;
    double pnl, netDeposit;
    std::optional<double> marginPct, availablePct;
};
struct Key {
    std::string exchange, instrument, unit;
    char side, hedge, date;
    auto operator<=>(const Key&) const=default;
};
struct Lots {
    int today{}, yesterday{};
    double openCost{};
    bool operator==(const Lots&) const=default;
};
struct Holdings {
    std::vector<Position> rows;
    std::map<Key,Lots> totals;
};
using Instruments=std::vector<std::vector<std::string>>;
struct Stamp {
    std::time_t updated{};
    bool stale=true;
    int error=0;
};
struct Snapshot {
    bool online=false;
    std::string day;
    int front{}, session{};
    State settlement=State::Offline;
    std::array<Stamp,5> status{};
    bool ready() const {
        if(!online) return false;
        for(auto& stamp:status) if(stamp.stale || !stamp.updated) return false;
        return true;
    }
    std::vector<Account> funds;
    Holdings positions;
    std::vector<Detail> details;
    std::shared_ptr<const Instruments> contracts;
};
struct TraderSnapshot {
    std::atomic<std::shared_ptr<const Snapshot>> latest;
    void publish(const Snapshot& s) { latest.store(std::make_shared<const Snapshot>(s)); }
};
}

