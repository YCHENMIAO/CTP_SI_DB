#include "InstrumentManager.hpp"
#include <iconv.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <set>
#include <iomanip>
#include <cmath>
namespace td {
namespace fs=std::filesystem;
namespace {
const std::string header="InstrumentID,ExchangeID,InstrumentName,ProductID,ProductClass,VolumeMultiple,PriceTick,DeliveryYear,DeliveryMonth,OpenDate,ExpireDate,IsTrading,MaxMarketOrderVolume,MinMarketOrderVolume,MaxLimitOrderVolume,MinLimitOrderVolume,LongMarginRatio,ShortMarginRatio";
std::string decimal(double v) {
    std::ostringstream out;
    out<<std::setprecision(17)<<v;
    return out.str();
}
std::string utf8(std::string s) {
    auto cd=iconv_open("UTF-8","GB18030");
    if(cd==(iconv_t)-1) return {};
    char buf[256]{}, *out=buf,*in=s.data();
    size_t size=s.size(),space=255;
    auto rc=iconv(cd,&in,&size,&out,&space);
    iconv_close(cd);
    return rc==size_t(-1)?"":buf;
}
unsigned long long checksum(const std::string& text) {
    unsigned long long n=14695981039346656037ULL;
    for(unsigned char c:text) n=(n^c)*1099511628211ULL;
    return n;
}
std::string meta(const std::string& day,size_t count,const std::string& data) {
    return "{\"day\":\""+day+"\",\"count\":"+std::to_string(count)+",\"checksum\":\""+
           std::to_string(checksum(data))+"\"}\n";
}
void replaceFile(std::string name,const std::string& text) {
    std::ofstream out;
    out.exceptions(std::ios::badbit|std::ios::failbit);
    out.open(name+".tmp");
    out<<text;
    out.close();
    fs::rename(name+".tmp",name);
}
}
Instruments InstrumentManager::build(const std::vector<Contract>& list) {
    Instruments result;
    std::set<std::pair<std::string,std::string>> seen;
    for(auto& c:list) {
        if(c.ProductClass!=THOST_FTDC_PC_Futures) continue;
        auto ex=str(c.ExchangeID),id=str(c.InstrumentID);
        if(ex.empty() || id.empty() || !seen.emplace(ex,id).second)
            throw std::runtime_error("invalid contract");
        auto name=utf8(str(c.InstrumentName));
        for(char& ch:name) if(ch==',' || ch=='\n' || ch=='\r' || ch=='"') ch=' ';
        using std::to_string;
        result.push_back({id,ex,name,str(c.ProductID),std::string(1,c.ProductClass),
            to_string(c.VolumeMultiple),decimal(c.PriceTick),to_string(c.DeliveryYear),
            to_string(c.DeliveryMonth),str(c.OpenDate),str(c.ExpireDate),to_string(c.IsTrading),
            to_string(c.MaxMarketOrderVolume),to_string(c.MinMarketOrderVolume),
            to_string(c.MaxLimitOrderVolume),to_string(c.MinLimitOrderVolume),
            decimal(c.LongMarginRatio),decimal(c.ShortMarginRatio)});
    }
    if(result.empty()) throw std::runtime_error("no futures");
    return result;
}
void InstrumentManager::save(const std::string& day,const Instruments& rows) {
    fs::create_directories("cache");
    std::string text=header+"\n";
    for(auto& row:rows) {
        for(auto& v:row) text+=v+",";
        text.back()='\n';
    }
    replaceFile("cache/instruments.csv",text);
    replaceFile("cache/instruments.meta.json",meta(day,rows.size(),text));
}
Instruments InstrumentManager::load(const std::string& day) {
    std::ifstream csv("cache/instruments.csv"), json("cache/instruments.meta.json");
    if(!csv || !json) return {};
    std::string text((std::istreambuf_iterator<char>(csv)),{}),line;
    std::istringstream in(text);
    if(!getline(in,line) || line!=header) return {};
    Instruments rows;
    while(getline(in,line)) {
        std::istringstream r(line);
        auto& row=rows.emplace_back();
        for(std::string s;getline(r,s,',');) row.push_back(s);
        if(row.size()!=18 || row[4]!="1") return {};
    }
    if(std::string(std::istreambuf_iterator<char>(json),{})!=meta(day,rows.size(),text)) return {};
    return rows;
}
}

