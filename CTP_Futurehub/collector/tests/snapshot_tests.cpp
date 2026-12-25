#include "storage/SnapshotWriter.h"
#include <cfloat>
#include <fstream>
#include <iostream>
#include <unistd.h>
#include <cassert>
#include <sys/wait.h>
#include <csignal>
namespace fs=std::filesystem;
int main(int argc,char** argv){
    SnapshotNormalizer n;
    n.exchanges["TEST2703"]="CFFEX";
    CThostFtdcDepthMarketDataField r{};
    std::strcpy(r.InstrumentID,"TEST2703");
    std::strcpy(r.TradingDay,"20261217");
    std::strcpy(r.UpdateTime,"09:30:01");
    std::strcpy(r.ExchangeInstID,"TEST2703");
    std::strcpy(r.reserve1,"old");
    std::strcpy(r.reserve2,"legacy");
    int v=10;
#define INIT_DOUBLE(name) r.name=++v+0.125;
#define INIT_INT(name) r.name=++v;
#define INIT_STRING(name)
#define INIT_SYMBOL(name)
#define INIT_DATE(name)
#define INIT_SECOND(name)
#define FIELD(type,name) INIT_##type(name)
#include "snapshot/Fields.def"
#undef FIELD
    r.ClosePrice=DBL_MAX;
    r.UpdateMillisec=500;
    r.LastPrice=112.34;r.BidVolume5=55;
    auto a=n.make(r,1,1);
    assert(a.valid() && a.seconds==34201 && a.ActionDayDays==a.TradingDayDays);
    assert(fieldView(a.raw.ExchangeID)=="CFFEX");
    r.LastPrice=112.35;
    auto b=n.make(r,1,2);
    r.UpdateMillisec=1000;
    assert(!n.make(r,1,3).valid());
    r.UpdateMillisec=0;r.BidPrice1=DBL_MAX;
    assert(n.make(r,1,4).valid());
    r.TradingDay[0]=0;
    assert(!n.make(r,1,5).valid());
    SnapshotDispatcher q(2);
    assert(q.publish(a)&&q.publish(b)&&!q.publish(b));
    CtpSnapshot t;
    assert(q.storage.tryPop(t)&&t.meta.sequence==1);
    assert(q.storage.tryPop(t)&&t.meta.sequence==2);
    char tmp[]="/tmp/futures-wal-XXXXXX";
    auto dir=fs::path(mkdtemp(tmp));
    Batch rows;
    {
        SnapshotWal wal(dir,1);
        wal.append({a});wal.append({a,b});
        assert(wal.read(rows)&&rows.size()==1);
        wal.confirm();
        assert(wal.read(rows)&&rows.size()==2);
    }
    {
        SnapshotWal wal(dir);
        assert(wal.read(rows)&&rows.size()==2&&rows.back().meta.sequence==2);
        if(argc==2 && std::string(argv[1])=="--fixture"){
            std::ifstream in(std::string(FUTURES_ROOT)+"/config/account.local.txt");
            std::map<std::string,std::string> kv;
            std::string line,err;
            while(getline(in,line)){
                if(line.ends_with('\r'))line.pop_back();
                auto pos=line.find(',');
                if(pos!=line.npos)kv[line.substr(0,pos)]=line.substr(pos+1);
            }
            DDBConfig c;
            assert(LoadDDBConfig(kv,c,err));
            SnapshotWriter w(c,true);
            w.connect();w.send(rows);w.checkFixture();
            w.send(rows);w.checkFixture();
            std::cout<<"isolated stream/DFS LAST and replay OK\n";
        }
        wal.confirm();
        assert(!wal.read(rows));
        wal.append({a});
    }
    {
        std::ofstream(dir/"3.wal",std::ios::binary|std::ios::app).put('x');
        SnapshotWal wal(dir);
        assert(wal.read(rows));wal.confirm();
        bool failed=false;
        try{wal.read(rows);}catch(...){failed=true;}
        assert(failed && fs::exists(dir/"3.wal.bad"));
    }
    // Kill after fdatasync and before confirmation, then replay in another process.
    auto killed=dir/"killed";
    auto pid=fork();
    assert(pid>=0);
    if(pid==0){
        SnapshotWal wal(killed);
        wal.append({a,b});
        raise(SIGKILL);
        _exit(2);
    }
    int status;
    assert(waitpid(pid,&status,0)==pid && WIFSIGNALED(status) && WTERMSIG(status)==SIGKILL);
    {
        SnapshotWal wal(killed);
        assert(wal.read(rows)&&rows.size()==2&&rows[1].meta.sequence==2);
        wal.confirm();
        assert(!wal.read(rows));
    }
    // Verify FIFO ordering under load using independent producer and consumer.
    SnapshotDispatcher stress(1024);
    std::thread producer([&]{
        for(unsigned i=1;i<=200000;++i){
            a.meta.sequence=i;
            while(!stress.publish(a))std::this_thread::yield();
        }
    });
    for(unsigned i=1;i<=200000;++i){
        while(!stress.storage.tryPop(t))std::this_thread::yield();
        assert(t.meta.sequence==i);
    }
    producer.join();
    fs::remove_all(dir);
    std::cout<<"snapshot validation, queue, WAL restart and CRC OK\n";
}
