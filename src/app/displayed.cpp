// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/displayed.hpp"

#include <QDateTime>
#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

namespace {

using view::SeriesInput;
using view::SeriesRole;

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// A water level is observed, its prediction predicted; anything else is
/// other.
[[nodiscard]] SeriesRole role_of(const core::TimeSeries& series) {
  const auto* q = std::get_if<core::Quantity>(&series.meta().quantity());
  if (q != nullptr and *q == core::Quantity::water_level) {
    return SeriesRole::observed;
  }
  if (q != nullptr and *q == core::Quantity::water_level_prediction) {
    return SeriesRole::predicted;
  }
  return SeriesRole::other;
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
                {.series = pair.observed, .role = SeriesRole::observed},
                {.series = pair.predicted, .role = SeriesRole::predicted}};
          },
          [](const fetch::coops::PartialPair& partial) {
            const SeriesRole role =
                partial.missing == fetch::coops::PairHalf::observed
                    ? SeriesRole::predicted
                    : SeriesRole::observed;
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
  return {};  // a daily series: not offered by the Query tab (§4.7)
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
  return {{.series = found->second, .role = SeriesRole::other}};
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

DisplayInputs display_inputs(const view::QueryState& query) {
  const auto* ndbc = std::get_if<view::NdbcChoice>(&query.request.station);
  return DisplayInputs{.choice = query.display,
                       .column = ndbc != nullptr ? ndbc->column : std::nullopt};
}

SeriesChoice series_choice(const DisplayInputs& inputs) {
  return SeriesChoice{.units = inputs.choice.units, .column = inputs.column};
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

}  // namespace

std::shared_ptr<const view::DisplayedSeries> derive_series(
    const SeriesSource& source, const SeriesChoice& choice) {
  return std::make_shared<const view::DisplayedSeries>(view::display_series(
      std::visit(
          core::Overloaded{
              [&choice](const std::shared_ptr<const RawSeries>& raw) {
                return inputs_of(*raw, choice.column);
              },
              [](const ProjectSeries& project) { return inputs_of(project); }},
          source),
      choice.units));
}

Displayed worded(std::shared_ptr<const view::DisplayedSeries> series,
                 const QTimeZone& zone) {
  Displayed out{.derived = std::move(series),
                .tile_texts = {},
                .title = {},
                .unit_line = {},
                .summary = {}};
  const view::DisplayedSeries& derived = *out.derived;
  const QLocale locale;
  out.tile_texts.reserve(derived.tiles.size());
  for (const view::StatTile& tile : derived.tiles) {
    out.tile_texts.push_back(StatText{
        .label = to_qstring(view::label(tile.kind)),
        .value = value_text(locale, tile.value, tile.unit),
        .when = tile.at ? time_text(locale, *tile.at, zone) : QString{},
        .swatch = int{tile.swatch.index}});
  }
  if (not derived.series.empty()) {
    const core::SeriesMeta& meta = derived.series.front().series().meta();
    out.title = to_qstring(view::quantity_title(meta));
    out.unit_line = to_qstring(view::unit_line(meta));
  }
  out.summary = summary_text(locale, derived);
  return out;
}

Displayed derive_display(const SeriesSource& source,
                         const DisplayInputs& inputs, const QTimeZone& zone) {
  return worded(derive_series(source, series_choice(inputs)), zone);
}

}  // namespace mov::app
