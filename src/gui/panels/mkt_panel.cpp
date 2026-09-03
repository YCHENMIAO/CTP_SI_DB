#include "gui/panels/MarketPanel.h"

#include "DataBuffer.h"
#include "MarketDataViewService.h"
#include "MinuteBarService.h"
#include "VolumeProfileService.h"
#include "FootprintService.h"
#include "indicator.h"
#include "gui/GuiConfig.h"
#include "imgui.h"
#include "implot.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <limits>
#include <map>
#include <unordered_map>

namespace
{

// CTP 的 ActionDay 表示行情实际发生的自然日，夜盘时比 TradingDay 更适合作为横轴日期。
// 返回 Unix 本地时间戳（含毫秒小数），ImPlotScale_Time 会将其格式化为时间标签。
bool GetTickTimestamp(const MarketTick& tick, double& timestamp)
{
    const char* date = tick.actionDay[0] != '\0' ? tick.actionDay : tick.tradingDay;
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
    if (std::sscanf(date, "%4d%2d%2d", &year, &month, &day) != 3 ||
        tick.eventTimeMs <= 0)
        return false;

    std::tm localTime{};
    localTime.tm_year = year - 1900;
    localTime.tm_mon = month - 1;
    localTime.tm_mday = day;
    localTime.tm_hour = hour;
    localTime.tm_min = minute;
    localTime.tm_sec = second;
    localTime.tm_isdst = -1;
    const std::time_t seconds = std::mktime(&localTime);
    if (seconds < 0)
        return false;

    timestamp = static_cast<double>(tick.eventTimeMs) / 1000.0;
    return timestamp >= 0.0;
}

double GetBarWidth(const std::vector<double>& x)
{
    double minimumSpacing = 1.0;
    bool foundSpacing = false;
    for (std::size_t i = 1; i < x.size(); ++i)
    {
        const double spacing = x[i] - x[i - 1];
        if (spacing > 0.0 && (!foundSpacing || spacing < minimumSpacing))
        {
            minimumSpacing = spacing;
            foundSpacing = true;
        }
    }
    return std::max(minimumSpacing * 0.8, 0.001);
}

bool RenderSelectedButton(const char* label, bool selected)
{
    if (selected)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                              ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    }
    const bool pressed = ImGui::Button(label);
    if (selected)
        ImGui::PopStyleColor(2);
    return pressed;
}

std::int64_t GetMinuteVolume(const std::vector<MinuteBar>& bars, std::size_t index)
{
    if (index >= bars.size()) return 0;
    const bool continuous = index > 0 &&
        bars[index - 1].tradingDay == bars[index].tradingDay &&
        bars[index].cumVolume >= bars[index - 1].cumVolume;
    return continuous ? bars[index].cumVolume - bars[index - 1].cumVolume
                      : std::max<std::int64_t>(bars[index].cumVolume, 0);
}

std::string CompactSigned(std::int64_t value)
{
    char text[32];
    const double absolute = std::abs(static_cast<double>(value));
    if (absolute >= 1'000'000.0)
        std::snprintf(text, sizeof(text), "%+.1fM", value / 1'000'000.0);
    else if (absolute >= 1'000.0)
        std::snprintf(text, sizeof(text), "%+.1fK", value / 1'000.0);
    else
        std::snprintf(text, sizeof(text), "%+lld", static_cast<long long>(value));
    return value == 0 ? "0" : text;
}

constexpr std::int64_t kMaximumFootprintRows = 60;
constexpr std::int64_t kFootprintPriceGuardTicks = 8;

struct FootprintRenderLevel
{
    std::int64_t firstLevel = 0;
    std::int64_t lastLevel = 0;
    std::int64_t buyVolume = 0;
    std::int64_t sellVolume = 0;
};

std::int64_t NiceFootprintBinSize(std::int64_t minimum)
{
    minimum = std::max<std::int64_t>(minimum, 1);
    std::int64_t magnitude = 1;
    while (magnitude <= minimum / 10)
        magnitude *= 10;
    for (const std::int64_t multiplier : {1LL, 2LL, 5LL, 10LL})
    {
        const std::int64_t candidate = multiplier * magnitude;
        if (candidate >= minimum)
            return candidate;
    }
    return minimum;
}

std::int64_t FloorDivide(std::int64_t value, std::int64_t divisor)
{
    const std::int64_t quotient = value / divisor;
    const std::int64_t remainder = value % divisor;
    return remainder < 0 ? quotient - 1 : quotient;
}
}

MarketPanel::MarketPanel(std::uint64_t id, MarketDataViewService& marketData,
                         MinuteBarService& minuteBars,
                         VolumeProfileService& volumeProfiles,
                         FootprintService& footprints,
                         const std::vector<std::string>& contracts)
    // dataBuffer 和 contracts 都由上层拥有；MarketPanel 仅保存引用，不复制行情数据。
    : BasePanel(id, "行情面板 " + std::to_string(id), "market", 900.0F, 700.0F),
      m_marketData(marketData),
      m_minuteBars(minuteBars),
      m_volumeProfiles(volumeProfiles),
      m_footprints(footprints),
      m_contracts(contracts)
{
}

void MarketPanel::RenderContent()
{
    RenderToolbar();

    if (m_viewMode == ViewMode::OneMinute)
    {
        MinuteBarSnapshot bars;
        if (!m_selectedContract.empty())
        {
            m_minuteBars.requestBars(m_selectedContract, m_barLimit);
            bars = m_minuteBars.getSnapshot(m_selectedContract, m_barLimit);
        }
        ImGui::TextDisabled("%s · K线 %zu/%zu", ViewDataStatusLabel(bars.status),
                            bars.bars.size(), m_barLimit);
        if (!bars.error.empty() && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", bars.error.c_str());
        std::vector<double> timestamps;
        timestamps.reserve(bars.bars.size());
        for (const auto& bar : bars.bars)
            timestamps.push_back(static_cast<double>(bar.barStartMs) / 1000.0);
        UpdateAutoXAxis(timestamps);
        if (m_xAxis.autoScale && timestamps.size() >= 2)
        {
            const double span = timestamps.back() - timestamps.front();
            SmoothPlotAxisRange(m_xAxis, timestamps.front() - span * 0.02,
                                timestamps.back() + span * 0.35);
        }
        const float availableHeight = std::max(ImGui::GetContentRegionAvail().y, 260.0F);
        const float priceHeight = std::max(availableHeight * 0.68F, 150.0F);
        if (m_barViewMode == BarViewMode::Candlestick)
            RenderCandlestickPlot(bars.bars, priceHeight);
        else
            RenderFootprintPlot(bars.bars, priceHeight);
        const float lowerHeight = std::max(availableHeight - priceHeight, 90.0F);
        if (m_barViewMode == BarViewMode::Candlestick)
            RenderBarIndicatorPlot(bars.bars, lowerHeight, m_selectedBarStart);
        else
            RenderFootprintDeltaPlot(bars.bars, lowerHeight, m_selectedBarStart);
        return;
    }

    MarketDataSnapshot snapshot;
    if (!m_selectedContract.empty())
    {
        m_marketData.requestTicks(m_selectedContract, m_tickLimit);
        snapshot = m_marketData.getSnapshot(m_selectedContract, m_tickLimit);
    }
    const std::vector<MarketTick>& ticks = snapshot.ticks;
    const bool hasTicks = !ticks.empty();
    if (!m_selectedContract.empty())
    {
        ImGui::TextDisabled("%s · 实时 %zu · 历史 %zu · %zu/%zu",
                            ViewDataStatusLabel(snapshot.status), snapshot.liveCount,
                            snapshot.historyCount, snapshot.ticks.size(), m_tickLimit);
        if (!snapshot.error.empty() && ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", snapshot.error.c_str());
    }
    std::vector<double> timestamps;
    timestamps.reserve(ticks.size());
    for (const MarketTick& tick : ticks)
    {
        double timestamp = 0.0;
        if (GetTickTimestamp(tick, timestamp))
            timestamps.push_back(timestamp);
    }
    UpdateAutoXAxis(timestamps);

    RenderQuoteTable(hasTicks ? &ticks.back() : nullptr);

    if (m_selectedContract.empty())
        ImGui::TextUnformatted("请选择合约");
    else if (!hasTicks)
        ImGui::TextUnformatted("等待行情数据……");

    // 即时数值和按钮占用固定高度，其余空间按约 65:35 分给上下两个图。
    const float availableHeight = std::max(ImGui::GetContentRegionAvail().y, 260.0F);
    const float indicatorButtonsHeight = ImGui::GetFrameHeightWithSpacing();
    const float plotHeight = std::max(availableHeight - indicatorButtonsHeight, 220.0F);
    const float priceHeight = std::max(plotHeight * 0.65F, 140.0F);
    const float indicatorHeight = std::max(plotHeight - priceHeight, 80.0F);

    RenderMidPricePlot(ticks, priceHeight);
    RenderIndicatorButtons();
    RenderIndicatorPlot(ticks, indicatorHeight);

}

void MarketPanel::RenderToolbar()
{
    // 每个 MarketPanel 保存自己的选择，因此多个面板可以同时观察不同合约。
    const char* preview = m_selectedContract.empty() ? "请选择合约" : m_selectedContract.c_str();
    const std::string comboLabel = "合约##contract_" + std::to_string(Id());
    ImGui::SetNextItemWidth(240.0F);
    if (ImGui::BeginCombo(comboLabel.c_str(), preview))
    {
        for (const std::string& contract : m_contracts)
        {
            const bool selected = m_selectedContract == contract;
            if (ImGui::Selectable(contract.c_str(), selected))
            {
                if (m_crosshairLocked && !m_selectedContract.empty())
                    m_volumeProfiles.setPinned(m_selectedContract,
                                               m_selectedBarStart, false);
                m_selectedContract = contract;
                m_selectedBarStart = 0;
                m_crosshairLocked = false;
                ResetAxisStates();
            }
            if (selected)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    if (RenderSelectedButton("Tick", m_viewMode == ViewMode::Tick))
    {
        m_viewMode = ViewMode::Tick;
        ResetAxisStates();
    }
    ImGui::SameLine();
    if (RenderSelectedButton("1分", m_viewMode == ViewMode::OneMinute))
    {
        m_viewMode = ViewMode::OneMinute;
        ResetAxisStates();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled();
    ImGui::Button("5分");
    ImGui::SameLine();
    ImGui::Button("15分");
    
    ImGui::EndDisabled();

    ImGui::SameLine();
    const std::string limitId = "条数##market_limit_" + std::to_string(Id());
    const std::size_t selectedLimit = m_viewMode == ViewMode::Tick ? m_tickLimit : m_barLimit;
    const std::string limitPreview = std::to_string(selectedLimit);
    ImGui::SetNextItemWidth(100.0F);
    if (ImGui::BeginCombo(limitId.c_str(), limitPreview.c_str()))
    {
        const auto selectLimit = [&](std::size_t limit) {
            const bool selected = limit == selectedLimit;
            if (ImGui::Selectable(std::to_string(limit).c_str(), selected))
            {
                if (m_viewMode == ViewMode::Tick) m_tickLimit = limit;
                else m_barLimit = limit;
                ResetAxisStates();
            }
            if (selected) ImGui::SetItemDefaultFocus();
        };
        if (m_viewMode == ViewMode::Tick)
        {
            for (std::size_t limit : GuiConfig::kTickLimits) selectLimit(limit);
        }
        else
            for (std::size_t limit : GuiConfig::kMinuteBarLimits) selectLimit(limit);
        ImGui::EndCombo();
    }
    if (m_viewMode == ViewMode::OneMinute) {
        ImGui::SameLine();
        if (RenderSelectedButton("K线", m_barViewMode == BarViewMode::Candlestick))
            m_barViewMode = BarViewMode::Candlestick;
        ImGui::SameLine();
        if (RenderSelectedButton("足迹图", m_barViewMode == BarViewMode::Footprint))
            m_barViewMode = BarViewMode::Footprint;
        ImGui::SameLine(); ImGui::TextDisabled("L1估算");
    }
}

void MarketPanel::RenderFootprintPlot(const std::vector<MinuteBar>& bars, float height)
{
    std::vector<double> x, lows, highs;
    std::unordered_map<std::int64_t, std::int64_t> minuteVolumes;
    std::unordered_map<std::int64_t, const MinuteBar*> minuteBarsByStart;
    for (std::size_t i = 0; i < bars.size(); ++i) {
        x.push_back(bars[i].barStartMs / 1000.0);
        lows.push_back(bars[i].low); highs.push_back(bars[i].high);
        minuteVolumes[bars[i].barStartMs] = GetMinuteVolume(bars, i);
        minuteBarsByStart[bars[i].barStartMs] = &bars[i];
    }
    std::vector<double> zero(bars.size());
    UpdatePriceYAxis(x, lows, zero);
    if (!highs.empty()) UpdatePriceYAxis(x, highs, zero);
    const std::string id = "1分钟L1估算足迹##fp_" + std::to_string(Id());
    if (!ImPlot::BeginPlot(id.c_str(), ImVec2(-1, height), ImPlotFlags_NoLegend)) return;
    ImPlot::SetupAxis(ImAxis_X1, nullptr, ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoTickMarks);
    ImPlot::SetupAxis(ImAxis_Y1, "价格");
    ImPlot::SetupAxis(ImAxis_Y2, "价格", ImPlotAxisFlags_AuxDefault);
    ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
    ImPlot::SetupAxisLinks(ImAxis_X1, &m_xAxis.min, &m_xAxis.max);
    ImPlot::SetupAxisLinks(ImAxis_Y1, &m_priceYAxis.min, &m_priceYAxis.max);
    ImPlot::SetupAxisLinks(ImAxis_Y2, &m_priceYAxis.min, &m_priceYAxis.max);
    if (!bars.empty() && m_selectedBarStart == 0) m_selectedBarStart = bars.back().barStartMs;
    const auto limits = ImPlot::GetPlotLimits();
    const auto start = static_cast<std::int64_t>(limits.X.Min * 1000) - 60000;
    const auto end = static_cast<std::int64_t>(limits.X.Max * 1000) + 60000;
    m_footprints.requestBars(m_selectedContract, start, end);
    const auto snapshot = m_footprints.getSnapshot(m_selectedContract, start, end);
    ImDrawList* draw = ImPlot::GetPlotDrawList();
    const ImVec2 mouse = ImGui::GetMousePos();
    for (const auto& bar : snapshot.bars) {
        if (!(bar.priceTick > 0.0) || !std::isfinite(bar.priceTick)) continue;
        const auto volumeFound = minuteVolumes.find(bar.barStartMs);
        const bool hasMinuteVolume = volumeFound != minuteVolumes.end();
        const std::int64_t minuteVolume = hasMinuteVolume ? volumeFound->second : 0;
        const std::string minuteVolumeText = hasMinuteVolume
            ? std::to_string(minuteVolume) : "--";
        const double center = bar.barStartMs / 1000.0 + 30.0;
        const float left = ImPlot::PlotToPixels(center - 27, 0).x;
        const float right = ImPlot::PlotToPixels(center + 27, 0).x;
        const float sellRight = left + (right - left) * 0.35F;
        const float deltaRight = left + (right - left) * 0.65F;

        const auto minuteBarFound = minuteBarsByStart.find(bar.barStartMs);
        const MinuteBar* minuteBar = minuteBarFound == minuteBarsByStart.end()
            ? nullptr : minuteBarFound->second;
        const std::int64_t guardLow = minuteBar
            ? static_cast<std::int64_t>(std::floor(minuteBar->low / bar.priceTick)) -
                  kFootprintPriceGuardTicks
            : std::numeric_limits<std::int64_t>::min();
        const std::int64_t guardHigh = minuteBar
            ? static_cast<std::int64_t>(std::ceil(minuteBar->high / bar.priceTick)) +
                  kFootprintPriceGuardTicks
            : std::numeric_limits<std::int64_t>::max();

        std::int64_t firstOccupied = std::numeric_limits<std::int64_t>::max();
        std::int64_t lastOccupied = std::numeric_limits<std::int64_t>::min();
        std::int64_t clippedVolume = 0;
        const std::size_t levelCount = std::min(bar.buyVolumes.size(), bar.sellVolumes.size());
        for (std::size_t i = 0; i < levelCount; ++i) {
            const std::int64_t buy = bar.buyVolumes[i];
            const std::int64_t sell = bar.sellVolumes[i];
            if (buy == 0 && sell == 0) continue;
            const std::int64_t level = bar.baseLevel + static_cast<std::int64_t>(i);
            if (level < guardLow || level > guardHigh) {
                clippedVolume += buy + sell;
                continue;
            }
            firstOccupied = std::min(firstOccupied, level);
            lastOccupied = std::max(lastOccupied, level);
        }

        std::int64_t binTicks = 1;
        if (firstOccupied <= lastOccupied) {
            const float tickPixels = std::abs(
                ImPlot::PlotToPixels(center, bar.priceTick).y -
                ImPlot::PlotToPixels(center, 0.0).y);
            const float desiredPixels = ImGui::GetFontSize() + 2.0F;
            const std::int64_t pixelBin = tickPixels > 0.01F
                ? static_cast<std::int64_t>(std::ceil(desiredPixels / tickPixels)) : 1;
            const std::int64_t spanBin =
                (lastOccupied - firstOccupied + kMaximumFootprintRows) /
                kMaximumFootprintRows;
            binTicks = NiceFootprintBinSize(std::max(pixelBin, spanBin));
        }

        std::map<std::int64_t, FootprintRenderLevel> grouped;
        for (std::size_t i = 0; i < levelCount; ++i) {
            const std::int64_t buy = bar.buyVolumes[i];
            const std::int64_t sell = bar.sellVolumes[i];
            if (buy == 0 && sell == 0) continue;
            const std::int64_t level = bar.baseLevel + static_cast<std::int64_t>(i);
            if (level < guardLow || level > guardHigh) continue;
            const std::int64_t groupIndex = FloorDivide(level, binTicks);
            auto [it, inserted] = grouped.try_emplace(groupIndex);
            FootprintRenderLevel& renderLevel = it->second;
            if (inserted) {
                renderLevel.firstLevel = groupIndex * binTicks;
                renderLevel.lastLevel = renderLevel.firstLevel + binTicks - 1;
            }
            renderLevel.buyVolume += buy;
            renderLevel.sellVolume += sell;
        }

        std::int64_t maximumSide = 0, poc = 0;
        for (const auto& [groupIndex, level] : grouped) {
            (void)groupIndex;
            maximumSide = std::max({maximumSide, level.buyVolume, level.sellVolume});
            poc = std::max(poc, level.buyVolume + level.sellVolume);
        }
        float topY = ImPlot::GetPlotPos().y + ImPlot::GetPlotSize().y;
        for (const auto& [groupIndex, level] : grouped) {
            (void)groupIndex;
            const double firstPrice = level.firstLevel * bar.priceTick;
            const double lastPrice = level.lastLevel * bar.priceTick;
            const double lowEdge = firstPrice - bar.priceTick * 0.5;
            const double highEdge = lastPrice + bar.priceTick * 0.5;
            const double price = (firstPrice + lastPrice) * 0.5;
            const float y = ImPlot::PlotToPixels(center, price).y;
            const float yA = ImPlot::PlotToPixels(center, lowEdge).y;
            const float yB = ImPlot::PlotToPixels(center, highEdge).y;
            const float halfHeight = std::max(std::abs(yA - yB) * .5F, .5F);
            topY = std::min(topY, y - halfHeight);
            const auto levelDelta = level.buyVolume - level.sellVolume;
            const int sellAlpha = maximumSide ? 35 + 150 * level.sellVolume / maximumSide : 25;
            const int buyAlpha = maximumSide ? 35 + 150 * level.buyVolume / maximumSide : 25;
            const ImU32 deltaColor = levelDelta > 0 ? IM_COL32(225,65,65,90)
                : levelDelta < 0 ? IM_COL32(40,175,95,90) : IM_COL32(110,110,110,65);
            const ImVec2 minimum(left, y - halfHeight), maximum(right, y + halfHeight);
            draw->AddRectFilled(minimum, ImVec2(sellRight, maximum.y), IM_COL32(40,175,95,sellAlpha));
            draw->AddRectFilled(ImVec2(sellRight, minimum.y), ImVec2(deltaRight, maximum.y), deltaColor);
            draw->AddRectFilled(ImVec2(deltaRight, minimum.y), maximum, IM_COL32(225,65,65,buyAlpha));
            if (level.buyVolume + level.sellVolume == poc && poc > 0)
                draw->AddRect(minimum, maximum, IM_COL32(255,190,45,230));
            if (right - left >= 105 && halfHeight * 2 >= ImGui::GetFontSize()) {
                const std::string sellText = std::to_string(level.sellVolume);
                const std::string deltaText = CompactSigned(levelDelta);
                const std::string buyText = std::to_string(level.buyVolume);
                const auto sellSize = ImGui::CalcTextSize(sellText.c_str());
                const auto deltaSize = ImGui::CalcTextSize(deltaText.c_str());
                const auto buySize = ImGui::CalcTextSize(buyText.c_str());
                draw->AddText(ImVec2(sellRight - sellSize.x - 2, y - sellSize.y / 2), IM_COL32_WHITE, sellText.c_str());
                draw->AddText(ImVec2((sellRight + deltaRight - deltaSize.x) / 2, y - deltaSize.y / 2),
                    levelDelta > 0 ? IM_COL32(255,150,150,255) : levelDelta < 0 ? IM_COL32(130,235,160,255) : IM_COL32(210,210,210,255), deltaText.c_str());
                draw->AddText(ImVec2(deltaRight + 2, y - buySize.y / 2), IM_COL32_WHITE, buyText.c_str());
            }
            if (mouse.x >= left && mouse.x <= right && mouse.y >= minimum.y && mouse.y <= maximum.y) {
                ImGui::SetTooltip("L1估算\nPrice %.4f - %.4f (%lld ticks)\n主动卖 %lld  主动买 %lld\nTotal %lld  Delta %lld\n原始分钟量 %s\nUnclassified %lld\nSlack %lld  Expand %d%s",
                    firstPrice, lastPrice, static_cast<long long>(binTicks),
                    static_cast<long long>(level.sellVolume), static_cast<long long>(level.buyVolume),
                    static_cast<long long>(level.sellVolume + level.buyVolume), static_cast<long long>(levelDelta),
                    minuteVolumeText.c_str(), static_cast<long long>(bar.unclassifiedVolume),
                    static_cast<long long>(bar.queueSlackVolume), bar.maximumExpansionTicks,
                    clippedVolume > 0 ? "\n异常范围成交已隐藏" : "");
            }
        }
        if (!hasMinuteVolume) continue;
        const std::string volumeText = "V:" + std::to_string(minuteVolume);
        const auto volumeSize = ImGui::CalcTextSize(volumeText.c_str());
        if (right - left >= volumeSize.x + 4 && !grouped.empty())
            draw->AddText(ImVec2((left + right - volumeSize.x) / 2, topY - volumeSize.y - 2),
                          IM_COL32(235,235,235,255), volumeText.c_str());
        if (clippedVolume > 0 && right - left >= 18.0F && !grouped.empty())
            draw->AddText(ImVec2(right - 12.0F, topY - volumeSize.y - 2),
                          IM_COL32(255,175,70,255), "!");
    }
    HandlePlotAxisInteraction(m_xAxis, m_priceYAxis);
    ImPlot::EndPlot();
}

void MarketPanel::RenderCandlestickPlot(const std::vector<MinuteBar>& bars,
                                        float height)
{
    std::vector<double> x, lows, highs;
    x.reserve(bars.size()); lows.reserve(bars.size()); highs.reserve(bars.size());
    for (const auto& bar : bars) {
        x.push_back(static_cast<double>(bar.barStartMs) / 1000.0);
        lows.push_back(bar.low); highs.push_back(bar.high);
    }
    std::vector<double> zeroSpread(bars.size(), 0.0);
    UpdatePriceYAxis(x, lows, zeroSpread);
    if (!highs.empty()) UpdatePriceYAxis(x, highs, zeroSpread);

    const std::string plotId = "1分钟K线##candles_" + std::to_string(Id());
    if (ImPlot::BeginPlot(plotId.c_str(), ImVec2(-1.0F, height), ImPlotFlags_NoLegend))
    {
        ImPlot::SetupAxis(ImAxis_X1, nullptr,
                          ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoTickMarks);
        ImPlot::SetupAxis(ImAxis_Y1, "价格");
        ImPlot::SetupAxis(ImAxis_Y2, "价格", ImPlotAxisFlags_AuxDefault);
        ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
        ImPlot::SetupAxisLinks(ImAxis_X1, &m_xAxis.min, &m_xAxis.max);
        ImPlot::SetupAxisLinks(ImAxis_Y1, &m_priceYAxis.min, &m_priceYAxis.max);
        ImPlot::SetupAxisLinks(ImAxis_Y2, &m_priceYAxis.min, &m_priceYAxis.max);
        if (!bars.empty() &&
            std::none_of(bars.begin(), bars.end(), [&](const MinuteBar& bar) {
                return bar.barStartMs == m_selectedBarStart;
            }))
            m_selectedBarStart = bars.back().barStartMs;

        if (ImPlot::IsPlotHovered() && !bars.empty())
        {
            const bool selectClick = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                ImGui::IsKeyPressed(ImGuiKey_Escape))
            {
                m_volumeProfiles.setPinned(m_selectedContract, m_selectedBarStart, false);
                m_crosshairLocked = false;
            }
            if (!m_crosshairLocked || selectClick)
            {
                const std::int64_t mouseMs = static_cast<std::int64_t>(
                    ImPlot::GetPlotMousePos().x * 1000.0 - 30'000.0);
                const auto right = std::lower_bound(
                    bars.begin(), bars.end(), mouseMs,
                    [](const MinuteBar& bar, std::int64_t value) {
                        return bar.barStartMs < value;
                    });
                auto nearest = right;
                if (right == bars.end()) nearest = std::prev(bars.end());
                else if (right != bars.begin())
                {
                    const auto left = std::prev(right);
                    if (mouseMs - left->barStartMs < right->barStartMs - mouseMs)
                        nearest = left;
                }
                const std::int64_t previousSelection = m_selectedBarStart;
                m_selectedBarStart = nearest->barStartMs;
                if (m_crosshairLocked && previousSelection != m_selectedBarStart)
                    m_volumeProfiles.setPinned(m_selectedContract,
                                               previousSelection, false);
            }
            if (selectClick)
            {
                m_crosshairLocked = true;
                m_volumeProfiles.setPinned(m_selectedContract, m_selectedBarStart, true);
            }
        }
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape) && m_crosshairLocked)
        {
            m_volumeProfiles.setPinned(m_selectedContract, m_selectedBarStart, false);
            m_crosshairLocked = false;
        }

        ImDrawList* draw = ImPlot::GetPlotDrawList();
        for (const auto& bar : bars)
        {
            const double center = static_cast<double>(bar.barStartMs) / 1000.0 + 30.0;
            const ImU32 color = ImGui::ColorConvertFloat4ToU32(
                bar.close >= bar.open ? ImVec4(0.90F,0.20F,0.20F,1.0F)
                                      : ImVec4(0.20F,0.75F,0.30F,1.0F));
            const ImVec2 wickLow = ImPlot::PlotToPixels(center, bar.low);
            const ImVec2 wickHigh = ImPlot::PlotToPixels(center, bar.high);
            const ImVec2 bodyOpen = ImPlot::PlotToPixels(center - 20.0, bar.open);
            const ImVec2 bodyClose = ImPlot::PlotToPixels(center + 20.0, bar.close);
            draw->AddLine(wickLow, wickHigh, color, 1.0F);
            ImVec2 minimum(std::min(bodyOpen.x, bodyClose.x),
                           std::min(bodyOpen.y, bodyClose.y));
            ImVec2 maximum(std::max(bodyOpen.x, bodyClose.x),
                           std::max(bodyOpen.y, bodyClose.y));
            if (maximum.y - minimum.y < 1.0F) maximum.y = minimum.y + 1.0F;
            draw->AddRectFilled(minimum, maximum, color);
        }

        const auto selected = std::find_if(
            bars.begin(), bars.end(), [&](const MinuteBar& bar) {
                return bar.barStartMs == m_selectedBarStart;
            });
        if (selected != bars.end())
        {
            const double center = static_cast<double>(selected->barStartMs) / 1000.0 + 30.0;
            const ImPlotRect limits = ImPlot::GetPlotLimits();
            const ImVec2 highlightMin = ImPlot::PlotToPixels(center - 30.0, limits.Y.Max);
            const ImVec2 highlightMax = ImPlot::PlotToPixels(center + 30.0, limits.Y.Min);
            draw->AddRectFilled(highlightMin, highlightMax,
                                IM_COL32(255, 220, 80, 24));
            const ImVec2 lineTop = ImPlot::PlotToPixels(center, limits.Y.Max);
            const ImVec2 lineBottom = ImPlot::PlotToPixels(center, limits.Y.Min);
            draw->AddLine(lineTop, lineBottom, IM_COL32(245,245,245,180), 1.0F);

            m_volumeProfiles.requestProfile(m_selectedContract, selected->barStartMs);
            std::vector<std::int64_t> prefetch;
            const std::size_t selectedIndex = static_cast<std::size_t>(selected - bars.begin());
            const std::size_t begin = selectedIndex > 2 ? selectedIndex - 2 : 0;
            const std::size_t end = std::min(bars.size(), selectedIndex + 3);
            for (std::size_t i = begin; i < end; ++i)
                if (i != selectedIndex) prefetch.push_back(bars[i].barStartMs);
            m_volumeProfiles.prefetchProfiles(m_selectedContract, prefetch);
            const auto vpSnapshot = m_volumeProfiles.getProfile(
                m_selectedContract, selected->barStartMs);

            const std::int64_t volume = selectedIndex > 0 &&
                bars[selectedIndex - 1].tradingDay == selected->tradingDay &&
                selected->cumVolume >= bars[selectedIndex - 1].cumVolume
                    ? selected->cumVolume - bars[selectedIndex - 1].cumVolume
                    : std::max<std::int64_t>(selected->cumVolume, 0);
            const double turnover = selectedIndex > 0 &&
                bars[selectedIndex - 1].tradingDay == selected->tradingDay &&
                selected->cumTurnover >= bars[selectedIndex - 1].cumTurnover
                    ? selected->cumTurnover - bars[selectedIndex - 1].cumTurnover
                    : std::max(selected->cumTurnover, 0.0);
            const std::time_t barSeconds = static_cast<std::time_t>(
                selected->barStartMs / 1000);
            std::tm barTime{};
            localtime_r(&barSeconds, &barTime);
            char timeText[32];
            std::strftime(timeText, sizeof(timeText), "%Y-%m-%d %H:%M", &barTime);
            char info[320];
            std::snprintf(info, sizeof(info),
                          "%s  O %.2f  H %.2f  L %.2f  C %.2f\nVol %lld  Turn %.2f  OI %.2f  Ticks %llu  %s",
                          timeText,
                          selected->open, selected->high, selected->low, selected->close,
                          static_cast<long long>(volume), turnover, selected->openInterest,
                          static_cast<unsigned long long>(selected->tickCount),
                          selected->state == MinuteBarState::Confirmed ? "Confirmed" : "Pending");
            const ImVec2 plotPos = ImPlot::GetPlotPos();
            draw->AddText(ImVec2(plotPos.x + 8.0F, plotPos.y + 8.0F),
                          IM_COL32(235,235,235,255), info);

            if (vpSnapshot.profile)
            {
                const VolumeProfile& profile = *vpSnapshot.profile;
                const ImVec2 plotSize = ImPlot::GetPlotSize();
                const float areaLeft = plotPos.x + plotSize.x * 0.75F;
                const float areaRight = plotPos.x + plotSize.x - 5.0F;
                draw->AddRectFilled(ImVec2(areaLeft, plotPos.y),
                                    ImVec2(areaRight, plotPos.y + plotSize.y),
                                    IM_COL32(15,18,24,150));
                std::int64_t maximumVolume = 0;
                for (const auto& level : profile.levels)
                    maximumVolume = std::max(maximumVolume, level.volume);
                const ImVec2 mouse = ImGui::GetMousePos();
                for (const auto& level : profile.levels)
                {
                    const float width = maximumVolume > 0
                        ? (areaRight - areaLeft) * 0.9F *
                              static_cast<float>(level.volume) /
                              static_cast<float>(maximumVolume)
                        : 0.0F;
                    const float centerY = ImPlot::PlotToPixels(center, level.price).y;
                    const float edgeA = ImPlot::PlotToPixels(center,
                        level.price - profile.binSize * 0.5).y;
                    const float edgeB = ImPlot::PlotToPixels(center,
                        level.price + profile.binSize * 0.5).y;
                    const float halfHeight = std::max(std::abs(edgeA - edgeB) * 0.5F, 0.5F);
                    const ImVec2 minimum(areaLeft, centerY - halfHeight);
                    const ImVec2 maximum(areaLeft + width, centerY + halfHeight);
                    const bool poc = level.volume == maximumVolume && maximumVolume > 0;
                    const int alpha = profile.state == MinuteBarState::Confirmed ? 190 : 110;
                    draw->AddRectFilled(minimum, maximum,
                        poc ? IM_COL32(255,180,40,alpha) : IM_COL32(100,155,220,alpha));
                    if (mouse.x >= minimum.x && mouse.x <= maximum.x &&
                        mouse.y >= minimum.y && mouse.y <= maximum.y)
                    {
                        const double percentage = profile.totalVolume > 0
                            ? 100.0 * static_cast<double>(level.volume) /
                                  static_cast<double>(profile.totalVolume) : 0.0;
                        ImGui::SetTooltip("Price %.4f\nVolume %lld (%.2f%%)\nTicks %u",
                                          level.price,
                                          static_cast<long long>(level.volume),
                                          percentage, level.tickCount);
                    }
                }
                if (profile.unclassifiedVolume > 0)
                {
                    char warning[96];
                    std::snprintf(warning, sizeof(warning), "Unclassified Vol: %lld",
                                  static_cast<long long>(profile.unclassifiedVolume));
                    draw->AddText(ImVec2(areaLeft + 4.0F, plotPos.y + 4.0F),
                                  IM_COL32(255,180,80,255), warning);
                }
            }
            else
            {
                const ImVec2 plotSize = ImPlot::GetPlotSize();
                const char* status = vpSnapshot.status == ViewDataStatus::Loading
                    ? "VP Loading..." : "VP unavailable";
                draw->AddText(ImVec2(plotPos.x + plotSize.x * 0.76F,
                                    plotPos.y + 8.0F),
                              IM_COL32(210,170,100,255), status);
            }
        }
        HandlePlotAxisInteraction(m_xAxis, m_priceYAxis);
        ImPlot::EndPlot();
    }
}

void MarketPanel::RenderBarIndicatorPlot(const std::vector<MinuteBar>& bars,
                                         float height,
                                         std::int64_t selectedBarStart)
{
    std::vector<double> x, volume, oi;
    x.reserve(bars.size()); volume.reserve(bars.size()); oi.reserve(bars.size());
    for (std::size_t i = 0; i < bars.size(); ++i) {
        x.push_back(static_cast<double>(bars[i].barStartMs) / 1000.0 + 30.0);
        const bool sameDay = i > 0 && bars[i].tradingDay == bars[i - 1].tradingDay;
        const auto delta = sameDay ? bars[i].cumVolume - bars[i - 1].cumVolume
                                   : bars[i].cumVolume;
        volume.push_back(static_cast<double>(std::max<std::int64_t>(0, delta)));
        oi.push_back(bars[i].openInterest);
    }
    const std::string plotId = "分钟指标##bar_indicator_" + std::to_string(Id());
    if (ImPlot::BeginPlot(plotId.c_str(), ImVec2(-1.0F, height), ImPlotFlags_NoLegend)) {
        ImPlot::SetupAxis(ImAxis_X1, "时间"); ImPlot::SetupAxis(ImAxis_Y1, "Vol / OI");
        ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
        ImPlot::SetupAxisLinks(ImAxis_X1, &m_xAxis.min, &m_xAxis.max);
        if (!x.empty()) {
            ImPlot::SetNextFillStyle(ImVec4(0.55F,0.55F,0.65F,0.7F));
            ImPlot::PlotBars("Vol", x.data(), volume.data(), static_cast<int>(x.size()), 40.0);
            ImPlot::PlotLine("OI", x.data(), oi.data(), static_cast<int>(x.size()));
        }
        if (selectedBarStart > 0) {
            const double center = static_cast<double>(selectedBarStart) / 1000.0 + 30.0;
            const ImPlotRect limits = ImPlot::GetPlotLimits();
            ImPlot::GetPlotDrawList()->AddLine(
                ImPlot::PlotToPixels(center, limits.Y.Max),
                ImPlot::PlotToPixels(center, limits.Y.Min),
                IM_COL32(245,245,245,180), 1.0F);
        }
        ImPlot::EndPlot();
    }
}

void MarketPanel::RenderFootprintDeltaPlot(const std::vector<MinuteBar>& bars,
                                           float height,
                                           std::int64_t selectedBarStart)
{
    const auto start = static_cast<std::int64_t>(m_xAxis.min * 1000.0) - 60000;
    const auto end = static_cast<std::int64_t>(m_xAxis.max * 1000.0) + 60000;
    const auto snapshot = m_footprints.getSnapshot(m_selectedContract, start, end);
    std::unordered_map<std::int64_t, std::int64_t> minuteVolumes;
    for (std::size_t i = 0; i < bars.size(); ++i)
        minuteVolumes[bars[i].barStartMs] = GetMinuteVolume(bars, i);

    std::vector<double> x, positive, negative;
    x.reserve(snapshot.bars.size()); positive.reserve(snapshot.bars.size());
    negative.reserve(snapshot.bars.size());
    double maximumAbsolute = 1.0;
    for (const auto& bar : snapshot.bars) {
        const double center = bar.barStartMs / 1000.0 + 30.0;
        x.push_back(center);
        positive.push_back(bar.delta > 0 ? static_cast<double>(bar.delta) : 0.0);
        negative.push_back(bar.delta < 0 ? static_cast<double>(bar.delta) : 0.0);
        if (center >= m_xAxis.min && center <= m_xAxis.max)
            maximumAbsolute = std::max(maximumAbsolute, std::abs(static_cast<double>(bar.delta)));
    }
    SmoothPlotAxisRange(m_deltaYAxis, -maximumAbsolute * 1.18, maximumAbsolute * 1.18);
    const std::string plotId = "总Delta##footprint_delta_" + std::to_string(Id());
    if (!ImPlot::BeginPlot(plotId.c_str(), ImVec2(-1.0F, height), ImPlotFlags_NoLegend)) return;
    ImPlot::SetupAxis(ImAxis_X1, "时间");
    ImPlot::SetupAxis(ImAxis_Y1, "Delta");
    ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
    ImPlot::SetupAxisLinks(ImAxis_X1, &m_xAxis.min, &m_xAxis.max);
    ImPlot::SetupAxisLinks(ImAxis_Y1, &m_deltaYAxis.min, &m_deltaYAxis.max);
    if (!x.empty()) {
        ImPlot::SetNextFillStyle(ImVec4(0.90F,0.20F,0.20F,0.82F));
        ImPlot::PlotBars("正Delta", x.data(), positive.data(), static_cast<int>(x.size()), 40.0);
        ImPlot::SetNextFillStyle(ImVec4(0.20F,0.75F,0.30F,0.82F));
        ImPlot::PlotBars("负Delta", x.data(), negative.data(), static_cast<int>(x.size()), 40.0);
    }
    const auto limits = ImPlot::GetPlotLimits();
    ImDrawList* draw = ImPlot::GetPlotDrawList();
    draw->AddLine(ImPlot::PlotToPixels(limits.X.Min, 0.0),
                  ImPlot::PlotToPixels(limits.X.Max, 0.0),
                  IM_COL32(210,210,210,180), 1.0F);
    const ImVec2 mouse = ImGui::GetMousePos();
    float lastLabelRight = -std::numeric_limits<float>::infinity();
    for (const auto& bar : snapshot.bars) {
        const double center = bar.barStartMs / 1000.0 + 30.0;
        if (center < limits.X.Min || center > limits.X.Max) continue;
        const ImU32 color = bar.delta > 0 ? IM_COL32(255,120,120,255)
            : bar.delta < 0 ? IM_COL32(110,225,145,255) : IM_COL32(190,190,190,255);
        const std::string label = CompactSigned(bar.delta);
        const ImVec2 labelSize = ImGui::CalcTextSize(label.c_str());
        const ImVec2 endpoint = ImPlot::PlotToPixels(center, static_cast<double>(bar.delta));
        const float labelX = endpoint.x - labelSize.x * 0.5F;
        const float labelY = bar.delta >= 0 ? endpoint.y - labelSize.y - 2.0F
                                            : endpoint.y + 2.0F;
        if (labelX >= lastLabelRight + 2.0F) {
            draw->AddText(ImVec2(labelX, labelY), color, label.c_str());
            lastLabelRight = labelX + labelSize.x;
        }
        if (bar.delta == 0)
            draw->AddRectFilled(ImVec2(endpoint.x - 2.0F, endpoint.y - 2.0F),
                                ImVec2(endpoint.x + 2.0F, endpoint.y + 2.0F), color);
        const float left = ImPlot::PlotToPixels(center - 20.0, 0.0).x;
        const float right = ImPlot::PlotToPixels(center + 20.0, 0.0).x;
        if (ImPlot::IsPlotHovered() && mouse.x >= left && mouse.x <= right) {
            std::int64_t buy = 0, sell = 0;
            for (const auto value : bar.buyVolumes) buy += value;
            for (const auto value : bar.sellVolumes) sell += value;
            const std::time_t seconds = static_cast<std::time_t>(bar.barStartMs / 1000);
            std::tm local{}; localtime_r(&seconds, &local); char timeText[24];
            std::strftime(timeText, sizeof(timeText), "%Y-%m-%d %H:%M", &local);
            const auto minuteVolume = minuteVolumes.find(bar.barStartMs);
            const std::string volumeText = minuteVolume == minuteVolumes.end()
                ? "--" : std::to_string(minuteVolume->second);
            ImGui::SetTooltip("%s\nDelta %lld\n主动买 %lld  主动卖 %lld\n原始分钟量 %s\n%s",
                timeText, static_cast<long long>(bar.delta), static_cast<long long>(buy),
                static_cast<long long>(sell), volumeText.c_str(),
                bar.state == MinuteBarState::Confirmed ? "Confirmed" : "Provisional");
        }
    }
    if (selectedBarStart > 0) {
        const double center = selectedBarStart / 1000.0 + 30.0;
        draw->AddLine(ImPlot::PlotToPixels(center, limits.Y.Max),
                      ImPlot::PlotToPixels(center, limits.Y.Min),
                      IM_COL32(245,245,245,180), 1.0F);
    }
    HandlePlotAxisInteraction(m_xAxis, m_deltaYAxis);
    ImPlot::EndPlot();
}

void MarketPanel::RenderQuoteTable(const MarketTick* tick)
{
    if (tick == nullptr)
        return;

    double midPrice = 0.0;
    double spread = 0.0;
    // 统一复用指标层的盘口校验：买卖价无效或卖价低于买价时显示 --。
    const bool quoteValid = CIndicator::GetMidprice(*tick, midPrice) &&
                            CIndicator::Getspread(*tick, spread);
    const std::string tableId = "##market_values_" + std::to_string(Id());
    if (ImGui::BeginTable(tableId.c_str(), 2,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame))
    {
        const auto renderValue = [quoteValid](const char* label, double value) {
            ImGui::TextDisabled("%s", label);
            if (quoteValid)
                ImGui::Text("%.2f", value);
            else
                ImGui::TextUnformatted("--");
        };
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        renderValue("买一", tick->bidPrice1);
        ImGui::TableSetColumnIndex(1);
        renderValue("卖一", tick->askPrice1);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        renderValue("MidPrice", midPrice);
        ImGui::TableSetColumnIndex(1);
        renderValue("Spread", spread);
        ImGui::EndTable();
    }
}

void MarketPanel::RenderMidPricePlot(
    const std::vector<MarketTick>& ticks, float height)
{
    std::vector<double> x;
    std::vector<double> midPrices;
    std::vector<double> spreads;
    x.reserve(ticks.size());
    midPrices.reserve(ticks.size());
    spreads.reserve(ticks.size());
    for (const MarketTick& tick : ticks)
    {
        double timestamp = 0.0;
        double midPrice = 0.0;
        double spread = 0.0;
        if (GetTickTimestamp(tick, timestamp) &&
            CIndicator::GetMidprice(tick, midPrice) &&
            CIndicator::Getspread(tick, spread) &&
            std::isfinite(midPrice) && std::isfinite(spread))
        {
            x.push_back(timestamp);
            midPrices.push_back(midPrice);
            spreads.push_back(spread);
        }
    }

    UpdatePriceYAxis(x, midPrices, spreads);

    const std::string plotId = "MidPrice##mid_price_" + std::to_string(Id());
    if (ImPlot::BeginPlot(plotId.c_str(), ImVec2(-1.0F, height)))
    {
        ImPlot::SetupAxis(ImAxis_X1, nullptr,
                          ImPlotAxisFlags_NoTickLabels | ImPlotAxisFlags_NoTickMarks);
        ImPlot::SetupAxis(ImAxis_Y1, "MidPrice");
        ImPlot::SetupAxis(ImAxis_Y2, "MidPrice", ImPlotAxisFlags_AuxDefault);
        ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, 0.0,
                                           std::numeric_limits<double>::max());
        ImPlot::SetupAxisLinks(ImAxis_X1, &m_xAxis.min, &m_xAxis.max);
        ImPlot::SetupAxisLinks(ImAxis_Y1, &m_priceYAxis.min, &m_priceYAxis.max);
        ImPlot::SetupAxisLinks(ImAxis_Y2, &m_priceYAxis.min, &m_priceYAxis.max);
        if (!x.empty())
            ImPlot::PlotLine("MidPrice", x.data(), midPrices.data(), static_cast<int>(x.size()));
        HandlePlotAxisInteraction(m_xAxis, m_priceYAxis);
        ImPlot::EndPlot();
    }
}

void MarketPanel::RenderIndicatorButtons()
{
    if (RenderSelectedButton("Vol", m_selectedIndicator == IndicatorType::Volume))
        m_selectedIndicator = IndicatorType::Volume;

    ImGui::SameLine();
    if (RenderSelectedButton("OI", m_selectedIndicator == IndicatorType::OpenInterest))
        m_selectedIndicator = IndicatorType::OpenInterest;

    // 尚未实现的指标仅保留同一行入口：禁用后不会改变 Vol/OI 的选择状态，
    // 也不会错误复用 OpenInterest 的数据和 ImPlot 窗口 ID。
    ImGui::BeginDisabled();
    ImGui::SameLine();
    ImGui::Button("MACD");
    ImGui::SameLine();
    ImGui::Button("MA5");
    ImGui::SameLine();
    ImGui::Button("MA10");
    ImGui::EndDisabled();
}

void MarketPanel::RenderIndicatorPlot(
    const std::vector<MarketTick>& ticks, float height)
{
    std::vector<double> x;
    std::vector<double> values;
    x.reserve(ticks.size());
    values.reserve(ticks.size());
    for (std::size_t i = 0; i < ticks.size(); ++i)
    {
        double timestamp = 0.0;
        if (!GetTickTimestamp(ticks[i], timestamp))
            continue;

        double value = 0.0;
        if (m_selectedIndicator == IndicatorType::OpenInterest)
        {
            value = std::isfinite(ticks[i].openInterest) ? ticks[i].openInterest : 0.0;
        }
        else if (i > 0)
        {
            // Volume 是日内累计值。发生换日或源端回退时，以当前累计值作为新段首值。
            value = ticks[i].volume >= ticks[i - 1].volume
                        ? static_cast<double>(ticks[i].volume - ticks[i - 1].volume)
                        : static_cast<double>(std::max<std::int64_t>(ticks[i].volume, 0));
        }
        x.push_back(timestamp);
        values.push_back(value);
    }

    // Vol 仍按相邻 Tick 的成交量增量着色；OI 使用绝对持仓量折线，
    // 不再根据相邻持仓的增减拆分为多组柱子。
    std::vector<double> redX;
    std::vector<double> redValues;
    std::vector<double> greenX;
    std::vector<double> greenValues;
    std::vector<double> flatX;
    std::vector<double> flatValues;
    if (m_selectedIndicator == IndicatorType::Volume)
    {
        for (std::size_t i = 0; i < values.size(); ++i)
        {
            std::vector<double>* colorX = &flatX;
            std::vector<double>* colorValues = &flatValues;
            if (i > 0 && values[i] > values[i - 1])
            {
                colorX = &redX;
                colorValues = &redValues;
            }
            else if (i > 0 && values[i] < values[i - 1])
            {
                colorX = &greenX;
                colorValues = &greenValues;
            }
            colorX->push_back(x[i]);
            colorValues->push_back(values[i]);
        }
    }

    UpdateIndicatorYAxis(x, values);

    const char* indicatorName =
        m_selectedIndicator == IndicatorType::Volume ? "Vol" : "OI";
    PlotAxisState& indicatorYAxis = m_selectedIndicator == IndicatorType::Volume
                                        ? m_volumeYAxis
                                        : m_openInterestYAxis;
    const std::string plotId = std::string(indicatorName) + "##indicator_" + std::to_string(Id());
    if (ImPlot::BeginPlot(plotId.c_str(), ImVec2(-1.0F, height), ImPlotFlags_NoLegend))
    {
        ImPlot::SetupAxis(ImAxis_X1, "时间");
        ImPlot::SetupAxis(ImAxis_Y1, indicatorName);
        ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, 0.0,
                                           std::numeric_limits<double>::max());
        ImPlot::SetupAxisLinks(ImAxis_X1, &m_xAxis.min, &m_xAxis.max);
        ImPlot::SetupAxisLinks(ImAxis_Y1, &indicatorYAxis.min, &indicatorYAxis.max);
        if (m_selectedIndicator == IndicatorType::OpenInterest)
        {
            if (!x.empty())
                ImPlot::PlotLine("OI", x.data(), values.data(), static_cast<int>(x.size()));
        }
        else
        {
            const double barWidth = GetBarWidth(x);
            if (!redX.empty())
            {
                ImPlot::SetNextFillStyle(ImVec4(0.90F, 0.20F, 0.20F, 1.0F));
                ImPlot::PlotBars("增加", redX.data(), redValues.data(),
                                 static_cast<int>(redX.size()), barWidth);
            }
            if (!greenX.empty())
            {
                ImPlot::SetNextFillStyle(ImVec4(0.20F, 0.75F, 0.30F, 1.0F));
                ImPlot::PlotBars("减少", greenX.data(), greenValues.data(),
                                 static_cast<int>(greenX.size()), barWidth);
            }
            if (!flatX.empty())
            {
                ImPlot::SetNextFillStyle(ImVec4(0.55F, 0.55F, 0.55F, 1.0F));
                ImPlot::PlotBars("持平", flatX.data(), flatValues.data(),
                                 static_cast<int>(flatX.size()), barWidth);
            }
        }
        HandlePlotAxisInteraction(m_xAxis, indicatorYAxis);
        ImPlot::EndPlot();
    }
}

void MarketPanel::UpdateAutoXAxis(const std::vector<double>& timestamps)
{
    if (!m_xAxis.autoScale || timestamps.empty())
        return;

    const auto [minimum, maximum] = std::minmax_element(timestamps.begin(), timestamps.end());
    if (!std::isfinite(*minimum) || !std::isfinite(*maximum))
        return;

    const double span = std::max(*maximum - *minimum, 1.0);
    const double padding = span * 0.02;
    SmoothPlotAxisRange(m_xAxis, std::max(0.0, *minimum - padding), *maximum + padding);
}

void MarketPanel::UpdatePriceYAxis(const std::vector<double>& x,
                                   const std::vector<double>& prices,
                                   const std::vector<double>& spreads)
{
    if (!m_priceYAxis.autoScale || x.size() != prices.size() || x.size() != spreads.size())
        return;

    std::vector<double> visiblePrices;
    std::vector<double> visibleSpreads;
    visiblePrices.reserve(prices.size());
    visibleSpreads.reserve(spreads.size());
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        if (x[i] >= m_xAxis.min && x[i] <= m_xAxis.max &&
            std::isfinite(prices[i]) && std::isfinite(spreads[i]))
        {
            visiblePrices.push_back(prices[i]);
            visibleSpreads.push_back(std::max(spreads[i], 0.0));
        }
    }
    if (visiblePrices.empty())
        return;

    const auto [minimum, maximum] =
        std::minmax_element(visiblePrices.begin(), visiblePrices.end());
    const double center = (*minimum + *maximum) * 0.5;
    const std::size_t middle = visibleSpreads.size() / 2;
    std::nth_element(visibleSpreads.begin(), visibleSpreads.begin() + middle,
                     visibleSpreads.end());
    const double minimumSpan = std::max({visibleSpreads[middle] * 4.0,
                                         std::abs(center) * 0.0001,
                                         1.0e-6});
    const double span = std::max(*maximum - *minimum, minimumSpan);
    SmoothPlotAxisRange(m_priceYAxis, center - span * 0.58, center + span * 0.58);
}

void MarketPanel::UpdateIndicatorYAxis(const std::vector<double>& x,
                                       const std::vector<double>& values)
{
    PlotAxisState& state = m_selectedIndicator == IndicatorType::Volume
                               ? m_volumeYAxis
                               : m_openInterestYAxis;
    if (!state.autoScale || x.size() != values.size())
        return;

    std::vector<double> visible;
    visible.reserve(values.size());
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        if (x[i] >= m_xAxis.min && x[i] <= m_xAxis.max && std::isfinite(values[i]))
            visible.push_back(values[i]);
    }
    if (visible.empty())
        return;

    if (m_selectedIndicator == IndicatorType::Volume)
    {
        for (double& value : visible)
            value = std::max(value, 0.0);
        const std::size_t percentileIndex =
            std::min(visible.size() - 1,
                     static_cast<std::size_t>(std::ceil(visible.size() * 0.99)) - 1);
        std::nth_element(visible.begin(), visible.begin() + percentileIndex, visible.end());
        SmoothPlotAxisRange(state, 0.0, std::max(visible[percentileIndex] * 1.15, 1.0));
        return;
    }

    const auto [minimum, maximum] = std::minmax_element(visible.begin(), visible.end());
    const double center = (*minimum + *maximum) * 0.5;
    const double minimumSpan = std::max(1.0, std::abs(center) * 0.001);
    const double span = std::max(*maximum - *minimum, minimumSpan);
    SmoothPlotAxisRange(state, center - span * 0.55, center + span * 0.55);
}

void MarketPanel::ResetAxisStates()
{
    m_xAxis = {};
    m_priceYAxis = {};
    m_volumeYAxis = {};
    m_openInterestYAxis = {};
    m_deltaYAxis = {};
}
