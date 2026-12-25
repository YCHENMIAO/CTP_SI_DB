#pragma once
#include "engine.hpp"
#include <poll.h>
#include <arpa/inet.h>
#include <openssl/sha.h>
#include <openssl/evp.h>
string frame(string data,int op=1){
 string h(1,char(128|op));size_t n=data.size();
 if(n<126)h+=char(n);
 else{h+=char(n>65535?127:126);for(int i=n>65535?7:1;i>=0;--i)h+=char(n>>(8*i));}
 return h+data;
}
string acceptKey(string key){
 key+="258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
 unsigned char digest[20],encoded[32];SHA1((unsigned char*)key.data(),key.size(),digest);
 EVP_EncodeBlock(encoded,digest,20);return (char*)encoded;
}
string authority;
map<string,string> files;
struct Client{
 string in,out,sym;
 bool done=false,dead=false;
 Ms since=nowMs(),status=0;
 Request q;Future result;
 void http(string s,string code="200 OK",string type="application/json"){
  done=true;
  out="HTTP/1.1 "+code+"\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nContent-Type: "+type+"; charset=utf-8\r\nContent-Length: "+to_string(s.size())+"\r\n\r\n"+s;
 }
 void parse(){
  if(in.find("\r\n\r\n")==string::npos)return;
  istringstream stream(in);string method,url,line;stream>>method>>url;getline(stream,line);
  map<string,string> h;
  while(getline(stream,line)&&line!="\r"){
   auto i=line.find(':');if(i==string::npos)continue;
   string key=line.substr(0,i);for(auto &c:key)c=tolower((unsigned char)c);
   auto start=line.find_first_not_of(" \t",i+1);
   if(start!=string::npos)h[key]=line.substr(start,line.size()-start-1);
  }
  if(method!="GET"||(h["host"]!="localhost:"+authority&&h["host"]!="127.0.0.1:"+authority)||
    (h.contains("origin")&&h["origin"]!="http://"+h["host"]))return http("{}","403 Forbidden");
  auto p=url.find('?');string path=url.substr(0,p);map<string,string> args;
  if(p!=string::npos){istringstream params(url.substr(p+1));while(getline(params,line,'&')){
   auto k=line.find('=');if(k!=string::npos)args[line.substr(0,k)]=line.substr(k+1);
  }}
  in.clear();
  if(files.contains(path))return http(files[path],"200 OK",path.ends_with(".js")?"text/javascript":path.ends_with(".css")?"text/css":"text/html");
  if(path=="/api/contracts"){string rows;for(auto&s:symbols)add(rows,quote(s));return http("{\"symbols\":["+rows+"],\"replay\":"+(replay?"true":"false")+"}");}
  if(path=="/api/health"){lock_guard lock(viewLock);return http(health());}
  string s=args["symbol"];
  if(!symbols.contains(s))return http("{}","400 Bad Request");
  if(path=="/ws"){
   if(h["upgrade"]!="websocket"||h["sec-websocket-key"].size()!=24||!h.contains("origin"))return http("{}","403 Forbidden");
   sym=s;out="HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "+acceptKey(h["sec-websocket-key"])+"\r\n\r\n";
   lock_guard lock(viewLock);++viewers[s];auto &v=state[s];
   if(v.depth.size())out+=frame(depthMessage(v));
   for(auto &[_,b]:v.bars)if(b.visible(s))out+=frame(barMessage("bar_snapshot",b,0));
   return;
  }
  if(path=="/api/snapshot"){lock_guard lock(viewLock);auto &v=state[s];return http(v.depth.empty()?"{}":depthMessage(v));}
  auto arg=[&](string k,Ms fallback,Ms hi)->Ms{
   if(!args.contains(k))return fallback;
   auto val=stoll(args[k]);if(val<1||val>hi)throw invalid_argument("range");return val;
  };
  q.sym=s;
  if(path=="/api/bubbles"){
   q.bubbles=true;q.limit=arg("min",30,INT_MAX);q.from=arg("from",0,4102444800)*1000;
   q.to=min(arg("to",0,4102444800)*1000,marketTime()+1);
   if(!q.from||q.to<=q.from||q.to-q.from>86400000)throw invalid_argument("range");
  }else if(path=="/api/footprint"||path=="/api/bar"){
   q.limit=path=="/api/bar"?1:arg("limit",500,500);
   q.to=arg("before",floorMin(marketTime())/1000+(replay?0:60),4102444800)*1000;
  }else return http("{}","404 Not Found");
  result=request(q);
 }
 void readData(){
  if(in.size()>16384){dead=true;return;}
  if(sym.empty()){if(!result.valid()&&!done)parse();return;}
  while(in.size()>=2){
   int op=in[0]&15,len=in[1]&127;
   if(!(in[1]&128)||len>125||op==8){dead=true;return;}
   if(in.size()<size_t(len+6))break;
   if(op==9){string payload=in.substr(6,len);for(int j=0;j<len;j++)payload[j]^=in[2+j%4];out+=frame(payload,10);}
   in.erase(0,6+len);
  }
 }
 void tick(){
  if(!sym.empty()){
   if(nowMs()>=status){lock_guard lock(viewLock);out+=frame(health(sym));status=nowMs()+1000;}
   if(out.size()>size_t(opt("backlog"))*1024)dead=true;
  }else if(nowMs()-since>20000)dead=true;
  else if(result.valid()&&result.wait_for(0ms)==future_status::ready){
   auto r=result.get();result={};
   if(r->error)http("{}","503 Unavailable");else http(render(q,r));
  }
 }
};
