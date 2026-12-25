#pragma once
#include <bits/stdc++.h>
using namespace std;
using Ms=int64_t;
using namespace chrono;
inline Ms nowMs(){return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();}
constexpr Ms minuteMs=60000,zone=28800000;
Ms floorMin(Ms t){return t-t%minuteMs;}
string number(double n){return isfinite(n)&&abs(n)<1e12?to_string(n):"null";}
string quote(string s){return "\""+s+"\"";}
void add(string &dst,const string &x){if(!x.empty()){if(!dst.empty())dst+=",";dst+=x;}}
using Levels=map<Ms,pair<Ms,Ms>>;
struct Tick {
 Ms t=0,v=0,b=0,s=0,u=0;
 double px=0,step=0;
 Levels levels;
 bool operator==(const Tick&)const=default;
 string prints(Ms limit=1)const{
  string out;
  for(auto [l,p]:levels)for(bool buy:{true,false}){
   auto n=buy?p.first:p.second;
   if(n>=limit)add(out,"{\"timeMs\":"+to_string(t)+",\"price\":"+number(l*step)+",\"side\":"+quote(buy?"buy":"sell")+",\"volume\":"+to_string(n)+"}");
  }
  return out;
 }
};
struct Bar {
 Ms t=0,rev=0,v=0,b=0,s=0,u=0,last=0;
 double o=0,h=0,l=0,c=0,step=0;
 bool closed=false, compact=false;
 Levels levels;
 map<Ms,Tick> ticks;
 void apply(const Tick &x){
  step=x.step;last=x.t;
  if(x.px>0&&x.px<1e9){
   if(!o)o=h=l=x.px;
   h=max(h,x.px);l=min(l,x.px);c=x.px;
  }
  v+=x.v;b+=x.b;s+=x.s;u+=x.u;
  for(auto [k,p]:x.levels){auto &q=levels[k];q.first+=p.first;q.second+=p.second;}
 }
 bool insert(const Tick& x){
  auto it=ticks.find(x.t);
  if(it!=ticks.end()&&it->second==x)return false;
  bool append=ticks.empty()||x.t>ticks.rbegin()->first;
  ticks[x.t]=x;
  if(append)apply(x);
  else{
   levels.clear();o=h=l=c=0;v=b=s=u=0;
   for(auto &[_,y]:ticks)apply(y);
  }
  ++rev;return true;
 }
 bool visible(const string &sym)const{
  int m=(t/60000)%1440;
  return c>0&&(v||!sym.starts_with("TL")||(m>=570&&m<690)||(m>=780&&m<915));
 }
 string json(const Levels* old=nullptr)const{
  string rows,deleted;
  for(auto [k,p]:levels){
   if(old&&old->contains(k)&&old->at(k)==p)continue;
   add(rows,"{\"level\":"+to_string(k)+",\"price\":"+number(k*step)+",\"buyVolume\":"+to_string(p.first)+",\"sellVolume\":"+to_string(p.second)+"}");
  }
  if(old)for(auto &[k,_]:*old)if(!levels.contains(k))add(deleted,to_string(k));
  return "{\"lastEvent\":"+to_string(last)+",\"time\":"+to_string(t/1000)+",\"intervalMs\":60000,\"priceTick\":"+number(step)+",\"open\":"+number(o)+",\"high\":"+number(h)+",\"low\":"+number(l)+",\"close\":"+number(c)+",\"revision\":"+to_string(rev)+",\"closed\":"+(closed?"true":"false")+",\"totalVolume\":"+to_string(v)+",\"buyVolume\":"+to_string(b)+",\"sellVolume\":"+to_string(s)+",\"unclassifiedVolume\":"+to_string(u)+",\"delta\":"+to_string(b-s)+",\"levels\":["+rows+"],\"removed\":["+deleted+"]}";
 }
};
map<string,string> cfg;
int opt(string key){int v=stoi(cfg.at(key));if(v<=0||v>1000000)throw runtime_error("invalid "+key);return v;}
void config(string file,char sep){
 ifstream in(file);if(!in)throw runtime_error("missing "+file);
 string line;while(getline(in,line)){if(line.ends_with('\r'))line.pop_back();
 auto k=line.find(sep);if(k!=string::npos&&!line.starts_with('#'))cfg[line.substr(0,k)]=line.substr(k+1);}
}
bool valid(string s){return s.size()&&s.size()<=32&&s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")==string::npos;}
set<string> symbols;
bool replay=false;
atomic<bool> stopping=false,connected=false,repair=true,dbOK=false;
atomic<Ms> seen[2]{},received[2]{},dropped{},queries{},clockMs{},gaps{};
struct Event{string sym;Tick x;string depth;Ms recv;bool restoring=false;};
mutex inputLock;deque<Event> input;
void enqueue(Event e){
 lock_guard lock(inputLock);
 if(input.size()>=65536){++dropped;repair=true;return;}
 input.emplace_back(move(e));
}
