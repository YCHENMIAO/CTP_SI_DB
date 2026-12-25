#pragma once
#include "TraderSnapshot.hpp"
namespace td {
struct InstrumentManager {
    static Instruments build(const std::vector<Contract>&);
    static void save(const std::string&,const Instruments&);
    static Instruments load(const std::string&);
};
}

