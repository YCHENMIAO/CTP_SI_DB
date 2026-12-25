#pragma once
#include "TraderSnapshot.hpp"
namespace td {
struct AccountManager {
    static std::vector<Account> build(const std::vector<Money>&);
};
}

