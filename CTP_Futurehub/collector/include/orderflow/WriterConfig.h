#pragma once
#include <fstream>
#include <map>
#include <charconv>
#include <stdexcept>
namespace flow {
struct WriterConfig {
 int batchRows=500,waitMs=5,ackMs=100,pendingBatches=128,timeoutMs=5000,queueRows=50000;
 void load(){
    std::map<std::string,int*> keys{{"batchRows",&batchRows},{"waitMs",&waitMs},{"ackMs",&ackMs},
       {"pendingBatches",&pendingBatches},{"timeoutMs",&timeoutMs},{"queueRows",&queueRows}};
    std::ifstream f(std::string(FUTURES_ROOT)+"/config/orderflow_writer.conf");
    std::string line;
    while(std::getline(f,line)){
        if(line.ends_with('\r'))line.pop_back();
        if(line.empty()||line.front()=='#')continue;
        auto pos=line.find(',');
        auto item=keys.extract(line.substr(0,pos));
        if(item.empty()||pos==line.npos)throw std::runtime_error("Invalid orderflow_writer key");
        auto& value=*item.mapped();
        auto end=line.data()+line.size();
        auto r=std::from_chars(line.data()+pos+1,end,value);
        if(r.ec!=std::errc{}||r.ptr!=end||value<1||value>1000000)throw std::runtime_error("Invalid orderflow_writer value");
    }
    if(!keys.empty()||batchRows>queueRows||ackMs>=timeoutMs)throw std::runtime_error("Invalid orderflow_writer configuration");
 }
};
}
