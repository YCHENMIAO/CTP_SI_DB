#include "storage/StreamConfig.h"
#include <sstream>
#include <cassert>
int main(){
    const std::string order="orderflow.initialRows,15000\norderflow.cacheRows,20000\norderflow.preloadRows,1000\n";
    const std::string raw="# comment\r\nsnapshot.initialRows,50000\r\nsnapshot.cacheRows,50000\nsnapshot.preloadRows,5000\n";
    std::istringstream good(raw+order);
    auto cfg=streams::parse(good);
    assert(cfg.snapshot.initialRows==50000&&cfg.orderflow.cacheRows==20000);
    for(auto bad:{raw,raw+order+order,raw+order+"unknown,1\n",raw+order+"bad,-1\n",
                  raw+"orderflow.initialRows,20\norderflow.cacheRows,1000\norderflow.preloadRows,1001\n"}){
        std::istringstream in(bad);
        try{streams::parse(in);return 1;}catch(const std::runtime_error&){}
    }
}
