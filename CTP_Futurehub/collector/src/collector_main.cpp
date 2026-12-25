#include "storage/StreamConfig.h"
#include <algorithm>
#include "orderflow/Live.h"
#include "orderflow/Store.h"
#include "storage/SnapshotWriter.h"
#include "ThostFtdcMdApi.h"
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <csignal>
#include <iostream>
#include <fstream>
#include <regex>
#include <thread>
using namespace std::chrono_literals;
namespace fs=std::filesystem;
namespace {
using Settings=std::map<std::string,std::string>;
volatile std::sig_atomic_t quit=0;
void stop(int){quit=1;}
Settings readSettings(const std::string& path){
    std::ifstream in(path);
    if(!in)throw std::runtime_error("Missing "+path);
    Settings kv;
    std::string line;
    while(getline(in,line)){
        if(line.ends_with('\r'))line.pop_back();
        if(line.empty()||line.starts_with("#"))continue;
        auto pos=line.find(',');
        if(!pos || pos==line.npos || !kv.emplace(line.substr(0,pos),line.substr(pos+1)).second)
            throw std::runtime_error("Invalid or duplicate configuration in "+path);
    }
    return kv;
}
struct Receiver final: CThostFtdcMdSpi {
    CThostFtdcMdApi* api=nullptr;
    Settings account;
    flow::Live* orderflow=nullptr;
    SnapshotNormalizer normalizer;
    SnapshotDispatcher queues;
    std::atomic<bool> overflow{false};
    std::vector<std::string> symbols;
    uint64_t seq=0,session=std::chrono::system_clock::now().time_since_epoch().count();
    int request=0;
    Receiver(Settings a,size_t cap):account(std::move(a)),queues(cap){
        for(auto& [symbol,exchange]:readSettings("config/futures.csv")){
            if(!std::regex_match(symbol,std::regex("[A-Za-z]{1,6}[0-9]{3,4}")) ||
               !std::regex_match(exchange,std::regex("CFFEX|SHFE|DCE|CZCE|INE|GFEX")))
                throw std::runtime_error("Invalid futures symbol/exchange");
            symbols.push_back(symbol);
            normalizer.exchanges[symbol]=exchange;
        }
        if(symbols.empty())throw std::runtime_error("No futures subscriptions");
        for(auto k:{"MarketFront","brokerId","userId","passwd"})
            if(account[k].empty())throw std::runtime_error("Missing market account setting");
    }
    void OnFrontConnected() override{
        CThostFtdcReqUserLoginField login{};
        std::snprintf(login.BrokerID,sizeof(login.BrokerID),"%s",account.at("brokerId").c_str());
        std::snprintf(login.UserID,sizeof(login.UserID),"%s",account.at("userId").c_str());
        std::snprintf(login.Password,sizeof(login.Password),"%s",account.at("passwd").c_str());
        if(api->ReqUserLogin(&login,++request))std::cerr<<"Market login request failed\n";
    }
    void OnFrontDisconnected(int code)override{std::cerr<<"Market disconnected "<<code<<'\n';}
    void OnRspUserLogin(CThostFtdcRspUserLoginField*,CThostFtdcRspInfoField* err,int,bool last)override{
        if(!last)return;
        if(err&&err->ErrorID){std::cerr<<"Market login error "<<err->ErrorID<<'\n';return;}
        std::vector<char*> ids;
        for(auto& s:symbols)ids.push_back(s.data());
        if(api->SubscribeMarketData(ids.data(),ids.size()))std::cerr<<"Subscription request failed\n";
    }
    void OnRspSubMarketData(CThostFtdcSpecificInstrumentField* p,CThostFtdcRspInfoField* err,int,bool)override{
        std::cerr<<(p?fieldView(p->InstrumentID):"?")<<" subscription code "<<(err?err->ErrorID:0)<<'\n';
    }
    void OnRtnDepthMarketData(CThostFtdcDepthMarketDataField* p)override{
        if(!p)return;
        auto s=normalizer.make(*p,session,++seq);
        if(!queues.publish(s))overflow=true;
        else if(orderflow)orderflow->push(s);
    }
};
struct Runtime {
    std::atomic<bool> failed{false},finished{false};
    SnapshotWal wal{"wal/snapshots"};
    DDBConfig config;
    void spool(SnapshotDispatcher& q,std::stop_token stop){
        try{
            SnapshotWal rejected("wal/quarantine");
            Batch b,bad;
            auto& c=config;
            b.reserve(c.batchSize);
            auto next=std::chrono::steady_clock::now()+c.flushInterval;
            auto diskCheck=std::chrono::steady_clock::now();
            int lastWarning=0;
            while(!stop.stop_requested()||!q.storage.empty()||!q.invalid.empty()){
                CtpSnapshot s;
                while(b.size()<c.batchSize && q.storage.tryPop(s))b.push_back(s);
                while(bad.size()<c.batchSize && q.invalid.tryPop(s))bad.push_back(s);
                auto now=std::chrono::steady_clock::now();
                if(now>=diskCheck){
                    auto available=fs::space("wal").available;
                    int level=available<(1ULL<<30)?2:available<(5ULL<<30)?1:0;
                    if(level && level!=lastWarning)
                        std::cerr<<(level==2?"Critical":"Low")<<" WAL disk space: "<<available<<" bytes free\n";
                    lastWarning=level;diskCheck=now+30s;
                }
                if(now>=next || b.size()==c.batchSize || bad.size()==c.batchSize || stop.stop_requested()){
                    if(!b.empty()){wal.append(b);b.clear();}
                    if(!bad.empty()){rejected.append(bad);bad.clear();std::cerr<<"Invalid snapshots quarantined\n";}
                    next=now+c.flushInterval;
                }else std::this_thread::sleep_for(1ms);
            }
            if(!b.empty())wal.append(b);
            if(!bad.empty())rejected.append(bad);
        }catch(const std::exception& e){std::cerr<<e.what()<<'\n';failed=true;}
        finished=true;
    }
    void upload(flow::Live* live=nullptr,uint64_t session=0){
        try{
            std::unique_ptr<SnapshotWriter> writer;
            Batch batch;
            int failures=0;
            std::set<std::pair<std::string,int>> recovered;
            while(!failed){
                bool draining=finished.load();
                if(!wal.read(batch)){
                    if(live&&!recovered.empty()){live->refresh(recovered);recovered.clear();}
                    if(draining)break;
                    std::this_thread::sleep_for(10ms);continue;
                }
                try{
                    if(!writer){
                        auto client=std::make_unique<SnapshotWriter>(config);
                        client->connect();
                        writer=std::move(client);
                    }
                    try{flow::remember(batch);}
                    catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
                    writer->send(batch);
                }catch(const std::exception& e){
                    writer.reset();
                    std::cerr<<"DDB unavailable, WAL retained: "<<e.what()<<'\n';
                    if(finished){failed=true;break;}
                    failures=std::min(failures+1,30);
                    auto delay=std::min(30000ms,config.reconnectBackoff*(1<<std::clamp(failures-config.retryCount,0,5)));
                    for(auto t=0ms;t<delay&&!finished;t+=50ms)std::this_thread::sleep_for(50ms);
                    continue;
                }
                if(live)for(auto& s:batch)if(s.meta.sessionId!=session)
                    recovered.emplace(fieldView(s.raw.InstrumentID),std::stoi(std::string(fieldView(s.raw.TradingDay))));
                wal.confirm();failures=0;
            }
        }catch(const std::exception& e){std::cerr<<e.what()<<'\n';failed=true;}
    }
};
}
int main(int argc,char** argv)try{
    umask(0077);
    fs::current_path(FUTURES_ROOT);
    std::string mode=argc==2?argv[1]:"";
    if(argc!=2 || (mode!="--check-config"&&mode!="--deploy"&&mode!="--run"&&mode!="--replay")){
        std::cerr<<"Use --check-config, --deploy, --replay or --run\n";return 2;
    }
    Settings account=readSettings("config/account.local.txt");
    for(auto& [k,v]:readSettings("config/collector.conf"))account[k]=v;
    DDBConfig cfg;
    std::string error;
    if(!LoadDDBConfig(account,cfg,error)||cfg.batchSize>10000||cfg.queueCapacity>1000000)
        throw std::runtime_error("Invalid collector config");
    auto limits=streams::load();
    if(mode=="--check-config"){
        flow::WriterConfig{}.load();
        std::cout<<"snapshot\n"<<limits.snapshot.ddl()<<"orderflow\n"<<limits.orderflow.ddl();
        Receiver rx(account,2);
        for(auto& s:rx.symbols)std::cout<<s<<" "<<rx.normalizer.exchanges.at(s)<<'\n';
        return 0;
    }
    fs::create_directories("wal");
    int lock=open("wal/collector.lock",O_CREAT|O_RDWR|O_CLOEXEC,0600);
    if(lock<0 || flock(lock,LOCK_EX|LOCK_NB))throw std::runtime_error("Collector lock unavailable");
    if(mode=="--deploy"){
        SnapshotWriter(cfg).connect();
        flow::Store(cfg).deploy();
        std::cout<<"ctp_snapshot and orderflow_tick subscriptions ready\n";
        return 0;
    }
    Runtime runtime;
    runtime.config=cfg;
    if(mode=="--replay"){
        runtime.finished=true;
        runtime.upload();
        return runtime.failed?1:0;
    }
    Receiver rx(account,cfg.queueCapacity);
    flow::Live orderflow(cfg);
    rx.orderflow=&orderflow;
    orderflow.start();
    fs::create_directories("flow/collector");
    std::signal(SIGINT,stop);std::signal(SIGTERM,stop);
    rx.api=CThostFtdcMdApi::CreateFtdcMdApi("flow/collector/");
    if(!rx.api)throw std::runtime_error("CTP MdApi unavailable");
    std::jthread spool([&](std::stop_token token){runtime.spool(rx.queues,token);});
    std::jthread uploader([&]{runtime.upload(&orderflow,rx.session);});
    rx.api->RegisterSpi(&rx);
    rx.api->RegisterFront(rx.account.at("MarketFront").data());
    rx.api->Init();
    while(!quit&&!rx.overflow&&!runtime.failed)std::this_thread::sleep_for(25ms);
    rx.api->RegisterSpi(nullptr);rx.api->Release();
    spool.request_stop();spool.join();uploader.join();
    bool saved=orderflow.stop();
    if(!saved)std::cerr<<"Order flow needs recovery from ctp_snapshot\n";
    if(rx.overflow)std::cerr<<"Queue overflow, snapshot loss possible. Collector stopped.\n";
    return runtime.failed||rx.overflow||!saved?1:0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
