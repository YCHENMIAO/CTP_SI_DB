#include "http.hpp"
void serve(int fd){
 map<int,Client> clients;
 while(!stopping){
  vector<pollfd> fds{{fd,POLLIN,0}};
  deque<pair<string,string>> messages;
  {lock_guard lock(outputLock);messages.swap(output);}
  bool lost=overflow.exchange(false);
  for(auto &[id,c]:clients){
   if(!c.sym.empty()){
    if(lost)c.dead=true;
    for(auto &[s,body]:messages)if(s==c.sym)c.out+=frame(body);
   }
   c.tick();fds.push_back({id,short(POLLIN|(c.out.empty()?0:POLLOUT)),0});
  }
  if(poll(fds.data(),fds.size(),5)<0)continue;
  for(auto [id,_,ev]:fds){
   if(id==fd){
    if(ev&POLLIN){int k=accept4(fd,nullptr,nullptr,SOCK_NONBLOCK|SOCK_CLOEXEC);if(k>=0){if(clients.size()<128)clients.try_emplace(k);else close(k);}}
    continue;
   }
   auto &c=clients.at(id);
   if(ev&(POLLHUP|POLLERR|POLLNVAL))c.dead=true;
   if(ev&POLLIN){
    char buf[8192];auto n=recv(id,buf,sizeof buf,0);
    if(n>0){c.in.append(buf,n);try{c.readData();}catch(...){c.http("{}","400 Bad Request");}}
    else if(!n||errno!=EAGAIN)c.dead=true;
   }
   if(ev&POLLOUT){
    auto n=send(id,c.out.data(),c.out.size(),MSG_NOSIGNAL);
    if(n>0)c.out.erase(0,n);else if(errno!=EAGAIN)c.dead=true;
   }
   if(c.dead||(c.done&&c.out.empty())){
    if(c.sym.size()){lock_guard lock(viewLock);--viewers[c.sym];}
    close(id);clients.erase(id);
   }
  }
 }
}
int main(int argc,char**argv){
 signal(SIGINT,[](int){stopping=true;});signal(SIGTERM,[](int){stopping=true;});signal(SIGPIPE,SIG_IGN);
 config("config/gateway.conf",'=');config("config/ddb.local.conf",',');
 host=cfg.at("ddbHost");user=cfg.at("ddbUser");pass=cfg.at("ddbPassword");port=opt("ddbPort");
 for(int i=1;i<argc;i++){
  string a=argv[i];if(a=="--replay")replay=true;else if(a=="--port"&&i+1<argc)cfg["port"]=argv[++i];else return 2;
 }
 if(replay)for(int j=0;j<opt("copies");j++)symbols.insert("TL_R"+to_string(100+j));
 else{ifstream f(cfg.at("contracts"));string row;while(getline(f,row)){
  auto s=row.substr(0,row.find(','));if(valid(s))symbols.insert(s);
 }}
 if(symbols.empty()||opt("port")>65535||opt("port")==8903)return 2;
 for(auto key:{"audit","minutes","grace","cache","backlog"})opt(key);
 for(string name:{"footprint.html","footprint.css","footprint.js","market-data.js","profile-plugin.js","drawing-controller.js","footprint-plugin.js","lightweight-charts-5.0.8.js"}){
  ifstream f("../web/"+name);if(!f)return 3;
  files["/footprint-assets/"+name]=string(istreambuf_iterator<char>(f),{});
 }
 files["/"]=files["/footprint"]=files["/footprint-assets/footprint.html"];
 authority=to_string(opt("port"));int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0),yes=1;
 setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
 sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(opt("port"));
 if(bind(fd,(sockaddr*)&addr,sizeof addr)||listen(fd,64)){perror("bind");return 4;}
 cerr<<"127.0.0.1:"<<authority<<" contracts="<<symbols.size()<<endl;
 thread calc(compute),reader(historian),feed(replay?playback:streams),audit;
 if(!replay)audit=thread(reconcile);
 serve(fd);close(fd);feed.join();reader.join();calc.join();if(audit.joinable())audit.join();
}
