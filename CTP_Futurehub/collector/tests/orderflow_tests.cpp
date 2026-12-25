#include "orderflow/Engine.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
using namespace flow;
int main(){
    Input x{};
    x.day=20000;x.action=x.day;
    auto& t=x.t;
    std::strcpy(t.tradingDay,"20260917");
    std::strcpy(t.symbol,"TL2703");
    std::strcpy(t.exchange,"CFFEX");
    Spec spec=instrument(t.symbol,t.exchange,20260917);
    assert(spec.tick==0.01&&spec.multiple==10000);
    const I start=x.day*86400000LL+34200000;
    t.eventTimeMs=start+58000;t.tickId=1;
    t.bidPrice1=99.99;t.askPrice1=t.lastPrice=100;
    t.bidVolume1=t.askVolume1=50;
    t.volume=100;t.turnover=100000000;
    Engine e;
    e.update(x,spec);
    auto initial=e.flush(start+59000,true);
    assert(initial.ticks.front().flags&Baseline);
    auto before=x;
    t.eventTimeMs=start+59500;t.volume=115;t.turnover=115000000;t.tickId=2;
    e.update(x,spec);
    auto middle=x;
    auto legacy=BuildFootprint({before.t,middle.t},start,spec.tick,spec.multiple).bar;
    auto delta=classify(&before,x,spec);
    assert(delta.buy==legacy.totalVolume&&delta.buy-delta.sell==legacy.delta);
    t.eventTimeMs=start+60000;t.volume=120;t.turnover=120000000;t.tickId=3;
    e.update(x,spec);
    assert(e.flush(start+61999,true).bars.empty());
    auto ready=e.flush(start+62000,true);
    assert(ready.bars.size()==1&&ready.bars.front().volume==15);
    middle.t.volume=110;middle.t.turnover=110000000;
    e.update(middle,spec);
    auto corrected=e.flush(start+63000,true);
    assert(corrected.bars.size()==1&&corrected.bars[0].volume==10);
    assert(corrected.ticks.size()==2&&corrected.ticks.back().volume==10);
    assert(e.cache.at(start+60000).volume==10);
    assert(e.bubbles.size()==2&&e.bubbles.at(start+59500).volume==10);
    assert(e.flush(start+122000,true).bars.size()==1);
    assert(e.flush(start+122001,true).bars.empty());
    auto reset=classify(&x,before,spec);
    assert(reset.flags&Reset);assert(reset.volume==0);
    auto noBook=x;noBook.t.askPrice1=NAN;
    auto un=classify(&middle,noBook,spec);
    assert(un.unknown==10&&un.buy==0&&un.sell==0);
    auto next=x;next.day++;
    assert(classify(&x,next,spec).flags&Baseline);
    auto same=classify(&x,x,spec);
    assert(!same.volume&&same.prices.empty());
    Engine replay;
    replay.update(before,spec);replay.update(middle,spec);replay.update(x,spec);
    auto final=replay.flush(start+122001,false);
    assert(final.bars.size()==2);
    for(auto& b:final.bars){
        auto& original=e.cache.at(b.start);
        assert(b.volume==original.volume&&b.buys==original.buys&&b.sells==original.sells);
    }
    std::cout<<"L1 regression, baseline, reset, corrections, timer and replay OK\n";
}
