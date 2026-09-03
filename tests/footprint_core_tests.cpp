#include "FootprintCore.h"
#include <cassert>
#include <cstring>

namespace { MarketTick T(TickId id,long long ms,long long vol,double turn,double last,
 double bid,int bv,double ask,int av){MarketTick t{};t.tickId=id;t.eventTimeMs=ms;t.recvTimeMs=ms+id;t.volume=vol;t.turnover=turn;t.lastPrice=last;t.bidPrice1=bid;t.bidVolume1=bv;t.askPrice1=ask;t.askVolume1=av;std::strcpy(t.symbol,"si2609");std::strcpy(t.tradingDay,"20260827");return t;} }
int main(){
  // multiplier=5, tick=5: ten new lots with moment 20103 require levels
  // 2010 and 2011, while LastPrice 10055 (level 2011) receives a lot.
  auto pre=T(1,119900,100,500000,10050,10045,5,10055,5);
  auto cur=T(2,120100,110,1002575,10055,10050,4,10060,4);
  auto r=BuildFootprint({cur,pre,cur},120000,5,5);
  assert(r.validMetadata&&r.duplicateCount==1&&r.solvedIntervals==1);
  assert(r.bar.totalVolume==10&&r.bar.unclassifiedVolume==0);
  std::string error;assert(ValidateFootprintBar(r.bar,&error));
  long long moment=0;for(size_t i=0;i<r.bar.buyVolumes.size();++i)
    moment+=(r.bar.baseLevel+static_cast<long long>(i))*(r.bar.buyVolumes[i]+r.bar.sellVolumes[i]);
  assert(moment==20103);
  assert(ClassifyFootprintBook(pre,cur)==FootprintBookState::Up);
  auto stationary=pre;assert(ClassifyFootprintBook(pre,stationary)==FootprintBookState::Stationary);
  auto down=pre;down.bidPrice1-=5;down.askPrice1-=5;assert(ClassifyFootprintBook(pre,down)==FootprintBookState::Down);
  auto wide=pre;wide.bidPrice1-=5;wide.askPrice1+=5;assert(ClassifyFootprintBook(pre,wide)==FootprintBookState::Widening);
  auto narrow=pre;narrow.bidPrice1+=5;narrow.askPrice1-=5;assert(ClassifyFootprintBook(pre,narrow)==FootprintBookState::Narrowing);
  assert(!BuildFootprint({pre,cur},120000,5,0).validMetadata);
}
