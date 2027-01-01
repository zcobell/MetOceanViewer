// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/all_stations_rows.hpp"

#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <expected>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "mov/app/all_stations_job.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/comparison_reason.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/gauge_comparison.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/skill_row.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/pairing.hpp"

namespace mov::app {

namespace {

/// The reason of Details for a gauge that stands so, without its button: here
/// all gauges are asked again at once.
[[nodiscard]] Reason as_details_say(const GaugeStatus& status,
                                    const StationResult& result,
                                    const RowContext& context) {
  return {.text =
              reason_without_gauge(status, result.pair.run, context.quantity,
                                   context.inputs, context.stations)
                  .text};
}

[[nodiscard]] Reason not_compared(const view::NotCompared& why,
                                  const StationComparison& compared,
                                  const StationResult& result,
                                  const RowContext& context) {
  const view::StationRef& gauge = result.pair.gauge.station;
  return reason_of(why,
                   {.run = result.pair.run,
                    .gauge = gauge,
                    .against = result.pair.gauge.against,
                    .gauge_is_shown = false,
                    .within = result.within},
                   {.run = context.run,
                    .gauge = facts_of(context.stations, gauge).name,
                    .run_datum = compared.run_datum,
                    .gauge_datum = compared.gauge_datum},
                   context.inputs, context.times);
}

/// Why `result` has no numbers; nullopt where it has some, or is not compared
/// yet.
[[nodiscard]] std::optional<Reason> reason_of_station(
    const StationResult& result, const RowContext& context) {
  using Why = std::optional<Reason>;
  const view::StationRef& gauge = result.pair.gauge.station;
  return std::visit(
      core::Overloaded{
          [](ToCompare) { return Why{}; },
          [&](const StationComparison& compared) {
            return compared.numbers
                       ? Why{}
                       : Why{not_compared(compared.numbers.error(), compared,
                                          result, context)};
          },
          [](NoDataThen) {
            return Why{{.text = QStringLiteral("No data in this time.")}};
          },
          [&](NotThatTime) {
            return Why{as_details_say(GaugeOfAnotherTime{.station = gauge},
                                      result, context)};
          },
          [&](const Unanswered& why) {
            return Why{
                as_details_say(GaugeUnanswered{.station = gauge, .why = why},
                               result, context)};
          },
          [](const fetch::Thrown& why) {
            return Why{{.text = comparison_words::no_measures(why)}};
          }},
      result.outcome);
}

[[nodiscard]] std::optional<double> height_of(const core::PeakResult& peak) {
  const auto* const known = std::get_if<core::PeakDifference>(&peak);
  return known != nullptr ? std::optional{known->height()} : std::nullopt;
}

[[nodiscard]] PairRow::Numbers numbers_of(const StationNumbers& numbers) {
  const io::SkillMeasures& measures = numbers.measures;
  return {.measures = {.count = measures.matched_times,
                       .bias = measures.skill.bias,
                       .rmse = measures.skill.rmse,
                       .r_squared = measures.skill.r_squared,
                       .peak = height_of(measures.peak)},
          .texts = numbers.texts,
          .note = numbers.note};
}

/// The button's words. All rows are of one run, which has its name in the
/// title.
[[nodiscard]] QString button_of(const WayOut& way, StationSources stations) {
  return std::holds_alternative<ShiftRun>(way)
             ? QStringLiteral("Shift the run…")
             : button_text(way, stations);
}

}  // namespace

PairRow table_row(const StationResult& result, const RowContext& context) {
  const StationFacts facts =
      facts_of(context.stations, result.pair.gauge.station);
  PairRow row{
      .gauge = facts.name,
      .id = facts.id,
      .token = facts.token,
      .layer_color = facts.layer_color(),
      .distance_m = result.pair.gauge.distance.as(core::LengthUnit::meter),
      .distance =
          comparison_words::distance(QLocale{}, result.pair.gauge.distance)};
  const auto* const compared = std::get_if<StationComparison>(&result.outcome);
  if (compared != nullptr and compared->numbers) {
    row.numbers = numbers_of(*compared->numbers);
  }
  if (auto why = reason_of_station(result, context)) {
    row.reason = std::move(why->text);
    row.way_out_text = button_of(why->way_out, context.stations);
    row.way_out = std::move(why->way_out);
  }
  return row;
}

io::SkillRow file_row(const StationResult& result, const RowContext& context) {
  const auto* const compared = std::get_if<StationComparison>(&result.outcome);
  const auto remark = [&] {
    RowContext in_file = context;
    in_file.times.zone = QTimeZone::utc();
    return reason_of_station(result, in_file)
        .transform([](const Reason& why) { return why.text.toStdString(); })
        .value_or("Not compared yet.");
  };
  return {
      .run = skill_station(facts_of(context.stations, result.pair.run)),
      .run_changes = compared != nullptr ? compared->run_changes : "",
      .gauge =
          skill_station(facts_of(context.stations, result.pair.gauge.station)),
      .gauge_changes = compared != nullptr ? compared->gauge_changes : "",
      .compared_with = skill_reference(result.pair.gauge.against),
      .distance = result.pair.gauge.distance,
      .quantity = context.quantity,
      .datum = compared != nullptr ? compared->gauge_datum : std::nullopt,
      .asked = result.within,
      .at_common_times = false,
      .measures =
          compared != nullptr and compared->numbers
              ? std::expected<io::SkillMeasures, std::string>{compared->numbers
                                                                  ->measures}
              : std::unexpected{remark()}};
}

}  // namespace mov::app
