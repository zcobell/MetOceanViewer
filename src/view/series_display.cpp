// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/series_display.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/min_max_index.hpp"
#include "mov/view/plot_series.hpp"
#include "mov/view/series_origin.hpp"
#include "mov/view/time_steps.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/value_digits.hpp"

namespace mov::view {

namespace {

/// What a conversion from `from` to `to` multiplies by; 1 without one.
[[nodiscard]] double scale_between(const std::optional<core::Unit>& from,
                                   const std::optional<core::Unit>& to) {
  if (not from or not to) {
    return 1.0;
  }
  return core::conversion(*from, *to).value_or(core::Affine{}).scale;
}

/// `input` shown in `units`, converted when its unit converts;
/// `other_index` counts the other series before it. The conversion takes a
/// copy, so that the input is there when it fails: moving it in after asking
/// whether it converts was not measurably faster (bench_view.cpp). The digits
/// are the input's, which a conversion hides.
ShownSeries shown(SeriesInput input, core::UnitSystem units,
                  std::size_t other_index) {
  const SeriesRole role = series_role(input.role);
  const ValueDigits digits =
      input.digits ? *input.digits : digits_of(input.series);
  auto converted = core::convert(input.series, units);
  auto surface = std::move(input.surface);
  if (not converted) {
    return ShownSeries::make(std::move(input.series), role, other_index, digits,
                             input.origin, std::move(input.note))
        .measured_from(std::move(surface));
  }
  const double scale =
      scale_between(input.series.meta().unit(), converted->meta().unit());
  return ShownSeries::make(*std::move(converted), role, other_index,
                           scaled(digits, scale), input.origin,
                           std::move(input.note))
      .measured_from(std::move(surface));
}

/// core::residual, but of two zeros of one station: both are called STND or CD,
/// and the height between them is not known.
std::expected<core::TimeSeries, core::ResidualErrc> residual_of(
    const ShownSeries& observed, const ShownSeries& predicted) {
  const auto on_own_zero = [](const ShownSeries& series) {
    const auto datum = series.series().meta().datum();
    return datum and not core::comparable_across_stations(*datum);
  };
  if (on_own_zero(observed) and on_own_zero(predicted) and
      observed.surface() != predicted.surface()) {
    return std::unexpected{core::ResidualErrc::datums_differ};
  }
  return core::residual(core::ObsVsPred{.observed = observed.series(),
                                        .predicted = predicted.series()});
}

/// Whether a speed among `inputs` is computed from `column`.
[[nodiscard]] bool is_component(std::span<const SeriesInput> inputs,
                                core::ColumnIndex column) {
  return std::ranges::any_of(inputs, [column](const SeriesInput& input) {
    const auto* const from = std::get_if<FromComponents>(&input.origin);
    return from != nullptr and
           not core::is_direction(input.series.meta().quantity()) and
           std::ranges::contains(from->columns, column);
  });
}

/// Where an input is shown: less is earlier, and equal ones keep their order.
struct Place {
  /// It is a component of a speed that is shown too.
  bool component;
  /// Among the inputs: its own, or that of the component it stands for.
  std::size_t at;
  friend constexpr auto operator<=>(const Place&, const Place&) = default;
};

/// By input (display_series).
[[nodiscard]] std::vector<Place> places_of(
    std::span<const SeriesInput> inputs) {
  const auto place_of = [&](std::size_t at) {
    return std::visit(
        core::Overloaded{
            [at](FromProvider) { return Place{.component = false, .at = at}; },
            [&](FromColumn from) {
              return Place{.component = is_component(inputs, from.column),
                           .at = at};
            },
            [&](FromComponents from) {
              const auto first = std::ranges::find(
                  inputs, SeriesOrigin{FromColumn{from.columns.front()}},
                  &SeriesInput::origin);
              return Place{
                  .component = false,
                  .at = is_component(inputs, from.columns.front()) and
                                first != inputs.end()
                            ? static_cast<std::size_t>(first - inputs.begin())
                            : at};
            }},
        inputs[at].origin);
  };
  return core::to_vector(std::views::iota(std::size_t{0}, inputs.size()) |
                         std::views::transform(place_of));
}

const ShownSeries* find_role(std::span<const ShownSeries> series,
                             SeriesRole role) {
  const auto found = std::ranges::find(series, role, &ShownSeries::role);
  return found == series.end() ? nullptr : &*found;
}

/// `of` is the series at `place`.
StatTile tile(TileKind kind, const ShownSeries& of, std::size_t place,
              core::Extreme extreme) {
  return StatTile{.kind = kind,
                  .series = place,
                  .value = extreme.value,
                  .unit = of.series().meta().unit(),
                  .notation = of.notation(),
                  .at = extreme.time};
}

/// Peak observed, peak predicted and largest residual of a pair's `series`,
/// each when its series is there and has a value.
std::vector<StatTile> pair_tiles(std::span<const ShownSeries> series,
                                 const std::optional<core::TimeRange>& within) {
  constexpr std::array kinds{
      std::pair{SeriesRole::observed, TileKind::peak_observed},
      std::pair{SeriesRole::predicted, TileKind::peak_predicted},
      std::pair{SeriesRole::residual, TileKind::largest_residual}};
  return core::filter_map(
      kinds, [series, &within](const auto& of) -> std::optional<StatTile> {
        const auto found =
            std::ranges::find(series, of.first, &ShownSeries::role);
        if (found == series.end()) {
          return std::nullopt;
        }
        const auto place = static_cast<std::size_t>(
            std::ranges::distance(series.begin(), found));
        return peak_of(*found, within)
            .transform([&](const core::Extreme& peak) {
              return tile(of.second, *found, place, peak);
            });
      });
}

/// The highest, lowest and mean of `series`, the first one, when it has a value
/// and is no direction (core::is_direction).
std::vector<StatTile> single_tiles(
    const ShownSeries& series, const std::optional<core::TimeRange>& within) {
  if (core::is_direction(series.series().meta().quantity())) {
    return {};
  }
  const auto stats =
      (within ? core::quick_stats(core::slice(series.series(), *within))
              : core::quick_stats(series.series()))
          .stats;
  if (not stats) {
    return {};
  }
  return {tile(TileKind::highest, series, 0, stats->max),
          tile(TileKind::lowest, series, 0, stats->min),
          StatTile{.kind = TileKind::mean,
                   .series = 0,
                   .value = stats->mean,
                   .unit = series.series().meta().unit(),
                   .notation = series.notation(),
                   .at = std::nullopt}};
}

}  // namespace

ShownSeries ShownSeries::make(core::TimeSeries series, SeriesRole role,
                              std::size_t other_index) {
  const ValueDigits digits = digits_of(series);
  return make(std::move(series), role, other_index, digits);
}

ShownSeries ShownSeries::make(core::TimeSeries series, SeriesRole role,
                              std::size_t other_index, ValueDigits digits,
                              SeriesOrigin origin, SeriesNote note) {
  return ShownSeries{
      std::move(series), role, series_color(role, other_index), digits, origin,
      std::move(note)};
}

LabelNotation ShownSeries::notation() const {
  const std::span<const double> values = plot_.values();
  return notation_of(digits_,
                     plot_.index()
                         .query(core::Window{.lo = 0, .hi = values.size()})
                         .transform([values](const Extrema& e) {
                           return core::ValueRange{.min = values[e.min],
                                                   .max = values[e.max]};
                         }));
}

std::optional<core::Extreme> peak_of(
    const ShownSeries& shown, const std::optional<core::TimeRange>& within) {
  if (core::is_direction(shown.series().meta().quantity())) {
    return std::nullopt;
  }
  const PlotSeries& plot = shown.plot();
  const auto at = [&plot](std::size_t i) {
    return core::Extreme{.value = plot.values()[i], .time = plot.times()[i]};
  };
  // The place of the first value at or after a time.
  const auto place = [&plot](core::Time t) {
    return static_cast<std::size_t>(std::distance(
        plot.times().begin(), std::ranges::lower_bound(plot.times(), t)));
  };
  return plot.index()
      .query({.lo = within ? place(within->begin()) : 0,
              .hi = within ? place(within->end()) : plot.size()})
      .transform([&](Extrema extrema) {
        const core::Extreme low = at(extrema.min);
        const core::Extreme high = at(extrema.max);
        if (is_difference(shown.role())) {
          return std::abs(low.value) > std::abs(high.value) ? low : high;
        }
        return core::peak_is_lowest(shown.series().meta().quantity()) ? low
                                                                      : high;
      });
}

std::vector<StatTile> tiles_of(std::span<const ShownSeries> series,
                               const std::optional<core::TimeRange>& within) {
  const auto has = [series](SeriesRole role) {
    return std::ranges::contains(series, role, &ShownSeries::role);
  };
  if (has(SeriesRole::observed) and has(SeriesRole::predicted)) {
    return pair_tiles(series, within);
  }
  return series.empty() ? std::vector<StatTile>{}
                        : single_tiles(series.front(), within);
}

DisplayedSeries display_series(std::vector<SeriesInput> inputs,
                               core::UnitSystem units) {
  DisplayedSeries out;
  out.series.reserve(inputs.size() + 1);
  const std::vector<Place> places = places_of(inputs);
  std::vector<std::size_t> order =
      core::to_vector(std::views::iota(std::size_t{0}, inputs.size()));
  std::ranges::stable_sort(order, {}, [&](std::size_t k) { return places[k]; });
  std::size_t others = 0;
  for (const std::size_t k : order) {
    const bool takes_a_color = inputs[k].role == InputRole::other or
                               inputs[k].role == InputRole::model;
    ShownSeries series = shown(std::move(inputs[k]), units, others);
    out.series.push_back(places[k].component
                             ? std::move(series).hidden_at_first()
                             : std::move(series));
    others += takes_a_color ? 1 : 0;
  }
  if (out.series.empty()) {
    return out;
  }
  const ShownSeries& first = out.series.front();
  out.values = first.plot().size();
  out.interval = median_step(first.series().times());

  const ShownSeries* const observed =
      find_role(out.series, SeriesRole::observed);
  const ShownSeries* const predicted =
      find_role(out.series, SeriesRole::predicted);
  if (observed == nullptr or predicted == nullptr) {
    out.tiles = tiles_of(out.series, std::nullopt);
    return out;
  }
  auto residual = residual_of(*observed, *predicted);
  if (residual) {
    out.series.push_back(ShownSeries::make(
        *std::move(residual), SeriesRole::residual, 0,
        finer(observed->digits(), predicted->digits()), SeriesOrigin{},
        note_of_difference({.name = "observed", .note = observed->note()},
                           {.name = "predicted", .note = predicted->note()})));
  } else {
    out.residual_error = residual.error();
  }
  out.tiles = tiles_of(out.series, std::nullopt);
  return out;
}

SeriesNote note_of_difference(const NamedNote& of, const NamedNote& less) {
  const auto told = [](const NamedNote& named, std::string SeriesNote::* part) {
    const std::string& text = named.note.*part;
    return text.empty() ? std::string{}
                        : std::format("{} {}", named.name, text);
  };
  const auto both = [&](std::string SeriesNote::* part) {
    std::string text = told(of, part);
    const std::string other = told(less, part);
    if (not text.empty() and not other.empty()) {
      text += ", ";
    }
    return text + other;
  };
  return {.moved = both(&SeriesNote::moved),
          .stated = both(&SeriesNote::stated)};
}

std::string series_label(const ShownSeries& shown) {
  switch (shown.role()) {
    case SeriesRole::observed:
      return "Observed";
    case SeriesRole::predicted:
      return "Predicted";
    case SeriesRole::residual:
      return "Residual";
    case SeriesRole::model_minus_observed:
      return std::string{model_minus_observed_label};
    case SeriesRole::model:
    case SeriesRole::other:
      break;
  }
  const core::SeriesMeta& meta = shown.series().meta();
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
  const std::string_view unit =
      meta.unit() ? core::symbol(*meta.unit()) : std::string_view{};
  if (not meta.datum()) {
    return std::string{unit};
  }
  return std::format("{}{}above {}", unit, unit.empty() ? "" : " ",
                     core::label(*meta.datum()));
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
