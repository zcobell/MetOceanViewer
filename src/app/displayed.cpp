// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/displayed.hpp"

#include <QDateTime>
#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <cassert>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {

namespace {

using view::InputRole;
using view::SeriesInput;

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// A water level is observed, its prediction predicted; anything else is
/// other.
[[nodiscard]] InputRole role_of(const core::TimeSeries& series) {
  const auto* q = std::get_if<core::Quantity>(&series.meta().quantity());
  if (q != nullptr and *q == core::Quantity::water_level) {
    return InputRole::observed;
  }
  if (q != nullptr and *q == core::Quantity::water_level_prediction) {
    return InputRole::predicted;
  }
  return InputRole::other;
}

[[nodiscard]] SeriesInput input(const core::TimeSeries& series) {
  return SeriesInput{.series = series, .role = role_of(series)};
}

[[nodiscard]] std::vector<SeriesInput> inputs_of(
    const fetch::coops::Result& result) {
  return std::visit(
      core::Overloaded{
          [](const core::TimeSeries& s) {
            return std::vector<SeriesInput>{input(s)};
          },
          [](const core::ObsVsPred& pair) {
            return std::vector<SeriesInput>{
                {.series = pair.observed, .role = InputRole::observed},
                {.series = pair.predicted, .role = InputRole::predicted}};
          },
          [](const fetch::coops::PartialPair& partial) {
            const InputRole role =
                partial.missing == fetch::coops::PairHalf::observed
                    ? InputRole::predicted
                    : InputRole::observed;
            return std::vector<SeriesInput>{
                {.series = partial.present, .role = role}};
          },
          [](const fetch::coops::WindSeries& wind) {
            return std::vector<SeriesInput>{input(wind.speed), input(wind.gust),
                                            input(wind.direction)};
          }},
      result);
}

[[nodiscard]] std::vector<SeriesInput> inputs_of(
    const std::variant<core::TimeSeries, core::DailySeries>& value) {
  if (const auto* series = std::get_if<core::TimeSeries>(&value)) {
    return {input(*series)};
  }
  return {};  // a daily series: not offered by the Parameter field (§4.7)
}

[[nodiscard]] std::vector<SeriesInput> inputs_of(
    const io::Part& part, std::optional<view::NdbcColumn> chosen) {
  const auto has = [&part](core::Quantity q) {
    return part.columns().contains(io::ColumnKey{.quantity = q});
  };
  // view::shown_column, without the station.
  const std::optional<core::Quantity> column =
      chosen ? view::quantity_of(*chosen) : core::ndbc::default_column(has);
  if (not column) {
    return {};
  }
  const auto found = part.columns().find(io::ColumnKey{.quantity = *column});
  if (found == part.columns().end()) {
    return {};
  }
  return {{.series = found->second, .role = InputRole::other}};
}

[[nodiscard]] QString value_text(const QLocale& locale, double value,
                                 const std::optional<core::Unit>& unit) {
  QString text = locale.toString(value, 'f', 2);
  if (unit) {
    text += QLatin1Char(' ') + to_qstring(core::symbol(*unit));
  }
  return text;
}

[[nodiscard]] QString time_text(const QLocale& locale, core::Time at,
                                const QTimeZone& zone) {
  const QDateTime when =
      QDateTime::fromMSecsSinceEpoch(at.time_since_epoch().count(), zone);
  return locale.toString(when, QStringLiteral("MMM d, HH:mm"));
}

[[nodiscard]] QString summary_text(const QLocale& locale,
                                   const view::DisplayedSeries& series) {
  if (series.values == 0) {
    return QStringLiteral("No values");
  }
  QString text =
      series.values == 1
          ? QStringLiteral("1 value")
          : QStringLiteral("%1 values")
                .arg(locale.toString(static_cast<qulonglong>(series.values)));
  if (series.interval) {
    text += QStringLiteral(" · %1 interval")
                .arg(to_qstring(view::interval_label(*series.interval)));
  }
  return text;
}

}  // namespace

DisplayInputs display_inputs(const view::DisplayChoice& choice,
                             const view::StationChoice& station) {
  const auto* ndbc = std::get_if<view::NdbcChoice>(&station);
  return DisplayInputs{.choice = choice,
                       .column = ndbc != nullptr ? ndbc->column : std::nullopt};
}

DerivationInputs derivation_inputs(const DisplayInputs& inputs) {
  return DerivationInputs{.units = inputs.choice.units,
                          .column = inputs.column};
}

SeriesPlan series_plan(const Derivation& wanted,
                       const std::optional<DerivedSeries>& held,
                       const std::optional<Derivation>& under_way) {
  if (held and held->of == wanted) {
    return ShareSeries{.series = held->series};
  }
  if (under_way == wanted) {
    return AwaitSeries{};
  }
  return DeriveSeries{};
}

namespace {

[[nodiscard]] std::vector<SeriesInput> inputs_of(
    const RawSeries& raw, std::optional<view::NdbcColumn> column) {
  return std::visit(
      core::Overloaded{[](const fetch::Fetched<providers::CoopsValue>& f) {
                         return inputs_of(f.value.data);
                       },
                       [](const fetch::Fetched<providers::UsgsValue>& f) {
                         return inputs_of(f.value.data);
                       },
                       [column](const fetch::Fetched<providers::NdbcValue>& f) {
                         return inputs_of(f.value.data, column);
                       }},
      raw);
}

[[nodiscard]] std::vector<SeriesInput> inputs_of(const ProjectSeries& project) {
  const core::StationTable& table = *project.layer->table;
  const core::StationIndex station{project.station};
  std::vector<SeriesInput> series;
  series.reserve(table.schema().size());
  for (std::size_t k = 0; k < table.schema().size(); ++k) {
    series.push_back(input(table.series(station, core::ColumnIndex{k})));
  }
  return series;
}

/// The chart of `series`, of which each ChartSeries is a part.
[[nodiscard]] ChartContent chart_of(
    const std::shared_ptr<const view::DisplayedSeries>& series,
    const DisplayFrame& frame) {
  const auto span = view::chart_span(frame.requested, series->series);
  auto made = ChartContent::make(
      {.series = core::to_vector(
           series->series |
           std::views::transform([&](const view::ShownSeries& shown) {
             return ChartSeries{
                 .series = std::shared_ptr<const view::ShownSeries>{series,
                                                                    &shown},
                 .owner = frame.owner,
                 .color = shown.color(),
                 .label = to_qstring(view::series_label(shown)),
                 .starts_visible = shown.visible()};
           })),
       .zone =
           span ? zone_offsets(frame.zone, *span) : view::ZoneOffsets::utc(),
       .requested = frame.requested});
  // zone_offsets covers the span it is given. Were that ever broken, this
  // throws and the display ends Failed (fetch::guarded): better than times
  // in a zone the table only guesses.
  return std::move(made).value();
}

}  // namespace

std::shared_ptr<const view::DisplayedSeries> derive_series(
    const Derivation& of) {
  return std::make_shared<const view::DisplayedSeries>(view::display_series(
      std::visit(
          core::Overloaded{
              [&of](const std::shared_ptr<const RawSeries>& raw) {
                return inputs_of(*raw, of.inputs.column);
              },
              [](const ProjectSeries& project) { return inputs_of(project); }},
          of.source),
      of.inputs.units));
}

Displayed worded(std::shared_ptr<const view::DisplayedSeries> series,
                 const DisplayFrame& frame) {
  assert(series != nullptr);
  const QLocale locale;
  DisplayText text;
  text.tiles.reserve(series->tiles.size());
  for (const view::StatTile& tile : series->tiles) {
    text.tiles.push_back(StatText{
        .label = to_qstring(view::label(tile.kind)),
        .value = value_text(locale, tile.value, tile.unit),
        .when = tile.at ? time_text(locale, *tile.at, frame.zone) : QString{},
        .swatch = int{tile.swatch.index}});
  }
  if (not series->series.empty()) {
    const core::SeriesMeta& meta = series->series.front().series().meta();
    text.title = to_qstring(view::quantity_title(meta));
    text.unit_line = to_qstring(view::unit_line(meta));
  }
  text.summary = summary_text(locale, *series);
  ChartContent chart = chart_of(series, frame);
  return Displayed{std::move(series), std::move(text), std::move(chart)};
}

Displayed derive_display(const Derivation& of, const DisplayFrame& frame) {
  return worded(derive_series(of), frame);
}

}  // namespace mov::app
