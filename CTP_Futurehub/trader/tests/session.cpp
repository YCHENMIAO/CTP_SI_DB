#include "TraderSpi.hpp"
#include "InstrumentManager.hpp"
#include "AccountManager.hpp"
#include "PositionManager.hpp"
#include <filesystem>
#include <fstream>
#include <unistd.h>
using namespace td;
using namespace std::chrono_literals;
#define CHECK(x) do { if(!(x)) throw std::runtime_error(#x); } while(false)
struct Fake {
    int count=0,rc=0;
    Job job=Job::None;
    int sent(int n,Job j) {
        CHECK(n==++count);
        job=j;
        int result=rc;
        rc=0;
        return result;
    }
    int ReqAuthenticate(CThostFtdcReqAuthenticateField* a,int n) {
        CHECK(str(a->AppID)=="test");
        return sent(n,Job::None);
    }
    int ReqUserLogin(CThostFtdcReqUserLoginField* l,int n) {
        CHECK(str(l->Password)=="pass");
        return sent(n,Job::None);
    }
    int ReqQrySettlementInfoConfirm(CThostFtdcQrySettlementInfoConfirmField* q,int n) {
        CHECK(str(q->InvestorID)=="123");
        return sent(n,Job::Settlement);
    }
    int ReqQryTradingAccount(CThostFtdcQryTradingAccountField* q,int n) {
        CHECK(str(q->InvestorID)=="123");
        return sent(n,Job::Funds);
    }
    int ReqQryInvestorPosition(CThostFtdcQryInvestorPositionField*,int n) {return sent(n,Job::Positions);}
    int ReqQryInvestorPositionDetail(CThostFtdcQryInvestorPositionDetailField*,int n) {return sent(n,Job::Details);}
    int ReqQryInstrument(CThostFtdcQryInstrumentField* q,int n) {
        CHECK(!q->InstrumentID[0]);return sent(n,Job::Contracts);
    }
};
int main() {
    namespace fs=std::filesystem;
    char dir[]="/tmp/td-test-XXXXXX";
    CHECK(mkdtemp(dir));
    fs::current_path(dir);
    Config c{{"brokerId","9999"},{"userId","123"},{"passwd","pass"},{"product",""},
             {"appid","test"},{"authcode","fake"}};
    Requests req(c);
    Auth auth{};
    Login login{};
    strcpy(login.TradingDay,"20261218");
    Settlement row{};
    Info error{};
    error.ErrorID=3;
    Fake api;
    TraderSpi spi(api,req);
    Time t=Clock::now();
    auto step=[&] {spi.poll(t+=1100ms);};
    auto connect=[&] {
        spi.OnFrontConnected();
        spi.OnFrontConnected();
        CHECK(spi.poll(t)==State::Authenticating);
        spi.OnRspAuthenticate(&auth,nullptr,api.count,true);
        CHECK(spi.poll(t)==State::LoggingIn);
        spi.OnRspUserLogin(&login,nullptr,api.count,true);
        CHECK(spi.poll(t)==State::Querying);
        CHECK(api.job==Job::Settlement);
    };
    connect();
    CHECK(api.count==3);
    spi.OnFrontDisconnected(4097);
    CHECK(spi.poll(t)==State::Offline);
    t+=2s;
    connect();
    CHECK(api.count==6);
    spi.OnRspQrySettlementInfoConfirm(nullptr,&error,3,true);
    strcpy(row.ConfirmDate,"20261218");
    spi.OnRspQrySettlementInfoConfirm(&row,nullptr,6,false);
    spi.poll(t);
    CHECK(spi.snapshot()->settlement==State::Querying);
    spi.OnRspQrySettlementInfoConfirm(nullptr,nullptr,6,true);
    spi.poll(t+1099ms);
    CHECK(api.count==6 && spi.snapshot()->settlement==State::Confirmed);
    api.rc=-3;
    step();
    CHECK(api.job==Job::Funds);
    step();
    CHECK(api.count==7);
    step();
    CHECK(api.count==8 && api.job==Job::Funds);
    Money m{};
    m.Balance=100; m.Available=60; m.CurrMargin=40;
    m.PositionProfit=10; m.Commission=2;
    spi.OnRspQryTradingAccount(&m,nullptr,8,true);
    step();
    CHECK(spi.snapshot()->funds.at(0).pnl==8 && *spi.snapshot()->funds.at(0).marginPct==40);
    m.Balance=0;
    CHECK(!AccountManager::build({m})[0].availablePct);
    CHECK(api.job==Job::Positions);
    Position p{};
    strcpy(p.InstrumentID,"TL2703");
    strcpy(p.ExchangeID,"CFFEX");
    p.Position=5;p.TodayPosition=2;p.YdPosition=9;
    spi.OnRspQryInvestorPosition(&p,nullptr,9,false);
    step();
    CHECK(api.count==9 && spi.snapshot()->positions.rows.empty());
    spi.OnRspQryInvestorPosition(nullptr,nullptr,9,true);
    step();
    CHECK(spi.snapshot()->positions.totals.begin()->second.yesterday==3);
    strcpy(p.ExchangeID,"SHFE");
    p.PositionDate='1';
    auto old=p;old.PositionDate='2';
    auto h=PositionManager::build({p,old});
    CHECK(h.totals.size()==2 && h.totals.begin()->second.today==5 && h.totals.rbegin()->second.yesterday==5);
    CHECK(api.job==Job::Details);
    Detail d{};d.Volume=5;
    spi.OnRspQryInvestorPositionDetail(&d,nullptr,10,true);
    step();
    CHECK(api.job==Job::Contracts && spi.snapshot()->details.size()==1);
    Contract contract{};
    strcpy(contract.ExchangeID,"CFFEX");strcpy(contract.InstrumentID,"TL2703");
    contract.ProductClass='1';contract.PriceTick=0.01;
    spi.OnRspQryInstrument(&contract,nullptr,11,false);
    contract.ProductClass='2';
    spi.OnRspQryInstrument(&contract,nullptr,11,true);
    step();
    CHECK(spi.snapshot()->contracts->size()==1 && spi.snapshot()->ready());
    CHECK(InstrumentManager::load("20261218").size()==1 && InstrumentManager::load("20261219").empty());
    spi.poll(t,true);
    CHECK(api.job==Job::Funds && api.count==12);
    spi.OnRspQryTradingAccount(nullptr,&error,12,true);
    step();
    CHECK(!spi.snapshot()->ready() && spi.snapshot()->status[1].stale && spi.snapshot()->funds.size()==1);
    CHECK(api.job==Job::Positions);
    spi.OnRspQryInvestorPosition(&p,nullptr,13,false);
    spi.OnRspQryInvestorPosition(nullptr,&error,13,true);
    step();
    CHECK(spi.snapshot()->status[2].stale && spi.snapshot()->positions.rows.size()==1);
    spi.OnFrontDisconnected(4097);
    step();
    CHECK(!spi.snapshot()->online && spi.snapshot()->positions.rows.size()==1);
    connect();
    spi.OnRspQrySettlementInfoConfirm(nullptr,nullptr,api.count,true);
    step();
    CHECK(spi.snapshot()->settlement==State::NoRecord);
    spi.OnRspQryTradingAccount(&m,nullptr,api.count,true);
    step();
    CHECK(api.job==Job::Positions);
    spi.OnRspQryInvestorPosition(nullptr,nullptr,api.count,true);
    step();
    CHECK(spi.snapshot()->positions.rows.empty() && spi.snapshot()->status[3].stale);
    CHECK(api.job==Job::Details);
    const int last=api.count;
    spi.OnRspQryInvestorPositionDetail(nullptr,nullptr,last,true);
    step();
    CHECK(api.count==last && spi.snapshot()->details.empty());
    std::ofstream("cache/instruments.csv",std::ios::app)<<"broken";
    CHECK(InstrumentManager::load("20261218").empty());
    spi.poll(t+=11s);
    CHECK(api.job==Job::Funds);
    spi.poll(t+=31s);
    CHECK(spi.snapshot()->status[1].stale);
    spi.poll(t+=2200ms);
    CHECK(api.count==last+2);
    spi.OnRspQryTradingAccount(&m,nullptr,last+1,true);
    step();
    CHECK(spi.snapshot()->status[1].stale);
    for(int i=0;i<5;++i) {
        Fake f;
        TraderSpi s(f,req);
        if(i==0) f.rc=-2;
        s.OnFrontConnected();
        s.poll(t);
        if(i==1) s.OnRspAuthenticate(nullptr,&error,1,true);
        if(i==2) {
            s.OnRspAuthenticate(&auth,nullptr,1,true);
            s.OnRspUserLogin(nullptr,&error,2,true);
        }
        if(i==3) s.OnRspError(&error,1,true);
        CHECK(s.poll(t+31s)==State::Failed);
        s.OnFrontDisconnected(4097);
        s.OnFrontConnected();
        s.poll(t+32s);
        CHECK(f.count==(i==2?2:1));
    }
    // Retry exhaustion, one request at a time and deduplication.
    QueryScheduler q(Settings{});
    q.schedule(Job::Funds,t);
    q.schedule(Job::Funds,t);
    CHECK(q.queue.size()==1 && q.start(t)==Job::Funds);
    CHECK(q.retry(t) && q.start(t+2199ms)==Job::None);
    CHECK(q.start(t+2200ms)==Job::Funds && q.retry(t+2200ms));
    CHECK(q.start(t+6600ms)==Job::Funds && !q.retry(t+6600ms));
    // Settlement query failure must not block the next query.
    spi.OnFrontDisconnected(4097);
    step();
    connect();
    spi.OnRspQrySettlementInfoConfirm(nullptr,&error,api.count,true);
    step();
    CHECK(spi.snapshot()->status[0].stale && api.job==Job::Funds);
    fs::remove("cache/instruments.csv");
    fs::remove("cache/instruments.meta.json");
    fs::remove("cache");
    fs::current_path("/tmp");
    fs::remove(dir);
    c["userId"]=std::string(100,'0');
    try { Requests oversized(c); return 1; } catch(const std::runtime_error&) {}
}

