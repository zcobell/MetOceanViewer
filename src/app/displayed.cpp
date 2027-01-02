// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/displayed.hpp"

#include <QDateTime>
#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <algorithm>
#include <cassert>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/daily_series.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/io/part.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/view/adjusted_table.hpp"
#include "mov/view/chart_span.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_settings.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {

namespace {

using view::InputRole;
using view::SeriesInput;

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

/// The same in a layer used as `use`: nobody measured what a run says.
[[nodiscard]] InputRole role_in(view::LayerRole use, InputRole role) {
  return use == view::LayerRole::model and role != InputRole::predicted
             ? InputRole::model
             : role;
}

[[nodiscard]] SeriesInput input(const core::TimeSeries& series) {
  return SeriesInput{
      .series = series, .role = role_of(series), .surface = std::nullopt};
}

[[nodiscard]] std::vector<SeriesInput> inputs_of(
    const fetch::coops::Result& result) {
  return std::visit(
      core::Overloaded{
          [](const core::TimeSeries& s) {
            return std::vector<SeriesInput>{input(s)};
          },
          [](const core::ObsVsPred& pair) {
            return std::vector<SeriesInput>{{.series = pair.observed,
                                             .role = InputRole::observed,
                                             .surface = std::nullopt},
                                            {.series = pair.predicted,
                                             .role = InputRole::predicted,
                                             .surface = std::nullopt}};
          },
          [](const fetch::coops::PartialPair& partial) {
            const InputRole role =
                partial.missing == fetch::coops::PairHalf::observed
                    ? InputRole::predicted
                    : InputRole::observed;
            return std::vector<SeriesInput>{{.series = partial.present,
                                             .role = role,
                                             .surface = std::nullopt}};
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

/// The column shown of an NDBC file's, given how to look one up (null when the
/// file lacks it); nothing when it lacks the one shown.
template <std::invocable<core::Quantity> Find>
[[nodiscard]] std::vector<SeriesInput> shown_input(
    Find find, std::optional<view::NdbcColumn> chosen) {
  // view::shown_column, without the station.
  const std::optional<core::Quantity> column =
      chosen ? view::quantity_of(*chosen)
             : core::ndbc::default_column(
                   [&find](core::Quantity q) { return find(q) != nullptr; });
  const core::TimeSeries* const series = column ? find(*column) : nullptr;
  if (series == nullptr) {
    return {};
  }
  return {
      {.series = *series, .role = InputRole::other, .surface = std::nullopt}};
}

[[nodiscard]] std::vector<SeriesInput> inputs_of(
    const io::Part& part, std::optional<view::NdbcColumn> chosen) {
  return shown_input(
      [&part](core::Quantity q) -> const core::TimeSeries* {
        const auto found = part.columns().find(io::ColumnKey{.quantity = q});
        return found != part.columns().end() ? &found->second : nullptr;
      },
      chosen);
}

[[nodiscard]] std::vector<SeriesInput> inputs_of(
    const view::SavedAnswer& saved, std::optional<view::NdbcColumn> chosen) {
  const std::vector<SeriesInput>& inputs = saved.parts().inputs;
  if (not std::holds_alternative<view::NdbcChoice>(saved.parts().choice)) {
    return inputs;
  }
  return shown_input(
      [&inputs](core::Quantity q) -> const core::TimeSeries* {
        const auto found = std::ranges::find(
            inputs, io::ColumnKey{.quantity = q},
            [](const SeriesInput& i) { return io::ColumnKey::of(i.series); });
        return found != inputs.end() ? &found->series : nullptr;
      },
      chosen);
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

QString time_text(const QLocale& locale, core::Time at, const QTimeZone& zone,
                  core::Time now) {
  const auto in_zone = [&zone](core::Time t) {
    return QDateTime::fromMSecsSinceEpoch(t.time_since_epoch().count(), zone);
  };
  const QDateTime when = in_zone(at);
  const bool this_year = when.date().year() == in_zone(now).date().year();
  const view::ZoneOffsets clocks = zone_offsets(
      zone, core::TimeRange::make(at, at + core::Time::duration{1}).value());
  if (std::holds_alternative<view::Ambiguous>(
          clocks.instants(clocks.local(at)))) {
    return chart_words::moment(
        locale, at, clocks,
        this_year ? chart_words::Year::left_out : chart_words::Year::named);
  }
  return locale.toString(when, this_year
                                   ? QStringLiteral("MMM d, HH:mm")
                                   : QStringLiteral("MMM d, yyyy, HH:mm"));
}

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

std::optional<SeriesFrom> series_plan(
    Derivation wanted, const std::optional<DerivedSeries>& held,
    const std::optional<Derivation>& under_way) {
  if (held and held->of == wanted) {
    return ShareSeries{.series = held->series};
  }
  if (under_way == wanted) {
    return std::nullopt;
  }
  return wanted;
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

[[nodiscard]] std::vector<SeriesInput> inputs_of(const ProjectSeries& project,
                                                 core::UnitSystem units) {
  const core::StationTable& table = *project.layer->table;
  const core::StationIndex station{project.station};
  const QLocale locale;
  // What pairing and a comparison take too, so a gauge stands beside the series
  // that is drawn. Its computed ones are computed here, for the station shown,
  // and not when the file is read: the layer holds what its file does.
  const view::AdjustedTable stations{project.layer->table, project.settings};
  const view::SeriesNote note{
      .moved =
          layer_words::later(locale, project.settings.later()).toStdString()};
  return core::to_vector(
      stations.series() |
      std::views::transform([&](const view::AdjustedSeries& series) {
        const std::optional<core::ColumnIndex> column = series.column();
        if (not column) {
          core::TimeSeries computed = stations.values(station, series);
          const view::ValueDigits digits = view::file_digits(
              view::digits_of(computed), computed.meta().unit());
          return SeriesInput{.series = std::move(computed),
                             .role = role_in(project.role, InputRole::other),
                             .surface = std::nullopt,
                             .note = note,
                             .origin = series.origin(),
                             .digits = digits};
        }
        const core::SeriesMeta& said = table.schema()[column->value()];
        SeriesInput out = input(stations.values(station, series));
        out.role = role_in(project.role, out.role);
        out.origin = series.origin();
        out.note = layer_words::series_note(locale, said, project.settings,
                                            *column, units);
        // Of the values as read: the sums have the noise of their addition. An
        // adjusted series is in the unit that the file or the user gives it.
        out.digits = view::adjusted_digits(
            view::file_digits(view::digits_of(table.series(station, *column)),
                              out.series.meta().unit()),
            said, project.settings.column(*column));
        return out;
      }));
}

/// The chart of `series`, of which each ChartSeries is a part.
[[nodiscard]] ChartContent chart_of(
    const std::shared_ptr<const view::DisplayedSeries>& series,
    const DisplayContext& context) {
  const std::optional<core::TimeRange> span =
      view::chart_span(context.requested, series->series);
  // Were it ever refused, this throws and the display ends Failed
  // (fetch::guarded): better than times in a zone the table only guesses.
  return content_in_zone(
      core::to_vector(
          series->series |
          std::views::transform([&](const view::ShownSeries& shown) {
            return ChartSeries{
                .series =
                    std::shared_ptr<const view::ShownSeries>{series, &shown},
                .owner = context.owner,
                .color = shown.color(),
                .label = plain_line(view::series_label(shown)),
                .starts_visible = shown.visible()};
          })),
      context.zone, span);
}

}  // namespace

std::vector<SeriesInput> all_inputs(const RawSeries& raw) {
  const auto* const buoy =
      std::get_if<fetch::Fetched<providers::NdbcValue>>(&raw);
  if (buoy == nullptr) {
    return inputs_of(raw, std::nullopt);
  }
  return core::to_vector(
      buoy->value.data.columns() | std::views::values |
      std::views::transform([](const core::TimeSeries& column) {
        return SeriesInput{.series = column,
                           .role = InputRole::other,
                           .surface = std::nullopt};
      }));
}

namespace {

/// Whether `raw` has a series for which `is_it` holds. An answer can be large:
/// its series are looked at where they are, in turn until one has it.
[[nodiscard]] bool any_series(const RawSeries& raw, const auto& is_it) {
  const auto in_coops = core::Overloaded{
      [&](const core::TimeSeries& one) { return is_it(one); },
      [&](const core::ObsVsPred& pair) {
        return is_it(pair.observed) or is_it(pair.predicted);
      },
      [&](const fetch::coops::PartialPair& half) {
        return is_it(half.present);
      },
      [&](const fetch::coops::WindSeries& wind) {
        return is_it(wind.speed) or is_it(wind.direction) or is_it(wind.gust);
      }};
  return std::visit(
      core::Overloaded{[&](const fetch::Fetched<providers::CoopsValue>& coops) {
                         return std::visit(in_coops, coops.value.data);
                       },
                       [&](const fetch::Fetched<providers::UsgsValue>& usgs) {
                         const auto* const series =
                             std::get_if<core::TimeSeries>(&usgs.value.data);
                         return series != nullptr and is_it(*series);
                       },
                       [&](const fetch::Fetched<providers::NdbcValue>& buoy) {
                         return std::ranges::any_of(
                             buoy.value.data.columns() | std::views::values,
                             is_it);
                       }},
      raw);
}

}  // namespace

std::size_t samples_in(const RawSeries& raw) {
  std::size_t samples = 0;
  static_cast<void>(any_series(raw, [&samples](const core::TimeSeries& series) {
    samples += series.samples().size();
    return false;  // on to the next
  }));
  return samples;
}

bool has_value_of(const AnswerSource& answer,
                  const core::QuantityId& quantity) {
  const auto is_it = [&quantity](const core::TimeSeries& series) {
    return series.meta().quantity() == quantity and
           std::ranges::any_of(series.samples(), &core::Sample::is_value);
  };
  return std::visit(
      core::Overloaded{
          [&](const std::shared_ptr<const RawSeries>& raw) {
            return any_series(*raw, is_it);
          },
          [&](const std::shared_ptr<const view::SavedAnswer>& saved) {
            return std::ranges::any_of(saved->parts().inputs, is_it,
                                       &SeriesInput::series);
          }},
      answer);
}

std::shared_ptr<const view::DisplayedSeries> derive_series(
    const Derivation& of) {
  return std::make_shared<const view::DisplayedSeries>(view::display_series(
      std::visit(
          core::Overloaded{
              [&of](const std::shared_ptr<const RawSeries>& raw) {
                return inputs_of(*raw, of.inputs.column);
              },
              [&of](const std::shared_ptr<const view::SavedAnswer>& saved) {
                return inputs_of(*saved, of.inputs.column);
              },
              [&of](const ProjectSeries& project) {
                return inputs_of(project, of.inputs.units);
              }},
          of.source),
      of.inputs.units));
}

QString in_a_line(const StatText& tile) {
  QStringList parts{tile.label, tile.value, tile.when};
  parts.removeAll(QString{});
  return parts.join(QLatin1Char(' '));
}

std::vector<StatText> stat_texts(std::span<const view::StatTile> tiles,
                                 std::span<const view::ShownSeries> series,
                                 const QTimeZone& zone, core::Time now) {
  const QLocale locale;
  return core::to_vector(
      tiles | std::views::transform([&](const view::StatTile& tile) {
        return StatText{.label = to_qstring(view::label(tile.kind)),
                        .value = chart_words::quantity(
                            locale, tile.value, tile.notation, tile.unit),
                        .when = tile.at ? time_text(locale, *tile.at, zone, now)
                                        : QString{},
                        .series = tile.series,
                        .color = series[tile.series].color()};
      }));
}

Displayed worded(std::shared_ptr<const view::DisplayedSeries> series,
                 const DisplayContext& context) {
  assert(series != nullptr);
  const QLocale locale;
  DisplayText text;
  text.tiles =
      stat_texts(series->tiles, series->series, context.zone, context.now);
  if (not series->series.empty()) {
    const core::SeriesMeta& meta = series->series.front().series().meta();
    text.title = to_qstring(view::quantity_title(meta));
    text.unit_line = plain_line(view::unit_line(meta));
  }
  text.summary = summary_text(locale, *series);
  ChartContent chart = chart_of(series, context);
  return Displayed{std::move(series), std::move(text), std::move(chart)};
}

Displayed derive_display(const Derivation& of, const DisplayContext& context) {
  return worded(derive_series(of), context);
}

}  // namespace mov::app
