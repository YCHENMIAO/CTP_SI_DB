#include "snapshot/CtpSnapshot.h"
#include <charconv>
#include <cmath>
#include <cfloat>

using namespace std::chrono;
namespace {
int number(std::string_view v) {
    int n=0;
    auto r=std::from_chars(v.data(),v.data()+v.size(),n);
    return r.ec==std::errc{} && r.ptr==v.data()+v.size()?n:-1;
}
int dateDays(std::string_view v){
    if(v.size()!=8)return -1;
    auto y=number(v.substr(0,4)),m=number(v.substr(4,2)),d=number(v.substr(6));
    year_month_day date{year(y),month(unsigned(m)),day(unsigned(d))};
    if(!date.ok() || y<1971 || y>2099)return -1;
    return sys_days(date).time_since_epoch().count();
}
int secondsOfDay(std::string_view v){
    if(v.size()!=8 || v[2]!=':' || v[5]!=':')return -1;
    int h=number(v.substr(0,2)),m=number(v.substr(3,2)),s=number(v.substr(6));
    if(h<0||h>23||m<0||m>59||s<0||s>59)return -1;
    return h*3600+m*60+s;
}
bool missing(double x){return !std::isfinite(x)||std::abs(x)==DBL_MAX||x<=0;}
}
CtpSnapshot SnapshotNormalizer::make(const CThostFtdcDepthMarketDataField& input,
                                    uint64_t session,uint64_t seq) const {
    CtpSnapshot out{};
    out.meta={duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count(),
              0,seq,session,0,1};
    auto& r=out.raw;
    r=input;
    auto& flags=out.meta.qualityFlags;
    auto it=exchanges.find(fieldView(r.InstrumentID));
    if(it==exchanges.end()) flags|=InvalidIdentity;
    else if(!r.ExchangeID[0]){
        std::snprintf(r.ExchangeID,sizeof(r.ExchangeID),"%s",it->second.c_str());
        flags|=FilledExchange;
    }else if(fieldView(r.ExchangeID)!=it->second) flags|=InvalidIdentity;
    // CFFEX treasury futures have no night session.
    if(!r.ActionDay[0] && fieldView(r.ExchangeID)=="CFFEX"){
        std::memcpy(r.ActionDay,r.TradingDay,sizeof(r.ActionDay));
        flags|=FilledDay;
    }
    out.TradingDayDays=dateDays(fieldView(r.TradingDay));
    out.ActionDayDays=dateDays(fieldView(r.ActionDay));
    out.seconds=secondsOfDay(fieldView(r.UpdateTime));
    if(out.TradingDayDays<sys_days(2019y/January/1).time_since_epoch().count() ||
       out.TradingDayDays>=sys_days(2036y/January/1).time_since_epoch().count() ||
       out.ActionDayDays<0 || out.seconds<0 || r.UpdateMillisec<0 || r.UpdateMillisec>999)
        flags|=InvalidTime;
    else out.meta.eventTimeMs=(out.ActionDayDays*86400LL+out.seconds-8*3600)*1000+r.UpdateMillisec;
    if(missing(r.LastPrice)) flags|=MissingPrice;
    if(missing(r.BidPrice1)||missing(r.AskPrice1)) flags|=MissingBook;
    else if(r.BidPrice1>r.AskPrice1) flags|=Crossed;
    if(r.Volume<0) flags|=InvalidVolume;
    return out;
}
