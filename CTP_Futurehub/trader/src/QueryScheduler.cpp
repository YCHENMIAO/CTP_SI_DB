#include "QueryScheduler.hpp"
#include <fstream>
namespace td {
using namespace std::chrono;
Settings Settings::read() {
    std::ifstream file("config/trader.conf");
    Config c;
    for(std::string s;std::getline(file,s);) {
        if(s.ends_with('\r')) s.pop_back();
        if(s.empty() || s[0]=='#') continue;
        auto i=s.find('=');
        if(i==s.npos || !c.emplace(s.substr(0,i),s.substr(i+1)).second)
            throw std::runtime_error("invalid trader.conf");
    }
    if(!file.eof() || c.size()!=7) throw std::runtime_error("check trader.conf keys");
    auto value=[&](const char* k,int lo,int hi) {
        auto& s=c.at(k);
        size_t n;
        int v=std::stoi(s,&n);
        if(n!=s.size() || v<lo || v>hi) throw std::runtime_error(k);
        return v;
    };
    return {value("interval_ms",1000,60000),value("timeout_ms",1000,300000),
        value("retries",0,5),value("backoff_ms",1000,60000),value("funds_seconds",1,86400),
        value("positions_seconds",1,86400),bool(value("show_private",0,1))};
}
void QueryScheduler::reset() {
    queue.clear();
    finish(); // Preserve the last send limit across reconnects.
}
void QueryScheduler::schedule(Job j,Time due) {
    if(active.job==j) return;
    for(auto& t:queue) if(t.job==j) {
        if(!t.attempt) t.due=std::min(t.due,due);
        return;
    }
    queue.push_back({j,due,0});
}
Job QueryScheduler::start(Time now) {
    if(active.job!=Job::None || now<next) return Job::None;
    auto it=std::find_if(queue.begin(),queue.end(),[&](auto t){return t.due<=now;});
    if(it==queue.end()) return Job::None;
    active=*it;
    queue.erase(it);
    next=now+milliseconds(cfg.interval);
    touch(now);
    return active.job;
}
void QueryScheduler::touch(Time now) { deadline=now+milliseconds(cfg.timeout); }
bool QueryScheduler::retry(Time now) {
    if(active.attempt>=cfg.retries) return false;
    int delay=cfg.backoff*(1<<active.attempt);
    queue.push_front({active.job,now+milliseconds(delay),active.attempt+1});
    next=std::max(next,now+milliseconds(delay));
    finish();
    return true;
}
}

