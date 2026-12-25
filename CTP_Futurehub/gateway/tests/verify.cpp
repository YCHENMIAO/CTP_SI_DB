#include "http.hpp"
int main(){
 config("config/ddb.local.conf",',');DB db;
 if(!db.connect(cfg["ddbHost"],opt("ddbPort"),cfg["ddbUser"],cfg["ddbPassword"]))return 2;
 replay=true;
 auto r=history(db,{"TL2703",false,0,nowMs()+zone});
 auto a=run(db,"select * from "+src("orderflow_tick")+" where TradingDay=2026.09.17 and InstrumentID=`TL2703 and AlgorithmVersion=1 order by EventTime");
 map<Ms,Bar> m;
 for(int i=0;i<a->rows();i++){auto x=Row{a,i}.tick();auto &b=m[floorMin(x.t)];b.t=floorMin(x.t);b.insert(x);if(b.insert(x))return 3;}
 int errs=0,n=0;Ms v=0;
 for(auto &[t,b]:m)if(b.visible("TL2703")){
  n++;v+=b.v;auto &h=r.bars[t];
  if(h.levels!=b.levels||b.v!=h.v||b.b!=h.b||b.s!=h.s||b.u!=h.u||b.o!=h.o||b.h!=h.h||b.l!=h.l||b.c!=h.c)errs++;
 }
 cerr<<"ticks="<<a->rows()<<" minutes="<<n<<" db="<<r.bars.size()<<" volume="<<v<<" errors="<<errs<<endl;
 Bar b;Tick x{100,3,3,0,0,1,.01,{{100,{3,0}}}};b.insert(x);x.levels={{101,{0,4}}};x.v=x.s=4;x.b=0;x.px=1.01;b.insert(x);
 if(b.v!=4||b.levels.contains(100)||b.c!=1.01||b.b!=0)return 4;
 auto cond=" where tradingDay=2026.09.17 and symbol=`TL2703"s;
 auto manifest=run(db,"select * from "+src("vp_1m_manifest")+cond);
 auto vp=run(db,"select * from "+src("vp_1m")+cond);
 map<Ms,Ms> rev;
 for(int i=0;i<manifest->rows();i++){Row z{manifest,i};rev[z.n(2)]=z.n(3);}
 map<pair<Ms,Ms>,Ms> expected,actual;
 for(auto &[t,bar]:m)for(auto &[level,p]:bar.levels)expected[{t,level}]=p.first+p.second;
 for(int i=0;i<vp->rows();i++){Row z{vp,i};if(rev[z.n(2)]==z.n(3))actual[{z.n(2),z.n(4)}]=z.n(6);}
 cerr<<"VP levels="<<actual.size()<<" expected="<<expected.size()<<" matched="<<(actual==expected)<<endl;
 if(actual!=expected)++errs;
 config("config/gateway.conf",'=');
 symbols.insert("TL2703");
 Client slow;
 slow.sym="TL2703";slow.out.resize(opt("backlog")*1024+1);slow.tick();
 if(!slow.dead)return 6;
 State interrupted;
 interrupted.mark(60000,70000);
 interrupted.bars[60000].ticks[70000]=x;
 interrupted.check();
 if(!interrupted.gap)return 7;
 interrupted.bars[60000].ticks[65000]=x;
 interrupted.check();
 if(interrupted.gap)return 8;
 cerr<<"slow queue and gap checks passed"<<endl;
 for(int kind:{0,1}){
  auto data=run(db,kind?"select top 3 * from orderflow_tick_stream":"select top 3 * from ctp_snapshot_stream");
  streamRows(data,kind);cerr<<"stream sample "<<kind<<" rows="<<data->rows()<<endl;
 }
 return errs||!n||n!=int(r.bars.size());
}
