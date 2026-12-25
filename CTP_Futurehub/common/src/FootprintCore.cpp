#include "FootprintCore.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <string_view>
#include <unordered_set>

namespace {
constexpr int kMaxExpansion = 8;
bool Level(double p, double tick, std::int64_t& out) {
  if (!std::isfinite(p) || p <= 0 || !std::isfinite(tick) || tick <= 0) return false;
  const long double v = static_cast<long double>(p) / tick;
  if (v < std::numeric_limits<std::int64_t>::min() ||
      v > std::numeric_limits<std::int64_t>::max()) return false;
  out = static_cast<std::int64_t>(std::llround(v)); return true;
}
struct Allocation { std::map<std::int64_t,std::int64_t> volume; int expansion=0; bool ok=false; };

Allocation Solve(std::int64_t volume, std::int64_t moment,
                 std::int64_t low, std::int64_t high,
                 std::int64_t last) {
  Allocation best;
  for (int expansion=0; expansion<=kMaxExpansion; ++expansion) {
    const auto lo=low-expansion, hi=high+expansion;
    if (hi-lo>16) break;
    if (moment < volume*lo || moment > volume*hi) continue;
    // LastPrice must receive at least one lot. Solve the remaining exact
    // moment with at most two levels; contiguous candidates make this complete.
    const std::int64_t remV=volume-1, remM=moment-last;
    if (remV==0) {
      if (remM==0 && last>=lo && last<=hi) return {{{last,1}},expansion,true};
      continue;
    }
    for (std::int64_t a=lo; a<=hi; ++a) for (std::int64_t b=a; b<=hi; ++b) {
      std::int64_t xb=0;
      if (a==b) { if (remM != remV*a) continue; }
      else { const auto numerator=remM-remV*a; if (numerator<0 || numerator%(b-a)) continue;
        xb=numerator/(b-a); if (xb<0 || xb>remV) continue; }
      Allocation candidate; candidate.ok=true; candidate.expansion=expansion;
      candidate.volume[last]++; candidate.volume[a]+=remV-xb; candidate.volume[b]+=xb;
      if (!best.ok || candidate.volume.size()<best.volume.size() ||
          (candidate.volume.size()==best.volume.size() && candidate.volume<best.volume)) best=std::move(candidate);
    }
    if (best.ok) return best;
  }
  return best;
}
}

FootprintBookState ClassifyFootprintBook(const MarketTick& p,const MarketTick& c) {
  if (c.bidPrice1==p.bidPrice1 && c.askPrice1==p.askPrice1) return FootprintBookState::Stationary;
  if (c.bidPrice1>=p.bidPrice1 && c.askPrice1>=p.askPrice1) return FootprintBookState::Up;
  if (c.bidPrice1<=p.bidPrice1 && c.askPrice1<=p.askPrice1) return FootprintBookState::Down;
  const double oldSpread=p.askPrice1-p.bidPrice1, newSpread=c.askPrice1-c.bidPrice1;
  return newSpread>oldSpread ? FootprintBookState::Widening : FootprintBookState::Narrowing;
}

bool ValidateFootprintBar(const FootprintBar& b,std::string* error) {
  auto fail=[&](const char* text){if(error)*error=text;return false;};
  if (!(b.priceTick>0) || b.volumeMultiple<=0) return fail("invalid metadata");
  if (b.buyVolumes.size()!=b.sellVolumes.size()) return fail("array length mismatch");
  std::int64_t buy=0,sell=0; for(size_t i=0;i<b.buyVolumes.size();++i){
    if(b.buyVolumes[i]<0||b.sellVolumes[i]<0)return fail("negative volume");
    buy+=b.buyVolumes[i]; sell+=b.sellVolumes[i]; }
  if(b.delta!=buy-sell)return fail("delta mismatch");
  if(b.totalVolume!=buy+sell)return fail("total mismatch"); return true;
}

FootprintBuildResult BuildFootprint(std::vector<MarketTick> ticks,std::int64_t start,
                                    double priceTick,int multiple) {
  FootprintBuildResult r; auto& bar=r.bar; bar.barStartMs=start;bar.priceTick=priceTick;bar.volumeMultiple=multiple;
  r.validMetadata=std::isfinite(priceTick)&&priceTick>0&&multiple>0;if(!r.validMetadata)return r;
  std::stable_sort(ticks.begin(),ticks.end(),[](const auto&a,const auto&b){return MakeTickOrderKey(a)<MakeTickOrderKey(b);});
  std::unordered_set<TickId> seen; std::vector<MarketTick> ordered;
  for(const auto&t:ticks) if(seen.insert(t.tickId).second) ordered.push_back(t); else ++r.duplicateCount;
  std::map<std::int64_t,std::pair<std::int64_t,std::int64_t>> levels;
  const MarketTick* previous=nullptr;
  for(const auto& cur:ordered){
    if(MinuteStart(cur.eventTimeMs)!=start){if(cur.eventTimeMs<start)previous=&cur;continue;}
    if(bar.symbol.empty()){bar.symbol=cur.symbol;bar.tradingDay=cur.tradingDay;} bar.sourceLastKey=MakeTickOrderKey(cur);
    std::int64_t dv=cur.volume; double dt=cur.turnover;
    const bool same=previous&&std::string_view(previous->tradingDay)==cur.tradingDay&&cur.volume>=previous->volume;
    if(same){dv-=previous->volume;dt-=previous->turnover;}
    if(dv<=0){previous=&cur;continue;}
    auto d=previous?AllocateInterval(*previous,cur,dv,dt,priceTick,multiple):IntervalAllocation{};
    if(d.levels.empty()){bar.unclassifiedVolume+=dv;++r.unresolvedIntervals;previous=&cur;continue;}
    for(const auto& [k,v]:d.levels){levels[k].first+=v.first;levels[k].second+=v.second;}
    bar.maximumExpansionTicks=std::max(bar.maximumExpansionTicks,d.expansion);
    bar.queueSlackVolume+=d.slack;
    ++r.solvedIntervals; previous=&cur;
  }
  if(!levels.empty()){bar.baseLevel=levels.begin()->first;const auto top=levels.rbegin()->first;
    bar.buyVolumes.assign(top-bar.baseLevel+1,0);bar.sellVolumes.assign(top-bar.baseLevel+1,0);
    for(const auto&[level,v]:levels){const auto i=static_cast<size_t>(level-bar.baseLevel);bar.buyVolumes[i]=v.first;bar.sellVolumes[i]=v.second;bar.delta+=v.first-v.second;bar.totalVolume+=v.first+v.second;}}
  return r;
}

IntervalAllocation AllocateInterval(const MarketTick& prior,const MarketTick& cur,
    int64_t dv,double dt,double priceTick,int multiple){
    IntervalAllocation out;
    const auto* previous=&prior;
    if(dv<=0||!(priceTick>0)||multiple<=0||!std::isfinite(dt))return {};
    std::int64_t last=0,b0=0,a0=0,b1=0,a1=0;
    const long double raw=dt/(static_cast<long double>(multiple)*priceTick);
    const auto moment=static_cast<std::int64_t>(std::llround(raw));
    const bool valid=previous&&dt>0&&std::isfinite(static_cast<double>(raw))&&std::abs(raw-moment)<=1e-6L&&
      Level(cur.lastPrice,priceTick,last)&&Level(previous->bidPrice1,priceTick,b0)&&Level(previous->askPrice1,priceTick,a0)&&
      Level(cur.bidPrice1,priceTick,b1)&&Level(cur.askPrice1,priceTick,a1);
    if(!valid){return {};}
    auto low=std::min({b0,a0,b1,a1,last}), high=std::max({b0,a0,b1,a1,last});
    if(high-low>16){const auto meanLow=moment/dv;const auto meanHigh=meanLow+(moment%dv!=0);low=std::min(last,meanLow);high=std::max(last,meanHigh);if(high-low>16){return {};}}
    const auto solution=Solve(dv,moment,low,high,last);
    if(!solution.ok){return {};}
    out.expansion=solution.expansion;
    const auto state=ClassifyFootprintBook(*previous,cur);
    std::int64_t buyQueue=std::max(previous->askVolume1,0),sellQueue=std::max(previous->bidVolume1,0);
    for(const auto&[level,v]:solution.volume){
      // State/quote-distance deterministic side preference, with visible queue
      // consumed first and replenishment recorded as slack.
      bool preferBuy = level>=last;
      if(state==FootprintBookState::Up)preferBuy=true; else if(state==FootprintBookState::Down)preferBuy=false;
      auto& dst=out.levels[level];
      if(preferBuy){const auto preferred=std::min(buyQueue,v);buyQueue-=preferred;const auto other=std::min(sellQueue,v-preferred);sellQueue-=other;const auto slack=v-preferred-other;dst.first+=preferred+slack;dst.second+=other;out.slack+=slack;}
      else {const auto preferred=std::min(sellQueue,v);sellQueue-=preferred;const auto other=std::min(buyQueue,v-preferred);buyQueue-=other;const auto slack=v-preferred-other;dst.second+=preferred+slack;dst.first+=other;out.slack+=slack;}
    }
    return out;
}
