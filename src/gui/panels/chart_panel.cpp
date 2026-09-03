#include "MarketDataViewService.h"
#include "MarketTick.h"
#include "gui/GuiConfig.h"
#include "gui/panels/ChartPanel.h"
#include "imgui.h"
#include "implot.h"
#include <vector>

ChartPanel::ChartPanel(std::uint64_t id, MarketDataViewService &marketData,
                       const std::vector<std::string> &c)
    : BasePanel(id, "图表面板 " + std::to_string(id), "chart", 900, 600),
      marketData_(marketData), contracts_(c) {}
void ChartPanel::RenderContent() {
  const char *preview = selected_.empty() ? "请选择合约" : selected_.c_str();
  if (ImGui::BeginCombo(("合约##chart_" + std::to_string(Id())).c_str(),
                        preview)) {
    for (const auto &c : contracts_) {
      bool selected = c == selected_;
      if (ImGui::Selectable(c.c_str(), selected))
        selected_ = c;
      if (selected)
        ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  ImGui::SameLine();
  const std::string limitId = "条数##chart_limit_" + std::to_string(Id());
  const std::string limitPreview = std::to_string(tickLimit_);
  ImGui::SetNextItemWidth(100.0F);
  if (ImGui::BeginCombo(limitId.c_str(), limitPreview.c_str())) {
    for (std::size_t limit : GuiConfig::kTickLimits) {
      const bool selected = limit == tickLimit_;
      if (ImGui::Selectable(std::to_string(limit).c_str(), selected))
        tickLimit_ = limit;
      if (selected) ImGui::SetItemDefaultFocus();
    }
    ImGui::EndCombo();
  }
  MarketDataSnapshot snapshot;
  if (!selected_.empty()) {
    marketData_.requestTicks(selected_, tickLimit_);
    snapshot = marketData_.getSnapshot(selected_, tickLimit_);
    ImGui::TextDisabled("%s · 实时 %zu · 历史 %zu · %zu/%zu",
                        ViewDataStatusLabel(snapshot.status), snapshot.liveCount,
                        snapshot.historyCount, snapshot.ticks.size(), tickLimit_);
    if (!snapshot.error.empty() && ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", snapshot.error.c_str());
  }
  const auto &ticks = snapshot.ticks;
  std::vector<double> x, y;
  x.reserve(ticks.size());
  y.reserve(ticks.size());
  for (const auto &t : ticks) {
    const double mid = MidPrice(t);
    if (t.eventTimeMs > 0) {
      x.push_back(static_cast<double>(t.eventTimeMs) / 1000.0);
      y.push_back(mid);
    }
  }
  if (ImPlot::BeginPlot(
          ("MidPrice##chart_plot_" + std::to_string(Id())).c_str(),
          ImVec2(-1, -1))) {
    ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Time);
    if (!x.empty())
      ImPlot::PlotLine("MidPrice", x.data(), y.data(),
                       static_cast<int>(x.size()));
    ImPlot::EndPlot();
  }
}
