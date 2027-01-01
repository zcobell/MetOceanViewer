// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/all_stations_rows.hpp"

#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>

#include "mov/app/all_stations_job.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/comparison_reason.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/gauge_work.hpp"
#include "mov/app/skill_row.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/skill_csv.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/coops_menus.hpp"

namespace mov::app {

namespace {

/// The gauge's name stands beside the reason.
[[nodiscard]] QString this_gauge() { return QStringLiteral("this gauge"); }

/// `text`, where it can begin with this_gauge, as a sentence.
[[nodiscard]] QString as_sentence(QString text) {
  return text.startsWith(this_gauge()) ? u'T' + text.mid(1) : std::move(text);
}

/// Why the two that were compared have no numbers: as Details says it.
[[nodiscard]] Reason not_compared(const view::NotCompared& why,
                                  const StationComparison& compared,
                                  const StationPair& pair,
                                  const core::TimeRange& within,
                                  const RowContext& context) {
  RunAtGauge at{.run = pair.run,
                .gauge = pair.gauge.station,
                .against = {},
                .gauge_is_shown = false,
                .within = within};
  // Not above: there GCC 14 takes it, optimized, for one that is destroyed
  // before it is made.
  at.against = pair.gauge.against;
  const comparison_words::Who who{.run = context.run,
                                  .gauge = this_gauge(),
                                  .run_datum = compared.run_datum,
                                  .gauge_datum = compared.gauge_datum};
  Reason reason = reason_of(why, at, who, context.inputs, context.times);
  reason.text = as_sentence(std::move(reason.text));
  return reason;
}

[[nodiscard]] std::optional<double> height_of(const core::PeakResult& peak) {
  const auto* const known = std::get_if<core::PeakDifference>(&peak);
  return known != nullptr ? std::optional{known->height()} : std::nullopt;
}

/// What is to say of the peak; empty for nothing.
[[nodiscard]] QString note_of(const StationNumbers& numbers,
                              const RowContext& context) {
  const io::SkillMeasures& measures = numbers.measures;
  const comparison_words::PeakOf peak{.run = context.run,
                                      .peak = measures.peak,
                                      .unit = measures.skill.unit};
  return comparison_words::note(QLocale{}, std::span{&peak, 1},
                                numbers.notation,
                                core::peak_is_lowest(context.quantity),
                                context.times);
}

[[nodiscard]] PairRow::Numbers numbers_of(const StationNumbers& numbers,
                                          const RowContext& context) {
  const io::SkillMeasures& measures = numbers.measures;
  return {.measures = {.count = measures.matched_times,
                       .bias = measures.skill.bias,
                       .rmse = measures.skill.rmse,
                       .r_squared = measures.skill.r_squared,
                       .peak = height_of(measures.peak)},
          .texts = numbers.texts,
          .note = note_of(numbers, context)};
}

/// The button's words. All rows are of one run, which has its name in the
/// title.
[[nodiscard]] QString button_of(const WayOut& way, StationSources stations) {
  return std::holds_alternative<ShiftRun>(way)
             ? QStringLiteral("Shift the run…")
             : button_text(way, stations);
}

using State = decltype(PairRow::state);

[[nodiscard]] State state_of(const StationPair& pair,
                             const StationResult& result,
                             const RowContext& context) {
  const auto why = [](const QString& text) {
    return State{PairRow::Why{.reason = text}};
  };
  return std::visit(
      core::Overloaded{
          [](ToCompare) { return State{PairRow::Waiting{}}; },
          [&](const StationComparisons& in_both) {
            const StationComparison& compared = in_both.in(context.units);
            if (compared.numbers) {
              return State{numbers_of(*compared.numbers, context)};
            }
            Reason reason = not_compared(compared.numbers.error(), compared,
                                         pair, result.within, context);
            return State{PairRow::Why{
                .reason = std::move(reason.text),
                .way_out_text = button_of(reason.way_out, context.stations),
                .way_out = std::move(reason.way_out)}};
          },
          [&](NothingModeled) {
            return why(QStringLiteral("The run has nothing in this time."));
          },
          [&](NotThatTime) {
            return why(
                QStringLiteral("This gauge has data of other times only."));
          },
          [&](GaugeHasNone) {
            return why(QStringLiteral("This gauge has no data in this time."));
          },
          [&](LayerGone) {
            return why(QStringLiteral("Its file is no longer open."));
          },
          [&](const Unanswered& unanswered) {
            const QString network =
                facts_of(context.stations, pair.gauge.station).label;
            return why(unanswered_words(unanswered, network,
                                        view::Published::at_once)
                           .title);
          },
          [&](fetch::Thrown thrown) {
            return why(comparison_words::no_measures(thrown));
          }},
      result.outcome);
}

}  // namespace

PairRow table_row(const StationPair& pair, const StationResult& result,
                  const RowContext& context) {
  const StationFacts facts = facts_of(context.stations, pair.gauge.station);
  return {.gauge = facts.name,
          .id = facts.id,
          .token = facts.token,
          .layer_color = facts.layer_color(),
          .distance_m = pair.gauge.distance.as(core::LengthUnit::meter),
          .distance = comparison_words::distance(QLocale{}, pair.gauge.distance),
          .state = state_of(pair, result, context)};
}

io::SkillRow file_row(const StationPair& pair, const StationResult& result,
                      const RowContext& context) {
  const auto* const in_both = std::get_if<StationComparisons>(&result.outcome);
  const StationComparison* const compared =
      in_both != nullptr ? &in_both->in(context.units) : nullptr;
  const auto remark = [&] {
    RowContext in_file = context;
    in_file.times.zone = QTimeZone::utc();
    const State state = state_of(pair, result, in_file);
    const auto* const why = std::get_if<PairRow::Why>(&state);
    return (why != nullptr ? why->reason : waiting_words()).toStdString();
  };
  return {
      .run = skill_station(facts_of(context.stations, pair.run)),
      .run_changes = compared != nullptr ? compared->run_changes : "",
      .gauge = skill_station(facts_of(context.stations, pair.gauge.station)),
      .gauge_changes = compared != nullptr ? compared->gauge_changes : "",
      .compared_with = skill_reference(pair.gauge.against),
      .distance = pair.gauge.distance,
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
