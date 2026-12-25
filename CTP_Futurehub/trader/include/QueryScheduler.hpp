#pragma once
#include "TraderTypes.hpp"
#include <deque>
#include <algorithm>
namespace td {
using Time=Clock::time_point;
struct QueryScheduler {
    Settings cfg;
    struct Task { Job job; Time due; int attempt; };
    std::deque<Task> queue;
    Task active{Job::None,{},0};
    Time next{}, deadline{};
    explicit QueryScheduler(Settings s):cfg(s){}
    void reset();
    void schedule(Job job,Time due);
    Job start(Time now);
    void touch(Time now);
    bool retry(Time now);
    void finish(){ active.job=Job::None; }
};
}

