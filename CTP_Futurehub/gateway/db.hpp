#pragma once
#include "model.hpp"
#include <DolphinDB.h>
#include <Streaming.h>
using DB=dolphindb::DBConnection;
using Table=dolphindb::ConstantSP;
string src(string name){return "loadTable(\"dfs://market_tick\",`"+name+")";}
string host,user,pass;
int port;
bool login(DB& db){return db.connect(host,port,user,pass);}
Table run(DB&db,string sql){++queries;return db.run(sql);}
struct Row{
 Table a;int i;
 auto col(int j){return a->getColumn(j);}
 Ms n(int j){return col(j)->isNull(i)?0:col(j)->getLong(i);}
 double d(int j){return col(j)->isNull(i)?0:col(j)->getDouble(i);}
 string str(int j){return col(j)->getString(i);}
 Tick tick(){
  Tick x{n(6),n(11),n(15),n(16),n(18),d(7),d(19),{}};
  auto l=col(21)->get(i),b=col(22)->get(i),s=col(23)->get(i);
  for(int k=0;k<l->size();k++)if(!l->isNull(k)){
   auto buy=b->getLong(k),sell=s->getLong(k);
   if(buy||sell)x.levels[l->getLong(k)]={buy,sell};
  }
  return x;
 }
 string depth(){
  string rows;
  for(int j=22;j<42;j+=4){
   auto price=[&](int k){return d(k)>0?number(d(k)):"null";};
   add(rows,"["+price(j)+","+to_string(n(j+1))+","+price(j+2)+","+to_string(n(j+3))+"]");
  }
  return "["+rows+"]";
 }
 Ms stamp(){return n(43)*86400000+n(20)*1000+n(21);}
};
void streamRows(Table a,int kind){
 Ms recv=nowMs();seen[kind]=recv;received[kind]+=a->rows();
 for(int i=0;i<a->rows();i++){
  Row r{a,i};auto sym=r.str(kind?3:44);if(!symbols.contains(sym))continue;
  if(kind){if(r.n(27)==1)enqueue({sym,r.tick(),{},recv});}
  else{Tick x;x.t=r.stamp();enqueue({sym,x,r.depth(),recv});}
 }
}
void streams(){
 string tables[]={"ctp_snapshot_stream","orderflow_tick_stream"},actions[]={"gateway_snapshot","gateway_orderflow"};
 while(!stopping){
  dolphindb::ThreadedClient client(0);
  int count=0;Ms began=nowMs();
  vector<dolphindb::ThreadSP> workers;
  try{
   for(int j=0;j<2;j++){
    dolphindb::MessageHandler handler=[j](dolphindb::Message m){
     try{streamRows(m,j);}catch(...){++dropped;repair=true;}
    };
    auto th=client.subscribe(host,port,handler,tables[j],actions[j],-1,false,nullptr,true,false,user,pass);
    if(th.isNull())throw runtime_error("subscribe");
    workers.push_back(th);++count;
   }
   seen[0]=seen[1]=0;connected=true;repair=true;
   while(!stopping&&connected){for(auto w:workers)if(w->isComplete())connected=false;
    if(nowMs()-began>15000&&((!seen[0]&&seen[1]>nowMs()-3000)||(!seen[1]&&seen[0]>nowMs()-3000)))connected=false;
    this_thread::sleep_for(200ms);}
  }catch(...){cerr<<"subscription unavailable, retrying\n";}
  connected=false;
  for(int j=0;j<count;j++)try{client.unsubscribe(host,port,tables[j],actions[j]);}catch(...){}
  client.exit();
  if(!stopping)this_thread::sleep_for(2s);
 }
}
struct Request{string sym;bool bubbles=false;Ms from=0,to=0,limit=500;};
struct Result{map<Ms,Bar> bars;string prints;bool error=false;};
string stamp(Ms t){return "timestamp("+to_string(t)+"l)";}
string filter(Ms a,Ms b){
 return "TradingDay>=date("+stamp(a-86400000)+") and TradingDay<=date("+stamp(b+604800000)+") and AlgorithmVersion=1 and EventTime>="+stamp(a)+" and EventTime<"+stamp(b);
}
Result history(DB&db,Request q){
 Result out;
 string sym=replay?"TL2703":q.sym;
 if(q.bubbles){
  auto a=run(db,"select * from "+src("orderflow_tick")+" where InstrumentID=`"+sym+" and "+filter(q.from,q.to)+" and VolumeDelta>="+to_string(q.limit)+" order by EventTime");
  for(int i=0;i<a->rows();i++)add(out.prints,Row{a,i}.tick().prints(q.limit));
  return out;
 }
 string condition=" where symbol=`"+sym+" and algorithmVersion=1 and barStart<"+stamp(q.to);
 if(replay)condition+=" and tradingDay=2026.09.17";
 auto a=run(db,"select top "+to_string(q.limit)+" * from "+src("bar_1m")+condition+" order by barStart desc");
 if(!a->rows())return out;
 auto f=run(db,"select * from "+src("footprint_1m")+condition+" and barStart>="+stamp(Row{a,a->rows()-1}.n(3)));
 map<Ms,int> idx;
 for(int i=0;i<f->rows();i++)idx[Row{f,i}.n(2)]=i;
 for(int i=0;i<a->rows();i++){
  Row r{a,i};Ms t=r.n(3);
  if(!idx.contains(t)||r.d(7)<=0)continue;
  Row z{f,idx[t]};Bar b;b.t=t;b.closed=true;b.step=z.d(3);
  b.o=r.d(4);b.h=r.d(5);b.l=r.d(6);b.c=r.d(7);b.v=r.n(18);b.b=r.n(21);b.s=r.n(22);b.u=r.n(24);b.last=r.n(15);
  if(b.last!=z.n(14)||b.b-b.s!=z.n(8)||b.v!=z.n(9)+z.n(10))throw runtime_error("minute mismatch");
  auto buys=z.col(6)->get(z.i),sells=z.col(7)->get(z.i);
  for(int k=0;k<buys->size();k++)if(!buys->isNull(k)&&(buys->getLong(k)||sells->getLong(k)))
    b.levels[z.n(5)+k]={buys->getLong(k),sells->getLong(k)};
  out.bars.emplace(t,move(b));
 }
 return out;
}
void playback(){
 try{
  DB db;if(!login(db))throw runtime_error("login");
  string cond=" where TradingDay=2026.09.17 and InstrumentID=`TL2703";
  auto a=run(db,"select * from "+src("orderflow_tick")+cond+" and AlgorithmVersion=1 order by EventTime");
  auto f=run(db,"select * from "+src("ctp_snapshot")+cond);
  map<Ms,string> book;
  for(int i=0;i<f->rows();i++){Row r{f,i};book[r.stamp()]=r.depth();}
  cerr<<"replay ticks="<<a->rows()<<" depth="<<book.size()<<endl;
  if(!a->rows()||!book.size())throw runtime_error("no sample");
  connected=true;repair=false;
  auto start=steady_clock::now();
  for(int i=0;i<a->rows()&&!stopping;i++){
   auto x=Row{a,i}.tick();clockMs=x.t;
   auto recv=nowMs();
   for(auto &s:symbols){
    if(book.contains(x.t)){enqueue({s,x,book[x.t],recv});++received[0];seen[0]=recv;}
    enqueue({s,x,{},recv});++received[1];seen[1]=recv;
   }
   this_thread::sleep_until(start+=500ms);
  }
 }catch(...){cerr<<"replay failed\n";}
 connected=false;
}
