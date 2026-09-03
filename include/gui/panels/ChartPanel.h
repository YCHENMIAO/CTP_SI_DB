#ifndef GUI_CHART_PANEL_H
#define GUI_CHART_PANEL_H
#include "gui/BasePanel.h"
#include <string>
#include <vector>
class MarketDataViewService;
class ChartPanel final : public BasePanel {
public:
  ChartPanel(std::uint64_t, MarketDataViewService &,
             const std::vector<std::string> &);

private:
  void RenderContent() override;
  MarketDataViewService &marketData_;
  const std::vector<std::string> &contracts_;
  std::string selected_;
  std::size_t tickLimit_ = 1000;
};
#endif
