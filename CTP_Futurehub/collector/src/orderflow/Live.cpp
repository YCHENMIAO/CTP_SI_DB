#include "orderflow/Live.h"
#include "orderflow/Store.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <algorithm>
using namespace std::chrono_literals;
namespace fs=std::filesystem;
namespace flow {
namespace {
const fs::path recover="wal/orderflow-recovery";
void mark(const std::string& symbol,int date){
    fs::create_directories(recover);
    auto file=recover/(symbol+"_"+std::to_string(date));
    if(!fs::exists(file)){
        std::ofstream out(file);
        if(!out)throw std::runtime_error("Cannot record order flow recovery point");
    }
}
}
void remember(const std::vector<CtpSnapshot>& batch){
    std::set<std::pair<std::string,int>> days;
    for(auto& s:batch)days.emplace(fieldView(s.raw.InstrumentID),std::stoi(std::string(fieldView(s.raw.TradingDay))));
    for(auto& [sym,d]:days)mark(sym,d);
}
void Live::start(){
    try{options.load();fs::create_directories(recover);}
    catch(const std::exception& e){done=failed=true;std::cerr<<e.what()<<'\n';return;}
    worker=std::jthread([this](std::stop_token t){
        try{compute(t);}catch(const std::exception& e){failed=true;std::cerr<<"Order flow deferred: "<<e.what()<<'\n';}
        {std::lock_guard lock(outputMutex);done=true;}
        wake.notify_all();
    });
    writer=std::jthread([this]{
        try{persist();}catch(const std::exception& e){storageFailed=failed=true;std::cerr<<"Order flow storage deferred: "<<e.what()<<'\n';}
    });
}
bool Live::stop(){
    if(worker.joinable()){worker.request_stop();worker.join();}
    if(writer.joinable())writer.join();
    return !failed&&!overflow;
}
void Live::enqueue(Result r,bool realtime){
    if(r.ticks.empty())return; // Bar/VP remain in the realtime cache only.
    {
        std::lock_guard guard(outputMutex);
        if(!realtime){
            r.bars.clear();
            if(history.size()>=8)throw std::runtime_error("History backlog");
            history.emplace_back(std::move(r));
        }else{
            if(output.size()+r.ticks.size()>size_t(options.queueRows))
                throw std::runtime_error("Order flow queue full; raw collection continues");
            if(output.empty())firstQueued=std::chrono::steady_clock::now();
            for(auto& tick:r.ticks)output.emplace_back(std::move(tick));
        }
    }
    wake.notify_one();
}
void Live::persist(){
    using Clock=std::chrono::steady_clock;
    struct Pending { I end; Clock::time_point sent; };
    std::deque<Pending> pending;
    std::unique_ptr<Store> sink;
    auto next=Clock::now();
    Result item;
    bool realtime=true;
    for(;;){
        try{
            if(!sink){sink=std::make_unique<Store>(cfg,fixture);sink->deploy();}
            if(!pending.empty() && Clock::now()>=next){
                auto ack=sink->confirmed();
                while(!pending.empty()&&pending.front().end<=ack)pending.pop_front();
                if(!pending.empty()&&Clock::now()-pending.front().sent>=std::chrono::milliseconds(options.timeoutMs))
                    throw std::runtime_error("Order flow ACK timeout; recover from snapshots");
                next=Clock::now()+std::chrono::milliseconds(options.ackMs);
            }
            if(item.ticks.empty()){
                std::unique_lock lock(outputMutex);
                if(done&&output.empty()&&history.empty()&&pending.empty())break;
                auto deadline=pending.empty()?Clock::time_point::max():next;
                if(pending.size()<size_t(options.pendingBatches)){
                    // Publish recovered baselines before their live corrections.
                    if(!history.empty()){
                        realtime=false;
                        item=std::move(history.front());history.pop_front();
                    }else if(!output.empty()){
                        auto due=firstQueued+std::chrono::milliseconds(options.waitMs);
                        if(done||output.size()>=size_t(options.batchRows)||Clock::now()>=due){
                            realtime=true;
                            while(!output.empty()&&item.ticks.size()<size_t(options.batchRows)){
                                item.ticks.emplace_back(std::move(output.front()));output.pop_front();
                            }
                        }else deadline=std::min(deadline,due);
                    }
                }
                if(item.ticks.empty()){
                    if(deadline==Clock::time_point::max())wake.wait(lock);
                    else wake.wait_until(lock,deadline);
                    continue;
                }
            }
            auto end=sink->send(item,realtime);
            if(realtime){
                auto now=Clock::now();
                if(pending.empty())next=now+std::chrono::milliseconds(options.ackMs);
                pending.push_back({end,now});
            }else{
                const auto& last=item.ticks.back().in.t;
                sink->schedule(last.symbol,std::stoi(last.tradingDay));
                if(!fixture && last.eventTimeMs<nowMs()-2*86400000LL)
                    fs::remove(recover/(std::string(last.symbol)+"_"+last.tradingDay));
            }
            item=Result{};
        }catch(const std::exception& e){
            sink.reset();
            if(done||(!pending.empty()&&Clock::now()-pending.front().sent>=std::chrono::milliseconds(options.timeoutMs)))throw;
            std::cerr<<"Derived write retry: "<<e.what()<<'\n';
            std::this_thread::sleep_for(1s);
        }
    }
}
void Live::compute(std::stop_token stop){
    std::unique_ptr<Store> reader;
    std::set<Key> restore;
    std::set<Key> missing;
    if(!fixture)for(const auto& f:fs::directory_iterator(recover)){
        auto name=f.path().filename().string();
        auto p=name.find('_');
        if(p!=name.npos)restore.emplace(name.substr(0,p),std::stoi(name.substr(p+1)));
    }
    auto retry=std::chrono::steady_clock::now();
    for(;;){
        if(storageFailed)break;
        CtpSnapshot s;
        bool quitting=stop.stop_requested();
        bool periodic=std::chrono::steady_clock::now()>=retry;
        {
            std::lock_guard l(restoreMutex);
            if(!replayed.empty()){
                restore.insert(replayed.begin(),replayed.end());
                replayed.clear();
                periodic=true;
            }
        }
        if(periodic){
            retry=std::chrono::steady_clock::now()+5s;
            if(overflow.exchange(false)){
                std::cerr<<"Order flow overflow, replaying from raw storage\n";
                failed=true;
                for(auto& [k,_]:cache)restore.insert(k);
            }
        }
        int pulled=0;
        while(pulled++<500 && input.tryPop(s)){
            auto x=adapt(s);
            Key k{x.t.symbol,std::stoi(x.t.tradingDay)};
            if(missing.contains(k))continue;
            if(!specs.contains(k)){
                try{specs.emplace(k,instrument(k.first,x.t.exchange,k.second));}
                catch(const std::exception& e){std::cerr<<e.what()<<'\n';missing.insert(k);failed=true;continue;}
                restore.insert(k);periodic=true;
            }
            std::lock_guard guard(cacheMutex);
            cache[k].update(x,specs.at(k));
        }
        if(periodic&&!restore.empty()){
            for(auto it=restore.begin();it!=restore.end();){
                auto k=*it;
                try{
                    if(!reader)reader=std::make_unique<Store>(cfg,fixture);
                    auto previous=reader->read(k.first,k.second,false);
                    // Warm history goes directly to batch tables; only real callbacks publish.
                    auto history=previous.flush(nowMs(),true);
                    enqueue(std::move(history),false);
                    std::lock_guard guard(cacheMutex);
                    auto& live=cache[k];
                    for(auto& [ts,a]:live.timeline)
                        if(live.dirty.contains(ts)||!previous.timeline.contains(ts))previous.update(a.in,a.spec);
                    live=std::move(previous);
                    it=restore.erase(it);
                }catch(const std::exception& e){
                    reader.reset();
                    std::cerr<<"History recovery pending: "<<e.what()<<'\n';
                    break;
                }
            }
        }
        auto now=nowMs();
        {
            std::lock_guard guard(cacheMutex);
            for(auto it=cache.begin();it!=cache.end();){
                auto& engine=it->second;
                enqueue(engine.flush(now,true),true);
                if(!fixture&&!engine.timeline.empty() && engine.timeline.rbegin()->first<now-2*86400000LL)
                    it=cache.erase(it);
                else ++it;
            }
        }
        if(quitting&&input.empty()){if(!restore.empty())failed=true;break;}
        std::this_thread::sleep_for(10ms);
    }
}
std::optional<Bar> Live::minute(const std::string& symbol,int date,I start){
    std::lock_guard guard(cacheMutex);
    auto i=cache.find({symbol,date});
    if(i==cache.end()||!i->second.cache.contains(start))return {};
    return i->second.cache.at(start);
}
std::vector<Bubble> Live::recent(const std::string& symbol,int date,I from,I threshold){
    std::lock_guard guard(cacheMutex);
    std::vector<Bubble> out;
    auto i=cache.find({symbol,date});
    if(i!=cache.end()){
        auto& b=i->second.bubbles;
        for(auto it=b.lower_bound(from);it!=b.end();++it)
            if(it->second.volume>=threshold)out.push_back(it->second);
    }
    return out;
}
}
