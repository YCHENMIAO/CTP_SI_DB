#include "storage/StreamConfig.h"
#include "orderflow/Store.h"
#include <algorithm>
#include <thread>
#include <cmath>
#include <fstream>
#include <regex>
#include <iostream>
using namespace dolphindb;
namespace flow {
I nowMs(){return CurrentReceiveTimeMs()+28800000;}
namespace {
struct Rows {
    int n,row=-1,k=0;
    std::vector<std::string> names;
    std::vector<ConstantSP> cols;
    std::map<int,std::pair<VectorSP,VectorSP>> arrays;
    explicit Rows(int count):n(count){}
    void next(){++row;k=0;}
    ConstantSP column(DATA_TYPE type){
        if(row==0){
            names.push_back("c"+std::to_string(k));
            cols.push_back(Util::createVector(type,n));
        }
        return cols.at(k++);
    }
    void symbol(const char* s){column(DT_SYMBOL)->setString(row,s);}
    void num(I x){column(DT_LONG)->setLong(row,x);}
    void integer(int x,DATA_TYPE t=DT_INT){column(t)->setInt(row,x);}
    void time(I x){column(DT_TIMESTAMP)->setLong(row,x);}
    void real(double x){
        auto c=column(DT_DOUBLE);
        if(std::isfinite(x)&&std::abs(x)<1e18)c->setDouble(row,x);
        else {c->setNull(row);c->setNullFlag(true);}
    }
    static int checked(I v){
        // INT_MIN is the DolphinDB INT null sentinel.
        if(v<=INT32_MIN||v>INT32_MAX)throw std::overflow_error("Order flow value outside DDB INT range");
        return static_cast<int>(v);
    }
    void amount(I x,bool compact){
        if(compact)integer(checked(x));else num(x);
    }
    void array(const Levels& a,bool compact=false){
        const auto type=compact?DT_INT:DT_LONG;
        int idx=k++;
        if(!row){
            names.push_back("c"+std::to_string(idx));cols.emplace_back();
            arrays[idx]={Util::createVector(DT_INT,n),Util::createVector(type,0,n)};
        }
        auto& [ends,values]=arrays.at(idx);
        if(a.empty()){
            values->append(Util::createNullConstant(type));
            values->setNullFlag(true);
        }else for(auto v:a)values->append(compact?Util::createInt(checked(v)):Util::createLong(v));
        ends->setInt(row,values->size());
    }
    ConstantSP table(){
        for(auto& [i,p]:arrays)cols[i]=Util::createArrayVector(p.first,p.second);
        return Util::createTable(names,cols);
    }
};
std::string file(const std::string& name){
    std::ifstream in(std::string(FUTURES_ROOT)+"/ddl/"+name+".dos");
    if(!in)throw std::runtime_error("Missing "+name);
    return std::string(std::istreambuf_iterator<char>(in),{})+"\n";
}
std::string dateLiteral(int date){
    auto str=std::to_string(date);
    if(str.size()!=8||date<20190101||date>=20360101)throw std::runtime_error("Expected YYYYMMDD");
    return str.substr(0,4)+"."+str.substr(4,2)+"."+str.substr(6);
}
}
Store::Store(const DDBConfig& c,bool test):
    path(test?"dfs://flow_fixture_153345":"dfs://market_tick"),
    stream(test?"flow_fixture_stream_153345":"orderflow_tick_stream"),
    action(test?"flow_fixture_dfs_153345":"orderflow_tick_to_dfs"){
    if(!db.connect(c.host,c.port,c.user,c.password))throw std::runtime_error("DDB connection failed");
}
void Store::deploy(){
    auto init="dbPath=\""+path+"\"\nstreamName=\""+stream+"\"\naction=\""+action+"\"\n";
    db.run(streams::load().orderflow.ddl()+init+file("06_orderflow")+file("08_validate_minutes")+file("07_orderflow_subscribe")+file("04_check_snapshot_pipeline")+file("09_minutes")+file("10_minute_subscribe"));
}
I Store::insert(const std::string& name,const ConstantSP& table,bool publish){
    if(!table->rows())return 0;
    db.upload("flowBatch",table);
    std::string dest=publish?stream:"loadTable(\""+path+"\",`"+name+")";
    std::string sql="written=tableInsert{"+dest+"}(flowBatch)\nif(written!=rows(flowBatch)){throw \"Incomplete write\"}\n";
    if(!publish){db.run(sql+"true");return 0;}
    auto end=db.run(sql+"long(getPersistenceMeta("+stream+").totalSize)")->getLong();
    if(end<table->rows())throw std::runtime_error("Bad orderflow offset");
    return end;
}
I Store::confirmed(){
    auto check="w=getStreamingStat().subWorkers\na=select * from w where endsWith(string(topic),\"/"+stream+"/"+action+"\")\n"
               "if(rows(a)!=1 || a.failedMsgCount[0]>0){throw \"Order flow subscriber failed\"}\n"
               "pm=getPersistenceMeta("+stream+")\nmin([long(getTopicProcessedOffset(a.topic[0]))+1,long(pm.diskOffset)+long(pm.sizeOnDisk)])";
    return db.run(check)->getLong();
}
void Store::schedule(const std::string& symbol,int date){
    if(!std::regex_match(symbol,std::regex("[A-Za-z]{1,6}[0-9]{3,4}")))throw std::runtime_error("Invalid contract");
    db.run("keys=select distinct TradingDay as d,InstrumentID as sym,bar(EventTime,60000) as ts from loadTable(\""+path+"\",`orderflow_tick) where TradingDay="+dateLiteral(date)+",InstrumentID=`"+symbol+",AlgorithmVersion=1\n"
           "tableInsert("+stream+"_pending_v1,keys.d,keys.sym,keys.ts,take(long(getPersistenceMeta("+stream+").totalSize),rows(keys)))");
}
void Store::replay(const std::string& symbol,int date){
    if(!std::regex_match(symbol,std::regex("[A-Za-z]{1,6}[0-9]{3,4}")))throw std::runtime_error("Invalid contract");
    db.run(file("09_minutes")+"flowReplayV1(\""+path+"\","+dateLiteral(date)+",`"+symbol+")");
}
void Store::write(const Result& r,bool publish){
    auto end=send(r,publish);
    if(!publish||!end)return;
    for(int i=0;i<100;++i){
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        if(confirmed()>=end)return;
    }
    throw std::runtime_error("Order flow ACK timeout");
}
I Store::send(const Result& r,bool publish){
    if(!publish && r.ticks.size()>=50000)db.run("if(getTSDBCacheEngineMemSize()[0]>100000000){flushTSDBCache()}");
    if(!r.ticks.empty()){
        Rows out(r.ticks.size());
        for(auto& a:r.ticks){
            const auto& t=a.in.t;
            out.next();out.integer(a.in.day,DT_DATE);out.integer(a.in.action,DT_DATE);
            out.symbol(t.exchange);out.symbol(t.symbol);out.integer(t.eventTimeMs/1000%86400,DT_SECOND);
            out.integer(t.eventTimeMs%1000);out.time(t.eventTimeMs);
            out.real(t.lastPrice);out.integer(t.volume);out.real(t.turnover);out.real(t.openInterest);
            out.amount(a.volume,publish);out.real(a.turnover);out.real(a.oi);out.real(a.avg);
            out.amount(a.buy,publish);out.amount(a.sell,publish);out.amount(a.buy-a.sell,publish);out.amount(a.unknown,publish);
            out.real(a.spec.tick);out.integer(a.spec.multiple);
            out.array(a.prices,publish);out.array(a.buys,publish);out.array(a.sells,publish);
            out.column(DT_CHAR)->setChar(out.row,a.state);
            out.amount(a.slack,publish);out.integer(a.expansion);out.integer(1);out.integer(a.flags);
        }
        return insert("orderflow_tick",out.table(),publish);
    }
    return 0;
}
std::vector<std::pair<std::string,int>> Store::days(int from,int to){
    auto t=db.run("select count(*) as n from loadTable(\"dfs://market_tick\",`ctp_snapshot) where TradingDay between "+
        dateLiteral(from)+":"+dateLiteral(to)+" group by InstrumentID,TradingDay order by TradingDay,InstrumentID");
    std::vector<std::pair<std::string,int>> out;
    for(int i=0;i<t->rows();++i){
        auto day=t->getColumn(1)->getString(i);
        std::erase(day,'.');
        out.emplace_back(t->getColumn(0)->getString(i),std::stoi(day));
    }
    return out;
}
Engine Store::read(std::string symbol,int date,bool quick){
    if(!std::regex_match(symbol,std::regex("[A-Za-z]{1,6}[0-9]{3,4}")))throw std::runtime_error("Invalid contract");
    auto filter=" where TradingDay="+dateLiteral(date)+" and InstrumentID=`"+symbol;
    std::string sql=quick?
        "select * from loadTable(\""+path+"\",`orderflow_tick)"+filter+" and AlgorithmVersion=1 order by EventTime":
        "select TradingDay,ActionDay,ExchangeID,InstrumentID,UpdateTime,UpdateMillisec,LastPrice,Volume,Turnover,OpenInterest,BidPrice1,BidVolume1,AskPrice1,AskVolume1 from loadTable(\"dfs://market_tick\",`ctp_snapshot)"+filter+" order by ActionDay,UpdateTime,UpdateMillisec";
    auto table=db.run(sql);
    Engine engine;
    Spec spec{};
    for(int i=0;i<table->rows();++i){
        auto c=[&](int j){return table->getColumn(j);};
        auto real=[&](int j){return c(j)->isNull(i)?NAN:c(j)->getDouble(i);};
        auto num=[&](int j){return c(j)->getLong(i);};
        auto array=[&](int j){
            auto v=c(j)->get(i);Levels out;
            for(int k=0;k<v->size();++k)if(!v->isNull(k))out.push_back(v->getLong(k));
            return out;
        };
        Input x{};
        auto& t=x.t;
        x.day=c(0)->getInt(i);x.action=c(1)->getInt(i);
        auto actionDay=c(1)->getString(i);std::erase(actionDay,'.');
        std::snprintf(t.tradingDay,9,"%08d",date);
        std::snprintf(t.actionDay,9,"%.8s",actionDay.c_str());
        std::snprintf(t.exchange,9,"%.8s",c(2)->getString(i).c_str());
        std::snprintf(t.symbol,31,"%.30s",symbol.c_str());
        t.recvTimeMs=t.eventTimeMs=x.action*86400000LL+c(4)->getInt(i)*1000+c(5)->getInt(i);
        int base=quick?7:6;
        t.lastPrice=real(base);t.volume=c(base+1)->getInt(i);
        t.turnover=real(base+2);t.openInterest=real(base+3);
        t.tickId=BuildTickId(t);
        if(quick){
            Tick a{};a.in=x;a.volume=num(11);a.turnover=real(12);a.oi=real(13);a.avg=real(14);
            a.buy=num(15);a.sell=num(16);a.unknown=num(18);a.spec={real(19),c(20)->getInt(i)};
            a.prices=array(21);a.buys=array(22);a.sells=array(23);
            a.state=c(24)->getChar(i);a.slack=num(25);a.expansion=c(26)->getInt(i);a.flags=c(28)->getInt(i);
            engine.accept(std::move(a));
        }else{
            if(!i)spec=instrument(symbol,t.exchange,date);
            t.bidPrice1=real(10);t.bidVolume1=c(11)->getInt(i);
            t.askPrice1=real(12);t.askVolume1=c(13)->getInt(i);
            engine.update(x,spec);
        }
    }
    return engine;
}
}
