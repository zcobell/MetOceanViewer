// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/series_display.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"

namespace mov::view {

namespace {

/// `input` shown in `units`, converted when its unit converts, in `color`.
ShownSeries shown(SeriesInput input, core::UnitSystem units,
                  SeriesColor color) {
  auto converted = core::convert(input.series, units);
  return ShownSeries{
      .series = converted ? *std::move(converted) : std::move(input.series),
      .role = input.role,
      .color = color,
      .visible = input.role != SeriesRole::residual};
}

const ShownSeries* find_role(std::span<const ShownSeries> series,
                             SeriesRole role) {
  const auto found = std::ranges::find(series, role, &ShownSeries::role);
  return found == series.end() ? nullptr : &*found;
}

StatTile tile(TileKind kind, const ShownSeries& of, core::Extreme extreme) {
  return StatTile{.kind = kind,
                  .swatch = of.color,
                  .value = extreme.value,
                  .unit = of.series.meta().unit(),
                  .at = extreme.time};
}

/// Peak observed, peak predicted and largest residual, each when its
/// series has a value.
std::vector<StatTile> pair_tiles(const ShownSeries& observed,
                                 const ShownSeries& predicted,
                                 const ShownSeries* residual) {
  std::vector<StatTile> tiles;
  if (const auto stats = core::quick_stats(observed.series).stats) {
    tiles.push_back(tile(TileKind::peak_observed, observed, stats->max));
  }
  if (const auto stats = core::quick_stats(predicted.series).stats) {
    tiles.push_back(tile(TileKind::peak_predicted, predicted, stats->max));
  }
  if (residual != nullptr) {
    if (const auto stats = core::quick_stats(residual->series).stats) {
      const core::Extreme largest =
          std::abs(stats->min.value) > std::abs(stats->max.value) ? stats->min
                                                                  : stats->max;
      tiles.push_back(tile(TileKind::largest_residual, *residual, largest));
    }
  }
  return tiles;
}

/// The series' highest, lowest and mean, when it has a value.
std::vector<StatTile> single_tiles(const ShownSeries& series) {
  const auto stats = core::quick_stats(series.series).stats;
  if (not stats) {
    return {};
  }
  return {tile(TileKind::highest, series, stats->max),
          tile(TileKind::lowest, series, stats->min),
          StatTile{.kind = TileKind::mean,
                   .swatch = series.color,
                   .value = stats->mean,
                   .unit = series.series.meta().unit(),
                   .at = std::nullopt}};
}

/// The median of the steps between successive times.
std::optional<core::Time::duration> median_step(std::span<const core::Time> t) {
  if (t.size() < 2) {
    return std::nullopt;
  }
  std::vector<core::Time::duration> steps(t.size() - 1);
  std::ranges::transform(t.subspan(1), t, steps.begin(), std::minus{});
  const auto middle =
      steps.begin() + static_cast<std::ptrdiff_t>(steps.size() / 2);
  std::ranges::nth_element(steps, middle);
  return *middle;
}

}  // namespace

DisplayedSeries display_series(std::vector<SeriesInput> inputs,
                               core::UnitSystem units) {
  DisplayedSeries out;
  out.series.reserve(inputs.size() + 1);
  std::size_t others = 0;
  for (SeriesInput& input : inputs) {
    const SeriesColor color = series_color(input.role, others);
    others += input.role == SeriesRole::other ? 1 : 0;
    out.series.push_back(shown(std::move(input), units, color));
  }
  if (out.series.empty()) {
    return out;
  }
  const ShownSeries& first = out.series.front();
  out.values = core::quick_stats(first.series).values();
  out.interval = median_step(first.series.times());

  const ShownSeries* const observed =
      find_role(out.series, SeriesRole::observed);
  const ShownSeries* const predicted =
      find_role(out.series, SeriesRole::predicted);
  if (observed == nullptr or predicted == nullptr) {
    out.tiles = single_tiles(first);
    return out;
  }
  auto residual = core::residual(core::ObsVsPred{
      .observed = observed->series, .predicted = predicted->series});
  // Pointers into out.series: taken again after the push_back.
  const std::ptrdiff_t observed_at = observed - out.series.data();
  const std::ptrdiff_t predicted_at = predicted - out.series.data();
  if (residual) {
    out.series.push_back(
        ShownSeries{.series = *std::move(residual),
                    .role = SeriesRole::residual,
                    .color = series_color(SeriesRole::residual, 0),
                    .visible = false});
  }
  out.tiles = pair_tiles(out.series[static_cast<std::size_t>(observed_at)],
                         out.series[static_cast<std::size_t>(predicted_at)],
                         find_role(out.series, SeriesRole::residual));
  return out;
}

std::string series_label(const ShownSeries& shown) {
  switch (shown.role) {
    case SeriesRole::observed:
      return "Observed";
    case SeriesRole::predicted:
      return "Predicted";
    case SeriesRole::residual:
      return "Residual";
    case SeriesRole::other:
      break;
  }
  const core::SeriesMeta& meta = shown.series.meta();
  if (not meta.label().empty()) {
    return std::string{meta.label()};
  }
  return quantity_title(meta);
}

std::string quantity_title(const core::SeriesMeta& meta) {
  if (const auto* q = std::get_if<core::Quantity>(&meta.quantity())) {
    return std::string{core::info(*q).long_name};
  }
  if (not meta.label().empty()) {
    return std::string{meta.label()};
  }
  return "Values";
}

std::string unit_line(const core::SeriesMeta& meta) {
  if (not meta.unit()) {
    return {};
  }
  std::string line{core::symbol(*meta.unit())};
  if (const auto datum = meta.datum()) {
    line += " above ";
    line += core::to_string(*datum);
  }
  return line;
}

std::string interval_label(core::Time::duration step) {
  using namespace std::chrono;
  const auto whole = [step]<class Step>(Step) {
    return step.count() != 0 and step % Step{1} == core::Time::duration::zero();
  };
  if (whole(days{})) {
    return std::format("{}-day", duration_cast<days>(step).count());
  }
  if (whole(hours{})) {
    return std::format("{}-h", duration_cast<hours>(step).count());
  }
  if (whole(minutes{})) {
    return std::format("{}-min", duration_cast<minutes>(step).count());
  }
  return std::format("{:g}-s", duration<double>{step}.count());
}

}  // namespace mov::view
