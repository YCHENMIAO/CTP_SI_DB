#include "orderflow/Engine.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <cfloat>
namespace flow {
namespace {
bool good(double x){return std::isfinite(x)&&std::abs(x)<1e18;}
bool price(double x){return good(x)&&x>0&&x<1e9;}
double clean(double x){return good(x)?x:NAN;}
}
Spec instrument(const std::string& symbol,const std::string& exchange,int day){
    std::ifstream in(std::string(FUTURES_ROOT)+"/config/instruments.csv");
    std::string line,p,e;
    int from,latest=0;
    Spec s{},best{};
    while(getline(in,line)){
        if(line.empty()||line[0]=='#')continue;
        std::replace(line.begin(),line.end(),',',' ');
        std::istringstream row(line);
        if(!(row>>p>>e>>s.tick>>s.multiple>>from)||!price(s.tick)||s.multiple<=0)
            throw std::runtime_error("Bad config/instruments.csv");
        if(symbol.substr(0,symbol.find_first_of("0123456789"))==p&&exchange==e&&from<=day&&from>latest){
            latest=from;best=s;
        }
    }
    if(!latest)throw std::runtime_error("Missing contract metadata for "+symbol);
    return best;
}
Input adapt(const CtpSnapshot& s){
    Input x{};
    auto& t=x.t;
    auto& r=s.raw;
    x.day=s.TradingDayDays;x.action=s.ActionDayDays;
    std::memcpy(t.tradingDay,r.TradingDay,8);
    std::memcpy(t.actionDay,r.ActionDay,8);
    std::snprintf(t.symbol,sizeof t.symbol,"%.30s",r.InstrumentID);
    std::snprintf(t.exchange,sizeof t.exchange,"%.8s",r.ExchangeID);
    t.eventTimeMs=s.meta.eventTimeMs+28800000; // DDB timestamps use exchange wall time
    t.recvTimeMs=s.meta.recvTimeNs/1000000+28800000;
    t.lastPrice=clean(r.LastPrice);t.volume=r.Volume;t.turnover=clean(r.Turnover);
    t.openInterest=clean(r.OpenInterest);t.bidPrice1=clean(r.BidPrice1);t.askPrice1=clean(r.AskPrice1);
    t.bidVolume1=r.BidVolume1;t.askVolume1=r.AskVolume1;
    t.tickId=BuildTickId(t);
    return x;
}
void Tick::validate()const{
    if(prices.size()!=buys.size()||buys.size()!=sells.size()||volume!=buy+sell+unknown||unknown<0)
        throw std::runtime_error("Tick conservation error");
    I b=0,s=0;
    for(size_t i=0;i<prices.size();++i){
        if(buys[i]<0||sells[i]<0||(i&&prices[i]<=prices[i-1]))throw std::runtime_error("Bad tick levels");
        b+=buys[i];s+=sells[i];
    }
    if(b!=buy||s!=sell)throw std::runtime_error("Side volume mismatch");
}
Tick classify(const Input* prev,const Input& x,Spec spec){
    Tick a{};
    a.in=x;a.spec=spec;a.avg=NAN;
    auto& t=x.t;
    if(!price(t.lastPrice))a.flags|=BadPrice;
    if(!prev||prev->day!=x.day){a.flags|=Baseline;return a;}
    auto& p=prev->t;
    if(t.volume<p.volume||p.volume<0){a.flags|=Reset;return a;}
    a.volume=t.volume-p.volume;
    if(good(t.openInterest)&&good(p.openInterest))a.oi=t.openInterest-p.openInterest;
    if(good(t.turnover)&&good(p.turnover)&&t.turnover>=p.turnover)a.turnover=t.turnover-p.turnover;
    else a.flags|=MissingAmount;
    if(!a.volume)return a;
    if(a.turnover>0)a.avg=a.turnover/spec.multiple/a.volume;
    if(price(p.bidPrice1)&&price(p.askPrice1)&&price(t.bidPrice1)&&price(t.askPrice1)&&
       p.bidPrice1<=p.askPrice1&&t.bidPrice1<=t.askPrice1&&price(t.lastPrice)&&
       a.turnover>0&&a.turnover/spec.multiple/spec.tick<9e18){
        a.state=int(ClassifyFootprintBook(p,t));
        auto d=AllocateInterval(p,t,a.volume,a.turnover,spec.tick,spec.multiple);
        a.slack=d.slack;a.expansion=d.expansion;
        for(auto& [level,pair]:d.levels){
            auto [b,s]=pair;
            if(!b&&!s)continue;
            a.prices.push_back(level);a.buys.push_back(b);a.sells.push_back(s);
            a.buy+=b;a.sell+=s;
        }
    }
    a.unknown=a.volume-a.buy-a.sell;
    if(a.unknown)a.flags|=Unresolved;
    a.validate();
    return a;
}
void Bar::add(const Tick& a){
    auto& t=a.in.t;
    if(!count){first=a.in;spec=a.spec;start=MinuteStart(t.eventTimeMs);}
    last=a.in;++count;
    if(price(t.lastPrice)){
        if(!open)open=high=low=t.lastPrice;
        close=t.lastPrice;high=std::max(high,close);low=std::min(low,close);
    }
    volume+=a.volume;turnover+=a.turnover;oi+=a.oi;
    buy+=a.buy;sell+=a.sell;unknown+=a.unknown;slack+=a.slack;
    expansion=std::max(expansion,a.expansion);
    for(size_t i=0;i<a.prices.size();++i){
        auto& l=vp[a.prices[i]];
        l.buy+=a.buys[i];l.sell+=a.sells[i];++l.count;
    }
}
void Bar::finish(){
    if(volume!=buy+sell+unknown)throw std::runtime_error("Bar conservation error");
    if(vp.empty())return;
    I base=vp.begin()->first, size=vp.rbegin()->first-base+1;
    if(size>65535)throw std::runtime_error("Footprint span too large");
    buys.assign(size,0);sells.assign(size,0);
    for(auto& [k,l]:vp){buys[k-base]=l.buy;sells[k-base]=l.sell;}
}
void Engine::accept(Tick a){
    a.validate();
    auto ts=a.in.t.eventTimeMs;
    if(a.volume)bubbles[ts]={ts,a.in.t.lastPrice,a.buy,a.sell,a.volume};
    else bubbles.erase(ts);
    timeline[ts]=std::move(a);
    dirty.insert(ts);
}
void Engine::update(Input x,Spec spec){
    auto key=x.t.eventTimeMs;
    auto it=timeline.lower_bound(key);
    const Input* prev=it==timeline.begin()?nullptr:&std::prev(it)->second.in;
    accept(classify(prev,x,spec));
    // A replacement affects its own increment and the next interval.
    auto next=timeline.upper_bound(key);
    if(next!=timeline.end())accept(classify(&x,next->second.in,next->second.spec));
}
Result Engine::flush(I now,bool live){
    Result r;
    std::set<I> minutes;
    for(auto ts:dirty){
        r.ticks.push_back(timeline.at(ts));minutes.insert(MinuteStart(ts));
    }
    dirty.clear();
    for(auto start:minutes){
        Bar b{};
        for(auto i=timeline.lower_bound(start);i!=timeline.end()&&i->first<start+60000;++i)b.add(i->second);
        // Keep auction and close fills. Ignore out-of-session status-only TL quotes.
        auto m=start/60000%1440;
        if(!b.volume && std::string_view(b.first.t.symbol).starts_with("TL") &&
           !(m>=570 && m<690) && !(m>=780 && m<915)){
            cache.erase(start);
            continue;
        }
        b.finish();cache[start]=std::move(b);
    }
    for(auto& [start,b]:cache){
        if(!b.revision&&(!live||now>=start+62000)){
            b.revision=now;
            r.bars.push_back(b);
        }
    }
    return r;
}
}
