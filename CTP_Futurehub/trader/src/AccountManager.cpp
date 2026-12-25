#include "AccountManager.hpp"
#include <cmath>
namespace td {
std::vector<Account> AccountManager::build(const std::vector<Money>& rows) {
    if(rows.empty()) throw std::runtime_error("empty funds");
    std::vector<Account> result;
    for(auto& m:rows) {
        for(double v:{m.Balance,m.Available,m.CurrMargin,m.CloseProfit,m.PositionProfit,
                      m.Commission,m.Deposit,m.Withdraw})
            if(!std::isfinite(v) || std::abs(v)>1e100) throw std::runtime_error("invalid funds");
        Account a{m,m.CloseProfit+m.PositionProfit-m.Commission,m.Deposit-m.Withdraw,{},{}};
        if(m.Balance>0) {
            a.marginPct=m.CurrMargin/m.Balance*100;
            a.availablePct=m.Available/m.Balance*100;
        }
        result.push_back(a);
    }
    return result;
}
}

