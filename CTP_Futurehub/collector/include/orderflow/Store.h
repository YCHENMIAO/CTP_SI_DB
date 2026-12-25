#pragma once
#include "orderflow/Engine.h"
#include "DDBConfig.h"
#include "DolphinDB.h"
namespace flow {
class Store {
    dolphindb::DBConnection db;
    std::string path,stream,action;
    I insert(const std::string&,const dolphindb::ConstantSP&,bool publish=false);
public:
    Store(const DDBConfig&,bool fixture=false);
    void deploy();
    I send(const Result&,bool publish);
    I confirmed();
    void write(const Result&,bool publish);
    void schedule(const std::string&,int);
    void replay(const std::string&,int);
    Engine read(std::string symbol,int date,bool quick);
    std::vector<std::pair<std::string,int>> days(int from,int to);

};
I nowMs();
}
