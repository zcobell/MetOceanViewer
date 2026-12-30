// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "chart_content.hpp"

#include <QString>
#include <QTimeZone>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/station.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "scenario.hpp"

namespace mov::bench {
namespace {

using core::provider::Coops;

[[nodiscard]] app::ChartSeries chart_series(const Scenario& scenario,
                                            std::size_t index) {
  const bool gauge = scenario.content == Content::gauge;
  auto series =
      std::make_shared<const view::ShownSeries>(make_series(scenario, index));
  // The ids and the slots of `scenarios` are all good ones.
  const view::StationRef owner = view::CatalogRef<Coops>{
      .id = core::StationId<Coops>::make(
                std::format("872984{}", gauge ? 0 : index))
                .value()};
  const app::ChartColor color =
      gauge ? app::ChartColor{series->color()}
            : app::ChartColor{view::CompareSlot::make(index).value()};
  QString label = gauge ? QString::fromStdString(view::series_label(*series))
                        : QStringLiteral("Station %1").arg(index + 1);
  return {.series = std::move(series),
          .owner = owner,
          .color = color,
          .label = std::move(label),
          .starts_visible = true,
          .line = scenario.line};
}

}  // namespace

app::ChartContent make_content(const Scenario& scenario,
                               const QTimeZone& zone) {
  std::vector<app::ChartSeries> series =
      core::to_vector(std::views::iota(std::size_t{0}, scenario.series) |
                      std::views::transform([&scenario](std::size_t k) {
                        return chart_series(scenario, k);
                      }));
  const auto span = view::chart_span(
      std::nullopt, series | std::views::transform(
                                 [](const app::ChartSeries& s) -> const auto& {
                                   return *s.series;
                                 }));
  if (not span) {
    return {};  // no scenario is without samples
  }
  // The zone's table covers the span it is made for.
  return app::ChartContent::make({.series = std::move(series),
                                  .zone = app::zone_offsets(zone, *span),
                                  .span = span})
      .value();
}

}  // namespace mov::bench
