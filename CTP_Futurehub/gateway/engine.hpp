#pragma once
#include "history.hpp"
mutex outputLock;
deque<pair<string,string>> output;
map<string,int> viewers;
atomic<bool> overflow{};
void publish(const string &s,string body){
 lock_guard lock(outputLock);
 if(output.size()>8192){output.clear();overflow=true;}
 output.emplace_back(s,move(body));
}
Ms marketTime(){return replay?clockMs.load():nowMs()+zone;}
string barMessage(string type,const Bar &b,Ms recv,const Levels* old=nullptr){
 return "{\"type\":"+quote(type)+",\"received\":"+to_string(recv)+",\"base\":"+to_string(b.rev-1)+",\"bar\":"+b.json(old)+"}";
}
string depthMessage(const State& v){
 return "{\"type\":\"depth_snapshot\",\"time\":"+to_string(v.depthTime)+",\"rows\":"+v.depth+"}";
}
void compute(){
 Ms next=0;
 while(!stopping){
  deque<Event> batch;
  {lock_guard lock(inputLock);batch.swap(input);}
  if(batch.empty()&&nowMs()<next){this_thread::sleep_for(2ms);continue;}
  lock_guard lock(viewLock);
  while(!corrected.empty()){
   auto [s,b]=move(corrected.front());corrected.pop_front();
   auto &v=state[s];auto &old=v.bars[b.t];
   if(old.last>b.last)continue;
   b.rev=old.rev+1;b.compact=true;
   old=move(b);v.expired.erase(old.t);
   if(v.expired.empty()&&!v.gapStart)v.gap=false;
   if(viewers[s])publish(s,barMessage("bar_replace",old,0));
  }
  for(auto &e:batch){
   auto &s=e.sym;auto &v=state[s];auto &x=e.x;
   bool show=viewers[s]>0;
   if(!e.depth.empty()){
    if(x.t>=v.depthTime){v.depthTime=x.t;v.depth=move(e.depth);if(show)publish(s,depthMessage(v));}
    continue;
   }
   auto &m=v.bars;Ms t=floorMin(x.t);
   if(!m.empty()&&(t<m.rbegin()->first-5*minuteMs||(m.contains(t)&&m.at(t).compact))){
    if(!e.restoring){v.expired.insert(t);v.gap=true;repair=true;}
    continue;
   }
   if(!e.restoring){
    if(!m.empty()&&x.t>m.rbegin()->second.last+5000&&t/86400000==m.rbegin()->first/86400000){
     auto min=t/60000%1440;
     if((min>570&&min<690)||(min>780&&min<915)){
      v.mark(m.rbegin()->second.last,x.t);if(!replay)repair=true;
     }
    }
    v.arrival=e.recv;v.liveAt[x.t]=e.recv;
   }
   if(!m.empty()&&t>m.rbegin()->first){
    auto &prev=m.rbegin()->second;
    if(!prev.closed){prev.closed=true;++prev.rev;if(show&&prev.visible(s))publish(s,barMessage("bar_close",prev,0));}
   }
   auto &b=m[t];b.t=t;
   if(e.restoring&&v.liveAt.contains(x.t)&&v.liveAt.at(x.t)>=e.recv-2500)continue;
   auto old=show?b.levels:Levels{};
   bool before=b.visible(s);
   if(!b.insert(x))continue;
   b.closed=b.closed||t<m.rbegin()->first||t+60000+opt("grace")<=marketTime();
   if(show&&b.visible(s)){
    bool patch=before&&!b.closed&&!e.restoring;
    publish(s,barMessage(patch?"bar_patch":(before?"bar_replace":"bar_snapshot"),b,e.restoring?0:e.recv,patch?&old:nullptr));
    publish(s,"{\"type\":\"bubble_update\",\"timeMs\":"+to_string(x.t)+",\"trades\":["+x.prints()+"]}");
   }else if(show&&before)publish(s,"{\"type\":\"bar_remove\",\"time\":"+to_string(t/1000)+"}");
  }
  if(nowMs()>=next){
   next=nowMs()+100;
   for(auto &[s,v]:state)if(!v.bars.empty()){
    auto &m=v.bars;auto &b=m.rbegin()->second;
    if(!b.closed&&marketTime()>=b.t+60000+opt("grace")){
     b.closed=true;++b.rev;if(viewers[s]&&b.visible(s))publish(s,barMessage("bar_close",b,0));
    }
    v.check();
    for(auto &[t,a]:m)if(t<b.t-5*minuteMs&&!a.compact){a.ticks.clear();a.compact=true;}
    while(!v.liveAt.empty()&&v.liveAt.begin()->first<b.t-5*minuteMs)v.liveAt.erase(v.liveAt.begin());
    while(m.size()>size_t(opt("minutes")))m.erase(m.begin());
   }
  }
 }
}
string health(string s=""){
 auto age=[](Ms t){return t?nowMs()-t:-1;};
 auto &v=state[s.empty()?*symbols.begin():s];
 Ms t=marketTime()/60000%1440;
 int weekday=(marketTime()/86400000+4)%7;
 bool trading=replay||(weekday>=1&&weekday<=5&&((t>=570&&t<690)||(t>=780&&t<915)));
 string status=!connected?"disconnected":!trading?"idle":!v.arrival||age(v.arrival)>5000||!v.depthTime||marketTime()-v.depthTime>5000?"stale":"live";
 return "{\"gapFrom\":"+to_string(v.gapStart)+",\"gapTo\":"+to_string(v.gapEnd)+",\"type\":\"status\",\"service\":true,\"mode\":"+quote(replay?"replay":"live")+",\"data\":"+quote(status)+",\"database\":"+(dbOK?"true":"false")+",\"subscribed\":"+(connected&&!replay?"true":"false")+",\"gap\":"+(v.gap||repair?"true":"false")+",\"snapshotAgeMs\":"+to_string(age(seen[0]))+",\"flowAgeMs\":"+to_string(age(seen[1]))+",\"snapshots\":"+to_string(received[0])+",\"ticks\":"+to_string(received[1])+",\"drops\":"+to_string(dropped)+",\"queries\":"+to_string(queries)+",\"audits\":"+to_string(audits)+",\"mismatches\":"+to_string(mismatches)+",\"recoveries\":"+to_string(generation)+"}";
}
string render(Request q,Answer res){
 string rows;
 if(q.bubbles){
  add(rows,res->prints);
  return "{\"trades\":["+rows+"]}";
 }
 map<Ms,const Bar*> merged;
 for(auto &[t,b]:res->bars)merged[t]=&b;
 lock_guard lock(viewLock);
 for(auto &[t,b]:state[q.sym].bars)if((t<q.to||(replay&&t==floorMin(marketTime())&&q.to==t))&&b.visible(q.sym))merged[t]=&b;
 while(merged.size()>size_t(q.limit))merged.erase(merged.begin());
 for(auto &[_,b]:merged)add(rows,b->json());
 return "{\"hasMore\":"+string(merged.size()>=size_t(q.limit)?"true":"false")+",\"bars\":["+rows+"]}";
}
