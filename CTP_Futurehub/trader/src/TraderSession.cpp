#include "TraderSession.hpp"
#include "AccountManager.hpp"
#include "PositionManager.hpp"
#include "InstrumentManager.hpp"
#include <unistd.h>
#include <iomanip>
namespace td {
using namespace std::chrono;
static bool validDate(const std::string& d) {
        if(d.size()!=8 || d.find_first_not_of("0123456789")!=d.npos) return false;
        using namespace std::chrono;
        return (year(std::stoi(d.substr(0,4)))/std::stoi(d.substr(4,2))/std::stoi(d.substr(6))).ok();
    }

void TraderSession::fail(int code) {
    std::cerr<<"TD session failed request="<<id<<" code="<<code<<std::endl;
    phase=State::Failed;
    snapshot.online=false;
    for(auto& st:snapshot.status) st.stale=true;
    view.publish(snapshot);
}
void TraderSession::login(const Login& r,Time now) {
    auto day=str(r.TradingDay);
    if(!validDate(day) || (r.UserID[0] && str(r.UserID)!=user) ||
       (r.BrokerID[0] && str(r.BrokerID)!=broker)) return fail(-10);
    if(snapshot.day!=day) snapshot={};
    snapshot.day=day;
    snapshot.front=r.FrontID;
    snapshot.session=r.SessionID;
    snapshot.online=true;
    snapshot.settlement=State::Querying;
    phase=State::Querying;
    std::cerr<<"TD logged in day="<<day<<std::endl;
    scheduler.schedule(Job::Settlement,now);
    refresh(now);
    auto cached=InstrumentManager::load(day);
    if(cached.empty()) scheduler.schedule(Job::Contracts,now);
    else {
        snapshot.contracts=std::make_shared<Instruments>(std::move(cached));
        snapshot.status[int(Job::Contracts)]={std::time(nullptr),false,0};
        std::cerr<<"TD contracts cache rows="<<snapshot.contracts->size()<<std::endl;
    }
    view.publish(snapshot);
}
void TraderSession::refresh(Time now) {
    if(!snapshot.online) return;
    for(auto j:{Job::Funds,Job::Positions,Job::Details}) scheduler.schedule(j,now);
}
void TraderSession::report(Job j,size_t count) {
    std::cerr<<"TD "<<label(j)<<" OK rows="<<count<<" updated="<<std::time(nullptr)<<std::endl;
    if(!scheduler.cfg.show || !isatty(STDOUT_FILENO)) return;
    std::cout<<std::fixed<<std::setprecision(2);
    if(j==Job::Funds) for(auto& a:snapshot.funds) {
        auto& m=a.raw;
        std::cout<<"账户 **** "<<str(m.CurrencyID)<<" 权益 "<<m.Balance<<" 可用 "<<m.Available
                 <<" 保证金 "<<m.CurrMargin<<" 持仓盈亏 "<<m.PositionProfit<<" 平仓盈亏 "<<m.CloseProfit
                 <<" 手续费 "<<m.Commission<<" 净盈亏 "<<a.pnl<<" 净入金 "<<a.netDeposit;
        if(a.marginPct) std::cout<<" 保证金占比 "<<*a.marginPct<<"% 可用比例 "<<*a.availablePct<<'%';
        else std::cout<<" 比例不可用";
        std::cout<<std::endl;
    }
    if(j==Job::Positions) for(auto& [key,v]:snapshot.positions.totals)
        std::cout<<key.exchange<<" "<<key.instrument<<" 方向 "<<key.side<<" 套保标志 "<<key.hedge
                 <<" 今 "<<v.today<<" 昨 "<<v.yesterday<<std::endl;
    if(j==Job::Details) for(auto& d:snapshot.details)
        std::cout<<str(d.InstrumentID)<<" 开仓日 "<<str(d.OpenDate)<<" 方向 "<<d.Direction
                 <<" 数量 "<<d.Volume<<" 开仓价 "<<d.OpenPrice<<std::endl;
}
void TraderSession::commit(Job j,Time now) {
    size_t count=0;
    switch(j) {
    case Job::Settlement:
        snapshot.settlement=batch.confirmed?State::Confirmed:State::NoRecord;
        std::cerr<<(batch.confirmed?"TD 已查到同日结算确认记录":"TD 未查到同日结算确认记录")<<std::endl;
        count=batch.confirmed;
        break;
    case Job::Funds:
        snapshot.funds=AccountManager::build(batch.money);
        count=snapshot.funds.size();
        break;
    case Job::Positions: {
        auto h=PositionManager::build(batch.positions);
        if(h.totals!=snapshot.positions.totals) {
            snapshot.status[int(Job::Details)].stale=true;
            scheduler.schedule(Job::Details,now);
        }
        snapshot.positions=std::move(h);
        count=snapshot.positions.rows.size();
        break;
    }
    case Job::Details:
        snapshot.details=std::move(batch.details);
        count=snapshot.details.size();
        break;
    case Job::Contracts: {
        auto rows=std::make_shared<Instruments>(InstrumentManager::build(batch.contracts));
        InstrumentManager::save(snapshot.day,*rows);
        snapshot.contracts=rows;
        count=rows->size();
        break;
    }
    default: return;
    }
    snapshot.status[int(j)]={std::time(nullptr),false,0};
    report(j,count);
}
void TraderSession::complete(Time now,int error,bool transient) {
    Job j=scheduler.active.job;
    if(!error) {
        try {commit(j,now);}
        catch(const std::exception&) {error=-12;}
    }
    batch={};
    if(error) {
        auto& stamp=snapshot.status[int(j)];
        stamp.stale=true;
        stamp.error=error;
        std::cerr<<"TD "<<label(j)<<" stale code="<<error<<" request="<<id<<std::endl;
        if(j==Job::Settlement) snapshot.settlement=State::Failed;
    }
    view.publish(snapshot);
    if(error && transient && scheduler.retry(now)) return;
    scheduler.finish();
    if(j==Job::Funds || j==Job::Positions)
        scheduler.schedule(j,now+seconds(j==Job::Funds?scheduler.cfg.funds:scheduler.cfg.positions));
}
void TraderSession::tick(Time now,const Sender& send) {
    if(phase==State::Authenticating || phase==State::LoggingIn) {
        if(now>=deadline) fail(-11);
        return;
    }
    if(!snapshot.online) return;
    if(scheduler.active.job!=Job::None && now>=scheduler.deadline) complete(now,-11,true);
    Job j=scheduler.start(now);
    if(j!=Job::None) {
        int rc=send(phase,j,++id);
        if(rc) complete(now,rc,rc==-2 || rc==-3);
    }
}
void TraderSession::receive(const Event& e,Time now,const Sender& send) {
    if(phase==State::Failed) return;
    if(std::holds_alternative<Connected>(e.data)) {
        if(phase!=State::Offline) return;
        phase=State::Authenticating;
        deadline=now+seconds(30);
        std::cerr<<"TD connected, authenticating"<<std::endl;
        if(int rc=send(phase,Job::None,++id)) fail(rc);
        return;
    }
    if(auto d=std::get_if<Disconnected>(&e.data)) {
        scheduler.reset();
        batch={};
        phase=State::Offline;
        snapshot.online=false;
        snapshot.settlement=State::Offline;
        for(auto& st:snapshot.status) st.stale=true;
        view.publish(snapshot);
        std::cerr<<"TD disconnected, all stale reason="<<d->reason<<std::endl;
        return;
    }
    if(e.id!=id || phase==State::Offline) return;
    if(phase!=State::Querying) {
        if(e.error) return fail(e.error);
        if(!e.last) return;
        if(!e.present) return fail(-10);
        if(phase==State::Authenticating && std::holds_alternative<Auth>(e.data)) {
            phase=State::LoggingIn;
            deadline=now+seconds(30);
            std::cerr<<"TD authenticated"<<std::endl;
            if(int rc=send(phase,Job::None,++id)) fail(rc);
        } else if(phase==State::LoggingIn && std::holds_alternative<Login>(e.data))
            login(std::get<Login>(e.data),now);
        return;
    }
    Job j=scheduler.active.job;
    if(j==Job::None) return;
    if(e.error) return complete(now,e.error,e.error==-2 || e.error==-3);
    auto valid=[&](auto& r){
        return (!r.BrokerID[0] || str(r.BrokerID)==broker) &&
               (!r.InvestorID[0] || str(r.InvestorID)==user);
    };
    if(auto r=std::get_if<Settlement>(&e.data); r && j==Job::Settlement) {
        auto date=str(r->ConfirmDate);
        if(!valid(*r) || (!date.empty() && !validDate(date))) batch.invalid=true;
        if(e.present && date==snapshot.day) batch.confirmed=true;
    } else if(auto r=std::get_if<Money>(&e.data); r && j==Job::Funds) {
        if(r->BrokerID[0] && str(r->BrokerID)!=broker) batch.invalid=true;
        if(e.present) batch.money.push_back(*r);
    } else if(auto r=std::get_if<Position>(&e.data); r && j==Job::Positions) {
        if(!valid(*r)) batch.invalid=true;
        if(e.present) batch.positions.push_back(*r);
    } else if(auto r=std::get_if<Detail>(&e.data); r && j==Job::Details) {
        if(!valid(*r)) batch.invalid=true;
        if(e.present) batch.details.push_back(*r);
    } else if(auto r=std::get_if<Contract>(&e.data); r && j==Job::Contracts) {
        if(e.present && r->ProductClass==THOST_FTDC_PC_Futures) batch.contracts.push_back(*r);
    } else return;
    scheduler.touch(now);
    if(e.last) complete(now,batch.invalid?-10:0,false);
}
}

