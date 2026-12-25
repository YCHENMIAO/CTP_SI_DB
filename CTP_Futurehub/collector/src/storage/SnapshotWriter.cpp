#include "storage/StreamConfig.h"
#include "storage/SnapshotWriter.h"
#include <fstream>
#include <cfloat>
#include <cmath>
#include <thread>
using namespace dolphindb;
namespace {
ConstantSP asTable(const Batch& rows){
    std::vector<std::string> names;
    std::vector<ConstantSP> columns;
#define FIELD(type,name) names.emplace_back(#name); columns.push_back(Util::createVector(DT_##type,rows.size()));
#include "snapshot/Fields.def"
#undef FIELD
    for(size_t i=0;i<rows.size();++i){
        const auto& s=rows[i];
        const auto& r=s.raw;
        int col=0;
        auto real=[&](double x){
            auto& c=columns[col++];
            if(std::isfinite(x)&&std::abs(x)!=DBL_MAX)c->setDouble(i,x);
            else {c->setNull(i);c->setNullFlag(true);}
        };
#define SET_DOUBLE(n) real(r.n)
#define SET_INT(n) columns[col++]->setInt(i,r.n)
#define SET_SECOND(n) columns[col++]->setInt(i,s.seconds)
#define SET_DATE(n) columns[col++]->setInt(i,s.n##Days)
#define SET_STRING(n) columns[col++]->setString(i,std::string(fieldView(r.n)))
#define SET_SYMBOL(n) SET_STRING(n)
#define FIELD(type,name) SET_##type(name);
#include "snapshot/Fields.def"
#undef FIELD
#undef SET_DATE
#undef SET_DOUBLE
#undef SET_INT
#undef SET_SECOND
#undef SET_STRING
#undef SET_SYMBOL
    }
    return Util::createTable(names,columns);
}
}
std::string SnapshotWriter::script(std::string s) const{
    if(fixture){
        for(auto [a,b]:std::map<std::string,std::string>{
            {"market_tick","futures_fixture_143754"},{"ctp_snapshot_stream","fixture_stream_143754"},
            {"ctp_snapshot_to_dfs","fixture_action_143754"}}){
            size_t pos=0;
            while((pos=s.find(a,pos))!=s.npos){s.replace(pos,a.size(),b);pos+=b.size();}
        }
    }
    return s;
}
void SnapshotWriter::connect(){
    if(!db.connect(cfg.host,cfg.port,cfg.user,cfg.password))
        throw std::runtime_error("DolphinDB unavailable");
    std::string init=streams::load().snapshot.ddl();
    for(auto f:{"00_validate_market_tick","01_validate_ctp_snapshot","02_create_snapshot_stream",
                "03_create_snapshot_subscription","04_check_snapshot_pipeline"}){
        std::ifstream in(std::string(FUTURES_ROOT)+"/ddl/"+f+".dos");
        if(!in)throw std::runtime_error("Missing collector DDL");
        init.append(std::istreambuf_iterator<char>(in),{});
        init+="\n";
    }
    if(!db.run(script(init))->getBool())throw std::runtime_error("DDB deployment failed");
}
void SnapshotWriter::send(const Batch& batch){
    for(auto& s:batch)if(!s.valid())throw std::runtime_error("Invalid snapshot");
    db.upload("snapshotBatch",asTable(batch));
    auto end=db.run(script(R"(
inserted=tableInsert{ctp_snapshot_stream}(snapshotBatch)
if(inserted!=rows(snapshotBatch)){throw "Partial snapshot insert"}
long(getPersistenceMeta(ctp_snapshot_stream).totalSize)
)"))->getLong();
    if(end<int64_t(batch.size()))throw std::runtime_error("Invalid stream offset");
    // Acknowledge only after the DFS table handler and persistent stream catch up.
    auto check=script(R"(
w=getStreamingStat().subWorkers
ack=select * from w where endsWith(string(topic),"/ctp_snapshot_stream/ctp_snapshot_to_dfs")
if(rows(ack)!=1 || ack.failedMsgCount[0]>0){throw "DFS subscriber failed"}
meta=getPersistenceMeta(ctp_snapshot_stream)
min([long(ack.lastMsgId[0])+1,long(getTopicProcessedOffset(ack.topic[0]))+1,long(meta.diskOffset)+long(meta.sizeOnDisk)])
)");
    for(int i=0;i<100;++i){
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        if(db.run(check)->getLong()>=end)return;
    }
    throw std::runtime_error("Snapshot acknowledgement timed out");
}
void SnapshotWriter::checkFixture(){
    if(!fixture)throw std::logic_error("Only for isolated tests");
    if(!db.run(script(R"(
a=select * from loadTable("dfs://market_tick",`ctp_snapshot) where InstrumentID=`TEST2703
if(rows(a)!=1 || a.LastPrice[0]!=112.35 || a.BidVolume5[0]!=55 || !isNull(a.ClosePrice[0])){throw "Fixture LAST/null/book mismatch"}
all(each(eqObj,values(a),values(select * from snapshotBatch where LastPrice=112.35)))
)"))->getBool())throw std::runtime_error("Fixture column mismatch");
}
