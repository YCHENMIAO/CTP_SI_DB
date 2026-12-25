#pragma once
#include "TraderSession.hpp"
namespace td {
// SDK threads only copy response fields. Main loop owns session and all queries.
template<class Api>
class TraderSpi final : public CThostFtdcTraderSpi {
    Api& api;
    Requests req;
    std::mutex mutex;
    std::deque<Event> inbox;
    bool overflow=false;
    TraderSession worker;
    void push(Event e) {
        std::lock_guard lock(mutex);
        if(inbox.size()>=100000) overflow=true;
        else inbox.push_back(std::move(e));
    }
    int send(State state,Job j,int id) {
        if(state==State::Authenticating) return api.ReqAuthenticate(&req.auth,id);
        if(state==State::LoggingIn) return api.ReqUserLogin(&req.login,id);
        if(j==Job::Settlement) return api.ReqQrySettlementInfoConfirm(&req.query,id);
        if(j==Job::Contracts) {
            CThostFtdcQryInstrumentField q{};
            return api.ReqQryInstrument(&q,id);
        }
        auto set=[&](auto& q) {
            std::memcpy(q.BrokerID,req.query.BrokerID,sizeof q.BrokerID);
            std::memcpy(q.InvestorID,req.query.InvestorID,sizeof q.InvestorID);
        };
        if(j==Job::Funds) {
            CThostFtdcQryTradingAccountField q{};
            set(q);
            return api.ReqQryTradingAccount(&q,id);
        }
        if(j==Job::Positions) {
            CThostFtdcQryInvestorPositionField q{};
            set(q);
            return api.ReqQryInvestorPosition(&q,id);
        }
        if(j==Job::Details) {
            CThostFtdcQryInvestorPositionDetailField q{};
            set(q);
            return api.ReqQryInvestorPositionDetail(&q,id);
        }
        return -1;
    }
public:
    TraderSpi(Api& a,const Requests& r,Settings s={}):api(a),req(r),worker(s,r){}
    auto snapshot() const {return worker.view.latest.load();}
    State poll(Time now=Clock::now(),bool refresh=false) {
        std::deque<Event> local;
        {
            std::lock_guard lock(mutex);
            if(overflow) {std::cerr<<"TD event queue overflow\n";return State::Failed;}
            local.swap(inbox);
        }
        auto sender=[&](State state,Job j,int n){return send(state,j,n);};
        for(auto& event:local) worker.receive(event,now,sender);
        if(refresh) worker.refresh(now);
        worker.tick(now,sender);
        return worker.status();
    }
    void OnFrontConnected() override {push({Connected{}});}
    void OnFrontDisconnected(int reason) override {push({Disconnected{reason}});}
    void OnRspError(Info* e,int n,bool last) override {
        push({Info{},n,e && e->ErrorID?e->ErrorID:-1,last});
    }
    void OnRspAuthenticate(Auth* r,Info* e,int n,bool last) override {
        push({r?*r:Auth{},n,e?e->ErrorID:0,last,r!=nullptr});
    }
    void OnRspUserLogin(Login* r,Info* e,int n,bool last) override {
        push({r?*r:Login{},n,e?e->ErrorID:0,last,r!=nullptr});
    }
    void OnRspQrySettlementInfoConfirm(Settlement* r,Info* e,int n,bool last) override {
        push({r?*r:Settlement{},n,e?e->ErrorID:0,last,r!=nullptr});
    }
    void OnRspQryTradingAccount(Money* r,Info* e,int n,bool last) override {
        push({r?*r:Money{},n,e?e->ErrorID:0,last,r!=nullptr});
    }
    void OnRspQryInvestorPosition(Position* r,Info* e,int n,bool last) override {
        push({r?*r:Position{},n,e?e->ErrorID:0,last,r!=nullptr});
    }
    void OnRspQryInvestorPositionDetail(Detail* r,Info* e,int n,bool last) override {
        push({r?*r:Detail{},n,e?e->ErrorID:0,last,r!=nullptr});
    }
    void OnRspQryInstrument(Contract* r,Info* e,int n,bool last) override {
        push({r?*r:Contract{},n,e?e->ErrorID:0,last,r!=nullptr});
    }
};
}

