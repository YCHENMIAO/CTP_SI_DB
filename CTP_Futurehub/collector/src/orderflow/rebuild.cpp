#include "orderflow/Store.h"
#include <iostream>
#include "orderflow/Live.h"
#include <fstream>
#include <sys/file.h>
#include <filesystem>
#include <algorithm>
using namespace flow;
int main(int argc,char** argv)try{
    std::filesystem::current_path(FUTURES_ROOT);
    std::filesystem::create_directories("wal");
    std::string mode=argc>1?argv[1]:"";
    bool fixture=mode=="--fixture",quick=mode=="--quick";
    if(!(argc==2&&mode=="--deploy")&&!(argc==5&&(fixture||quick||mode=="--rebuild"||mode=="--preview"))){
        std::cerr<<"--deploy OR --preview|--fixture|--rebuild|--quick SYMBOL|ALL YYYYMMDD YYYYMMDD\n";return 2;
    }
    int lock=open("wal/collector.lock",O_CREAT|O_RDWR|O_CLOEXEC,0600);
    if(lock<0||flock(lock,LOCK_EX|LOCK_NB))throw std::runtime_error("Collector active");
    std::ifstream in("config/account.local.txt");
    std::map<std::string,std::string> kv;
    std::string line,error;
    while(getline(in,line)){
        if(line.ends_with('\r'))line.pop_back();
        auto pos=line.find(',');
        if(pos!=line.npos)kv[line.substr(0,pos)]=line.substr(pos+1);
    }
    DDBConfig cfg;
    if(!kv.count("ddbUser")||!LoadDDBConfig(kv,cfg,error))throw std::runtime_error("DDB configuration error");
    Store store(cfg,fixture);
    if(mode!="--preview")store.deploy();
    if(mode=="--deploy")return 0;
    if(fixture){
        Live live(cfg,true);
        live.start();
        SnapshotNormalizer normalizer;
        normalizer.exchanges["TL2706"]="CFFEX";
        CThostFtdcDepthMarketDataField raw{};
        std::strcpy(raw.InstrumentID,"TL2706");
        std::strcpy(raw.TradingDay,"20261216");
        std::strcpy(raw.UpdateTime,"09:30:00");
        raw.BidPrice1=99.99;raw.LastPrice=raw.AskPrice1=100;
        raw.BidVolume1=raw.AskVolume1=50;
        live.push(normalizer.make(raw,1,1));
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        raw.UpdateMillisec=500;raw.Volume=13;raw.Turnover=13000000;
        live.push(normalizer.make(raw,1,2));
        raw.Volume=10;raw.Turnover=10000000;
        live.push(normalizer.make(raw,1,3));
        // Force a correction across separate stream batches and add a second symbol.
        std::this_thread::sleep_for(std::chrono::milliseconds(350));
        raw.Volume=8;raw.Turnover=8000000;
        live.push(normalizer.make(raw,1,4));
        normalizer.exchanges["TL2703"]="CFFEX";
        std::strcpy(raw.InstrumentID,"TL2703");
        live.push(normalizer.make(raw,1,5));
        if(!live.stop())throw std::runtime_error("Live fixture failed");
        auto sim=store.read("TL2706",20261216,true);
        if(sim.timeline.size()!=2||sim.timeline.rbegin()->second.volume!=8 || store.read("TL2703",20261216,true).timeline.size()!=1)
            throw std::runtime_error("Live LAST failed");
        std::cout<<"Live queue, storage and correction OK"<<std::endl;
    }
    size_t total=0;
    for(auto& [symbol,date]:store.days(std::stoi(argv[3]),std::stoi(argv[4]))){
        if(std::string(argv[2])!="ALL"&&symbol!=argv[2])continue;
        auto engine=store.read(symbol,date,quick);
        auto r=engine.flush(nowMs(),false);
        if(r.ticks.empty())throw std::runtime_error("Source day missing");
        I volume=0,buy=0,sell=0,unknown=0;
        for(auto& b:r.bars){volume+=b.volume;buy+=b.buy;sell+=b.sell;unknown+=b.unknown;}
        total+=r.ticks.size();
        if(mode!="--preview"){
            if(!quick)store.write(r,fixture);
            if(!fixture)store.replay(symbol,date);
            if(fixture){
                auto again=store.read(symbol,date,true).flush(nowMs(),false);
                if(again.ticks.size()!=r.ticks.size()||again.bars.size()!=r.bars.size())throw std::runtime_error("Replay size mismatch");
                for(size_t i=0;i<r.bars.size();++i){
                    auto& a=r.bars[i];auto& b=again.bars[i];
                    if(a.start!=b.start||a.buys!=b.buys||a.sells!=b.sells||a.volume!=b.volume||a.unknown!=b.unknown)
                        throw std::runtime_error("Replay results differ");
                }
            }
        }
        std::cout<<date<<" "<<symbol<<" ticks="<<engine.timeline.size()<<" bars="<<r.bars.size()<<" volume="<<volume<<" buy="<<buy<<" sell="<<sell<<" unresolved="<<unknown<<std::endl;
    }

    if(!total)throw std::runtime_error("No matching data");
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
