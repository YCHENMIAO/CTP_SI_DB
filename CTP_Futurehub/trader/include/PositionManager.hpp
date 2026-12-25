#pragma once
#include "TraderSnapshot.hpp"
namespace td {
struct PositionManager {
    static Holdings build(const std::vector<Position>&);
};
}

