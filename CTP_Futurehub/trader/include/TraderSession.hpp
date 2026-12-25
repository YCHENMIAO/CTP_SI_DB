#pragma once
#include "QueryScheduler.hpp"
#include "TraderSnapshot.hpp"
#include <variant>
#include <functional>
namespace td {
struct Connected {};
struct Disconnected {int reason;};
using Auth=CThostFtdcRspAuthenticateField;
using Payload=std::variant<Connected,Disconnected,Auth,Login,Info,Settlement,Money,Position,Detail,Contract>;
struct Event {
    Payload data;
    int id=0,error=0;
    bool last=true,present=true;
};
struct Batch {
    bool confirmed=false,invalid=false;
    std::vector<Money> money;
    std::vector<Position> positions;
    std::vector<Detail> details;
    std::vector<Contract> contracts;
};
class TraderSession {
    State phase=State::Offline;
    int id=0;
    Time deadline{};
    QueryScheduler scheduler;
    Batch batch;
    std::string broker,user;
    Snapshot snapshot;
    void fail(int code);
    void login(const Login&,Time);
    void complete(Time,int,bool);
    void commit(Job,Time);
    void report(Job,size_t);
public:
    using Sender=std::function<int(State,Job,int)>;
    TraderSnapshot view;
    TraderSession(Settings s,const Requests& r):scheduler(s),broker(str(r.login.BrokerID)),user(str(r.login.UserID)){}
    void receive(const Event&,Time,const Sender&);
    void tick(Time,const Sender&);
    void refresh(Time);
    State status() const {return phase;}
};
}

