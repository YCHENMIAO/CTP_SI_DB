#pragma once
#include <charconv>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>

namespace streams {
struct Limits {
    int initialRows,cacheRows,preloadRows;
    std::string ddl() const {
        return "initialRows="+std::to_string(initialRows)+"\ncacheRows="+
            std::to_string(cacheRows)+"\npreloadRows="+std::to_string(preloadRows)+"\n";
    }
};
struct Config { Limits snapshot,orderflow; };

inline Config parse(std::istream& input){
    std::map<std::string,int> values;
    std::string line;
    int n=0;
    while(std::getline(input,line)){
        ++n;
        if(line.ends_with('\r'))line.pop_back();
        if(line.empty()||line.front()=='#')continue;
        auto comma=line.find(',');
        int value=0;
        auto error=[&]{throw std::runtime_error("Invalid streams.conf line "+std::to_string(n));};
        if(!comma||comma==line.npos)error();
        auto end=line.data()+line.size();
        auto r=std::from_chars(line.data()+comma+1,end,value);
        if(r.ec!=std::errc{}||r.ptr!=end||value<1||!values.emplace(line.substr(0,comma),value).second)error();
    }
    auto limits=[&](const std::string& prefix){
        auto get=[&](const std::string& key){
            auto item=values.extract(prefix+"."+key);
            if(!item)throw std::runtime_error("Missing streams.conf "+prefix+"."+key);
            return item.mapped();
        };
        Limits l{get("initialRows"),get("cacheRows"),get("preloadRows")};
        if(l.cacheRows<1000||l.preloadRows>l.cacheRows)
            throw std::runtime_error("Invalid cache/preload sizes for "+prefix);
        return l;
    };
    Config c{limits("snapshot"),limits("orderflow")};
    if(!values.empty())throw std::runtime_error("Unknown streams.conf key: "+values.begin()->first);
    return c;
}
inline Config load(){
    std::ifstream in(std::string(FUTURES_ROOT)+"/config/streams.conf");
    if(!in)throw std::runtime_error("Missing config/streams.conf");
    return parse(in);
}
}
