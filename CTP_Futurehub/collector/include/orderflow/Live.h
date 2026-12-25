#pragma once
#include "orderflow/Engine.h"
#include "DDBConfig.h"
#include <thread>
#include <mutex>
#include <deque>
#include <condition_variable>
#include "orderflow/WriterConfig.h"

namespace flow {
class Live {
    using Key=std::pair<std::string,int>;
    DDBConfig cfg;
    bool fixture;
    std::mutex restoreMutex;
    std::set<Key> replayed;
    SpscRingBuffer<CtpSnapshot> input{65536};
    std::atomic<bool> storageFailed{false},overflow{false},done{false},failed{false};
    std::mutex outputMutex,cacheMutex;
    WriterConfig options;
    std::condition_variable wake;
    std::deque<Tick> output;
    std::deque<Result> history;
    std::chrono::steady_clock::time_point firstQueued;
    std::map<Key,Engine> cache;
    std::map<Key,Spec> specs;
    std::jthread worker,writer;
    void compute(std::stop_token);
    void persist();
    void enqueue(Result,bool);
public:
    explicit Live(DDBConfig c,bool test=false):cfg(c),fixture(test){}
    void refresh(const std::set<Key>& keys){
        std::lock_guard guard(restoreMutex);
        replayed.insert(keys.begin(),keys.end());
    }
    void start();
    void push(const CtpSnapshot& s){if(!done&&s.valid()&&!input.tryPush(s))overflow=true;}
    bool stop();
    ~Live(){stop();}
    std::optional<Bar> minute(const std::string&,int,I);
    std::vector<Bubble> recent(const std::string&,int,I,I);
};
// Called on the WAL consumer, never from the market callback.
void remember(const std::vector<CtpSnapshot>&);
}
