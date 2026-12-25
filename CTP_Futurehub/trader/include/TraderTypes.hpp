#pragma once
#include <ThostFtdcTraderApi.h>
#include <chrono>
#include <cstring>
#include <iostream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>

namespace td {
using Config = std::map<std::string,std::string>;
struct Requests {
    CThostFtdcReqAuthenticateField auth{};
    CThostFtdcReqUserLoginField login{};
    CThostFtdcQrySettlementInfoConfirmField query{};
    template<size_t N>
    static void put(char (&dst)[N], const Config& c, const std::string& key) {
        const auto& s=c.at(key);
        if ((s.empty() && key!="product") || s.size()>=N || s.find('\0')!=s.npos)
            throw std::runtime_error("Invalid field: "+key);
        std::memcpy(dst,s.c_str(),s.size()+1);
    }
    explicit Requests(const Config& c) {
        put(auth.BrokerID,c,"brokerId");
        put(auth.UserID,c,"userId");
        put(auth.UserProductInfo,c,"product");
        put(auth.AuthCode,c,"authcode");
        put(auth.AppID,c,"appid");
        put(login.BrokerID,c,"brokerId");
        put(login.UserID,c,"userId");
        put(login.Password,c,"passwd");
        put(query.BrokerID,c,"brokerId");
        put(query.InvestorID,c,"userId");
    }
};

enum class State { Offline, Authenticating, LoggingIn, Querying, Confirmed, NoRecord, Failed };
using Clock=std::chrono::steady_clock;
using Info=CThostFtdcRspInfoField;


using Money=CThostFtdcTradingAccountField;
using Position=CThostFtdcInvestorPositionField;
using Detail=CThostFtdcInvestorPositionDetailField;
using Contract=CThostFtdcInstrumentField;
using Settlement=CThostFtdcSettlementInfoConfirmField;
using Login=CThostFtdcRspUserLoginField;
template<size_t N> std::string str(const char (&x)[N]) { return {x,strnlen(x,N)}; }
enum class Job { Settlement, Funds, Positions, Details, Contracts, None };
inline const char* label(Job j) {
    constexpr const char* names[]{"settlement","funds","positions","details","contracts","none"};
    return names[int(j)];
}
struct Settings {
    int interval=1100, timeout=30000, retries=2, backoff=2200, funds=10, positions=10;
    bool show=false;
    static Settings read();
};
}

