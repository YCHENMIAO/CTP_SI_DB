#pragma once
#include "FootprintCore.h"
#include "snapshot/CtpSnapshot.h"
#include <map>
#include <set>
#include <optional>
#include <vector>

namespace flow {
using I = int64_t;
using Levels = std::vector<I>;
struct Spec {double tick; int multiple;};
struct Input {
    MarketTick t;
    int day{},action{};
};
Input adapt(const CtpSnapshot&);
Spec instrument(const std::string& symbol,const std::string& exchange,int day);
enum Flags { Baseline=1, Reset=2, Unresolved=4, BadPrice=8, MissingAmount=16, Gap=32 };
struct Tick {
    Input in;
    Spec spec{};
    I volume{},buy{},sell{},unknown{},slack{};
    double turnover{},oi{},avg{};
    Levels prices,buys,sells;
    int state=-1, expansion=0,flags=0;
    void validate() const;
};
struct Bubble {I time;double price;I buy,sell,volume;};
struct Level {I buy{},sell{};int count{};};
struct Bar {
    Input first,last;
    Spec spec{};
    I start{},volume{},buy{},sell{},unknown{},slack{},count{},revision{};
    double open{},high{},low{},close{},turnover{},oi{};
    int expansion{};
    std::map<I,Level> vp;
    Levels buys,sells;
    void add(const Tick&);
    void finish();
};
struct Result {std::vector<Tick> ticks;std::vector<Bar> bars;};
Tick classify(const Input* prev,const Input&,Spec);
struct Engine {
    std::map<I,Tick> timeline;
    std::map<I,Bar> cache;
    std::map<I,Bubble> bubbles;
    std::set<I> dirty;
    void update(Input,Spec);
    void accept(Tick);
    Result flush(I now,bool live);
};
}
