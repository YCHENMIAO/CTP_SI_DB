#ifndef GUI_CONFIG_H
#define GUI_CONFIG_H

#include <cstddef>
#include <array>

namespace GuiConfig
{
// SpreadPanel 默认使用最近 N 个有效配对价差计算均值和样本标准差。
inline constexpr std::size_t kDefaultSpreadStatsWindow = 100;
inline constexpr std::array<std::size_t, 4> kTickLimits{100, 500, 1000, 5000};
inline constexpr std::size_t kDefaultTickLimit = 1000;
inline constexpr std::array<std::size_t, 3> kMinuteBarLimits{100, 500, 1000};
inline constexpr std::size_t kDefaultMinuteBarLimit = 500;
inline constexpr std::size_t kMaxSpreadLegTicks = 50000;
}

#endif
