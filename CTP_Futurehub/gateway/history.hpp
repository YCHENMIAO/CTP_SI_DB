#pragma once
#include "db.hpp"
using Answer=shared_ptr<Result>;
using Future=shared_future<Answer>;
struct Task{Request q;promise<Answer> reply;};
mutex jobsLock;
deque<Task> jobs;
struct Cached{Future future;Ms expires;size_t bytes;};
map<string,Cached> cache;
size_t cacheBytes=0;
Future request(Request q){
 auto key=(replay?"sample":q.sym)+to_string(q.bubbles)+"/"+to_string(q.from)+"/"+to_string(q.to)+"/"+to_string(q.limit);
 lock_guard lock(jobsLock);
 auto now=nowMs();
 for(auto it=cache.begin();it!=cache.end();){
  if(it->second.expires<=now){cacheBytes-=it->second.bytes;it=cache.erase(it);}else ++it;
 }
 if(cache.contains(key))return cache.at(key).future;
 if(jobs.size()>=64)throw runtime_error("busy");
 jobs.push_back({q,{}});auto f=jobs.back().reply.get_future().share();
 cache[key]={f,now+10000,0};return f;
}
void historian(){
 DB db;Ms retry=0;
 while(!stopping){
  optional<Task> task;
  try{
   if(!dbOK&&nowMs()>=retry){dbOK=login(db);retry=nowMs()+3000;}
   {lock_guard lock(jobsLock);if(!jobs.empty()){task.emplace(move(jobs.front()));jobs.pop_front();}}
   if(!task){this_thread::sleep_for(15ms);continue;}
   if(!dbOK)throw runtime_error("offline");
   auto res=make_shared<Result>(history(db,task->q));
   size_t bytes=res->prints.capacity()+512;
   for(auto &[_,b]:res->bars)bytes+=512+80*b.levels.size();
   {lock_guard lock(jobsLock);
    task->reply.set_value(res);
    for(auto &[_,c]:cache)if(!c.bytes&&c.future.wait_for(0ms)==future_status::ready&&c.future.get()==res){
     c.bytes=bytes;cacheBytes+=bytes;break;
    }
    while(cacheBytes>size_t(opt("cache"))*1048576&&!cache.empty()){
     auto it=min_element(cache.begin(),cache.end(),[](auto&a,auto&b){return a.second.expires<b.second.expires;});
     cacheBytes-=it->second.bytes;cache.erase(it);
    }
   }
  }catch(...){
   dbOK=false;db.close();retry=nowMs()+1500;
   if(task){auto r=make_shared<Result>();r->error=true;task->reply.set_value(r);}
   cerr<<"history unavailable\n";
  }
 }
}
struct State{
 map<Ms,Bar> bars;
 Ms depthTime=0,arrival=0;
 string depth;
 bool gap=false;
 Ms gapStart=0,gapEnd=0;
 set<Ms> expired;
 map<Ms,Ms> liveAt;
 void mark(Ms first,Ms last){
  if(!gap)++gaps;
  gap=true;gapStart=gapStart?min(first,gapStart):first;gapEnd=max(last,gapEnd);
 }
 void check(){
  if(!gap||!gapStart||!expired.empty())return;
  Ms prev=gapStart;
  for(auto it=bars.lower_bound(floorMin(gapStart));it!=bars.end()&&it->first<=gapEnd;++it)
   for(auto &[t,_]:it->second.ticks)if(t>prev&&t<=gapEnd){
    if(t-prev>5000)return;
    prev=t;
   }
  if(prev>=gapEnd){gap=false;gapStart=gapEnd=0;}
 }
};
map<string,State> state;
mutex viewLock;
deque<pair<string,Bar>> corrected;
void invalidateHistory(){
 lock_guard lock(jobsLock);cache.clear();cacheBytes=0;
}
atomic<Ms> audits{},mismatches{},generation{};
void reconcile(){
 DB db;
 Ms next=0,checkAfter=0;
 while(!stopping){
  this_thread::sleep_for(200ms);
  if(!connected)continue;
  if(nowMs()>=checkAfter){
   checkAfter=nowMs()+5000;
   Ms a=seen[0],b=seen[1];
   if(max(a,b)>nowMs()-3000 && min(a,b)<nowMs()-12000 && min(a,b)>0){
    connected=false;continue;
   }
  }
  if(!repair&&nowMs()<next)continue;
  bool restore=repair.exchange(false);
  try{
   if(!login(db))throw runtime_error("login");
   Ms end=floorMin(nowMs()+zone),start=end-(opt("audit")/60+2)*minuteMs;
   string syms;for(auto&s:symbols)syms+="`"+s;
   set<string> bad;
   map<string,set<Ms>> revisions;
   {
    lock_guard lock(viewLock);
    for(auto &[s,v]:state)if(!v.expired.empty())revisions[s]=v.expired;
   }
   if(!restore){
    ++audits;
    auto rows=run(db,"select symbol,barStart,volume,buyVolume,sellVolume,lastEventTime from "+src("bar_1m")+" where tradingDay>=date("+stamp(start-86400000)+") and symbol in "+syms+" and algorithmVersion=1 and barStart>="+stamp(start)+" and barStart<"+stamp(end-minuteMs));
    lock_guard lock(viewLock);
    set<pair<string,Ms>> found;
    for(int i=0;i<rows->rows();i++){
     Row r{rows,i};auto s=r.str(0);Ms t=r.n(1);found.emplace(s,t);
     auto &bars=state[s].bars;
     if(!bars.contains(t)){revisions[s].insert(t);continue;}
     auto &b=bars.at(t);if(b.v!=r.n(2)||b.b!=r.n(3)||b.s!=r.n(4)||b.last!=r.n(5)){bad.insert(s);revisions[s].insert(t);}
    }
    for(auto &[s,v]:state)for(auto &[t,b]:v.bars)
     if(t>=start&&t<end-minuteMs&&b.visible(s)&&!found.contains({s,t})){v.gap=true;v.expired.insert(t);}
    mismatches+=bad.size();
   }
   for(auto &[s,times]:revisions){
    auto result=history(db,{s,false,0,*times.rbegin()+minuteMs,min<Ms>(500,1+(*times.rbegin()-*times.begin())/minuteMs)});
    lock_guard lock(viewLock);
    for(auto t:times)if(result.bars.contains(t))corrected.emplace_back(s,move(result.bars.at(t)));
   }
   if(restore||!bad.empty()||!revisions.empty())invalidateHistory();
   if(restore){
    start=end-5*minuteMs;
    Ms fence=nowMs();
    auto a=run(db,"select * from "+src("orderflow_tick")+" where InstrumentID in "+syms+" and "+filter(start,end+minuteMs)+" order by EventTime");
    for(int i=0;i<a->rows();i++){Row r{a,i};enqueue({r.str(3),r.tick(),{},fence,true});}
    ++generation;
   }
   db.close();if(!next||!restore)next=nowMs()+opt("audit")*1000LL;
  }catch(...){db.close();repair=true;cerr<<"audit deferred\n";this_thread::sleep_for(3s);}
 }
}
