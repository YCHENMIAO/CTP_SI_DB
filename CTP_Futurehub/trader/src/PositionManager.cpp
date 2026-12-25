#include "PositionManager.hpp"
namespace td {
Holdings PositionManager::build(const std::vector<Position>& rows) {
    Holdings h;
    h.rows=rows;
    for(auto& p:rows) {
        Key k{str(p.ExchangeID),str(p.InstrumentID),str(p.InvestUnitID),p.PosiDirection,
              p.HedgeFlag,p.PositionDate};
        // Split-date exchanges return separate rows. On combined rows YdPosition
        // is not the remaining historical quantity after intraday closes.
        int today=p.TodayPosition;
        if(k.exchange=="SHFE" || k.exchange=="INE") {
            if(k.date==THOST_FTDC_PSD_Today) today=p.Position;
            if(k.date==THOST_FTDC_PSD_History) today=0;
        }
        if(k.instrument.empty() || today<0 || today>p.Position)
            throw std::runtime_error("invalid position");
        auto& v=h.totals[k];
        v.today+=today;
        v.yesterday+=p.Position-today;
        v.openCost+=p.OpenCost;
    }
    return h;
}
}

