#ifndef GUI_MARKET_PANEL_H
#define GUI_MARKET_PANEL_H

#include "gui/BasePanel.h"
#include "gui/PlotAxis.h"
#include "MarketTick.h"

#include <string>
#include <vector>

class MarketDataViewService;
class MinuteBarService;
class VolumeProfileService;
class FootprintService;
struct VolumeProfile;
struct MinuteBar;

// 单合约实时行情面板：负责合约选择、最新盘口数值、MidPrice 和 Tick 指标绘制。
// 不拥有 CDataBuffer 和合约列表，只在 GUI 主线程读取它们。
class MarketPanel final : public BasePanel
{
public:
    MarketPanel(std::uint64_t id, MarketDataViewService& marketData,
                MinuteBarService& minuteBars,
                VolumeProfileService& volumeProfiles,
                FootprintService& footprints,
                const std::vector<std::string>& contracts);

private:
    enum class ViewMode { Tick, OneMinute };
    enum class BarViewMode { Candlestick, Footprint };
    enum class IndicatorType
    {
        Volume,
        OpenInterest
    };

    void RenderContent() override;
    void RenderToolbar();
    void RenderQuoteTable(const MarketTick* tick);
    void RenderMidPricePlot(const std::vector<MarketTick>& ticks,
                            float height);
    void RenderIndicatorButtons();
    void RenderIndicatorPlot(const std::vector<MarketTick>& ticks,
                             float height);
    void RenderCandlestickPlot(const std::vector<MinuteBar>& bars, float height);
    void RenderFootprintPlot(const std::vector<MinuteBar>& bars, float height);
    void RenderFootprintDeltaPlot(const std::vector<MinuteBar>& bars, float height,
                                  std::int64_t selectedBarStart);
    void RenderBarIndicatorPlot(const std::vector<MinuteBar>& bars, float height,
                                std::int64_t selectedBarStart);
    void UpdateAutoXAxis(const std::vector<double>& timestamps);
    void UpdatePriceYAxis(const std::vector<double>& x,
                          const std::vector<double>& prices,
                          const std::vector<double>& spreads);
    void UpdateIndicatorYAxis(const std::vector<double>& x,
                              const std::vector<double>& values);
    void ResetAxisStates();

    MarketDataViewService& m_marketData;
    MinuteBarService& m_minuteBars;
    VolumeProfileService& m_volumeProfiles;
    FootprintService& m_footprints;
    const std::vector<std::string>& m_contracts; // 非拥有引用；生命周期由 PanelManager 保证。
    std::string m_selectedContract;             // 每个面板独立保存选择，互不影响。
    IndicatorType m_selectedIndicator = IndicatorType::Volume;
    std::size_t m_tickLimit = 1000;
    std::size_t m_barLimit = 500;
    ViewMode m_viewMode = ViewMode::Tick;
    BarViewMode m_barViewMode = BarViewMode::Candlestick;
    std::int64_t m_selectedBarStart = 0;
    bool m_crosshairLocked = false;
    PlotAxisState m_xAxis;
    PlotAxisState m_priceYAxis;
    PlotAxisState m_volumeYAxis;
    PlotAxisState m_openInterestYAxis;
    PlotAxisState m_deltaYAxis;
};

#endif
