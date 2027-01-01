// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/comparison_reason.hpp"

#include <QLocale>
#include <QString>
#include <algorithm>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/comparison_words.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/observed_choice.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

namespace {

/// "the water level", "the predicted tide".
[[nodiscard]] QString name_of(const view::ComparedWith& what) {
  return std::visit(
      core::Overloaded{
          [](view::PredictedTide) {
            return QStringLiteral("the predicted tide");
          },
          [](const core::QuantityId& quantity) {
            const auto* const known = std::get_if<core::Quantity>(&quantity);
            return known != nullptr
                       ? QStringLiteral("the %1").arg(
                             to_qstring(core::info(*known).long_name).toLower())
                       : QStringLiteral("what the run has");
          }},
      what);
}

/// `datum` as CO-OPS names it, where the gauge at `at` can be asked for that.
[[nodiscard]] std::optional<core::coops::Datum> served_at(
    const view::PairingInputs& inputs, const RunAtGauge& at,
    std::optional<core::VerticalDatum> datum) {
  if (not datum or not view::RunDatum::of(*datum)) {
    return std::nullopt;
  }
  const auto named = core::coops::from_vertical(*datum);
  if (not named) {
    return std::nullopt;
  }
  const auto choice =
      view::observed_choice(inputs, at.gauge, at.against, at.within, named);
  const auto* const coops =
      choice ? std::get_if<view::CoopsChoice>(&choice->first) : nullptr;
  return coops != nullptr and coops->datum().datum == *named ? named
                                                             : std::nullopt;
}

[[nodiscard]] bool is_catalog_station(const view::StationRef& station) {
  return not std::holds_alternative<view::ProjectStationRef>(station);
}

/// The gauge's datum is none of the run's: it is shown on the run's, or the run
/// is moved.
[[nodiscard]] Reason of_datums(QString words, const RunAtGauge& at,
                               const comparison_words::Who& who,
                               const view::PairingInputs& inputs) {
  if (const auto datum = served_at(inputs, at, who.run_datum)) {
    return {.text = std::move(words), .way_out = ShowOnDatum{*datum}};
  }
  return {.text = is_catalog_station(at.gauge) and who.run_datum
                      ? QStringLiteral("%1 has no %2.")
                            .arg(who.gauge,
                                 to_qstring(core::to_string(*who.run_datum)))
                      : std::move(words),
          .way_out = ShiftRun{at.run.layer}};
}

[[nodiscard]] Reason of_refusal(core::ComparisonErrc why, QString words,
                                const RunAtGauge& at,
                                const comparison_words::Who& who,
                                const view::PairingInputs& inputs) {
  const auto* const own = std::get_if<view::ProjectStationRef>(&at.gauge);
  switch (why) {
    case core::ComparisonErrc::modeled_unit_unknown:
    case core::ComparisonErrc::modeled_datum_unknown:
      return {.text = std::move(words), .way_out = StateUnits{at.run.layer}};
    case core::ComparisonErrc::observed_unit_unknown:
    case core::ComparisonErrc::observed_datum_unknown:
      return {.text = std::move(words),
              .way_out =
                  own != nullptr ? WayOut{StateUnits{own->layer}} : WayOut{}};
    case core::ComparisonErrc::datums_differ:
      return of_datums(std::move(words), at, who, inputs);
    case core::ComparisonErrc::observed_station_zero: {
      const auto datum = served_at(inputs, at, who.run_datum);
      return {.text = std::move(words),
              .way_out = datum ? WayOut{ShowOnDatum{*datum}} : WayOut{}};
    }
    case core::ComparisonErrc::modeled_station_zero:
    case core::ComparisonErrc::quantities_differ:
    case core::ComparisonErrc::direction:
    case core::ComparisonErrc::units_incompatible:
    case core::ComparisonErrc::requested_unit_incompatible:
      return {.text = std::move(words)};
  }
  std::unreachable();  // the switch is total
}

/// None within the tolerance, and the nearest one farther away.
[[nodiscard]] Reason no_gauge_near(const view::PairingInputs& inputs,
                                   const view::ProjectStationRef& run,
                                   const core::QuantityId& quantity,
                                   StationSources stations) {
  const QLocale locale;
  const QString none =
      QStringLiteral("No gauge within %1.")
          .arg(comparison_words::distance(locale, inputs.tolerance));
  const auto nearest = view::nearest_beyond(inputs, run, quantity);
  if (not nearest) {
    return {.text = none};
  }
  const QString name = facts_of(stations, nearest->station).name;
  const QString far = comparison_words::distance(locale, nearest->distance);
  return std::visit(
      core::Overloaded{
          [&](view::PairedBy) {
            return Reason{
                .text = QStringLiteral("%1 The nearest is %2, %3 away.")
                            .arg(none, name, far),
                .way_out = PairNearest{nearest->station}};
          },
          [&](const view::NotThen& then) {
            return Reason{
                .text =
                    QStringLiteral("%1 The nearest, %2, %3 away, has data "
                                   "%4 only.")
                        .arg(none, name, far,
                             comparison_words::days_listed(locale, then.days))};
          }},
      nearest->as);
}

}  // namespace

QString button_text(const WayOut& way, StationSources stations) {
  return std::visit(
      core::Overloaded{
          [](std::monostate) { return QString{}; },
          [](const PairNearest&) { return QStringLiteral("Pair with it"); },
          [](StateUnits) { return QStringLiteral("State it…"); },
          [&stations](ShiftRun shift) {
            const ProjectLayer* const layer =
                stations.projects.find(shift.layer);
            return layer != nullptr
                       ? QStringLiteral("Shift %1…").arg(layer->name)
                       : QString{};
          },
          [](ShowOnDatum on) {
            return QStringLiteral("Show the gauge on %1")
                .arg(to_qstring(
                    core::to_string(core::coops::to_vertical(on.datum))));
          },
          [](const ShowCompared& show) {
            return QStringLiteral("Show %1").arg(name_of(show.what));
          },
          [](const ShowTime&) { return QStringLiteral("Show that time"); },
          [](TryAgain) { return QStringLiteral("Try again"); },
          [](LoadGauge) { return QStringLiteral("Load"); }},
      way);
}

Reason reason_without_gauge(const GaugeStatus& status,
                            const view::ProjectStationRef& run,
                            const core::QuantityId& quantity,
                            const view::PairingInputs& inputs,
                            StationSources stations) {
  const auto name = [&stations](const view::StationRef& gauge) {
    return facts_of(stations, gauge).name;
  };
  return std::visit(
      core::Overloaded{
          [](const NothingToCompare&) {
            return Reason{.text = QStringLiteral(
                              "This station is compared with no gauge.")};
          },
          [](const GaugeShown&) { return Reason{}; },
          [](const GaugeInMemory&) { return Reason{}; },
          [](const ListsAwaited&) {
            return Reason{.text = waiting_for_lists_words()};
          },
          [&](const NoGaugeNear&) {
            return no_gauge_near(inputs, run, quantity, stations);
          },
          [](const ChosenGaugeGone& gone) {
            return Reason{.text = pair_gone_words(gone.why)};
          },
          [&](const GaugeAwaited& gauge) {
            return Reason{.text = fetching_gauge_words(
                              name(gauge.station),
                              facts_of(stations, gauge.station).label)};
          },
          [&](const GaugeWithoutData& gauge) {
            return Reason{.text = gauge_without_words(name(gauge.station))};
          },
          [&](const GaugeUnanswered& gauge) {
            const StationFacts facts = facts_of(stations, gauge.station);
            return Reason{
                .text = gauge_failed_words(
                    facts.name, unanswered_words(gauge.why, facts.label,
                                                 view::Published::at_once)
                                    .title),
                .way_out = std::holds_alternative<HeldBack>(gauge.why)
                               ? WayOut{LoadGauge{}}
                               : WayOut{TryAgain{}}};
          },
          [&](const GaugeOfAnotherTime& gauge) {
            return Reason{.text =
                              gauge_of_another_time_words(name(gauge.station))};
          },
          [&](const GaugeNotDrawn& gauge) {
            return Reason{.text = gauge_not_drawn_words(name(gauge.station))};
          }},
      status);
}

std::optional<Reason> other_quantity(const view::PairingInputs& inputs,
                                     const view::StationRef& gauge,
                                     const QString& shown) {
  const std::vector<core::QuantityId> beside =
      view::quantities_beside(inputs, gauge);
  if (not is_catalog_station(gauge) or beside.empty()) {
    return std::nullopt;
  }
  const std::vector<view::RunBeside> runs =
      view::shown_runs_beside(inputs, gauge, beside.front());
  const view::ComparedWith what =
      runs.empty() ? view::ComparedWith{beside.front()} : runs.front().against;
  return Reason{
      .text = QStringLiteral("The runs here have no %1.").arg(shown.toLower()),
      .way_out = ShowCompared{what}};
}

Reason reason_of(const view::NotCompared& why, const RunAtGauge& at,
                 const comparison_words::Who& who,
                 const view::PairingInputs& inputs,
                 const comparison_words::Times& times) {
  QString words = comparison_words::not_compared(why, who, times);
  if (const auto* const refusal = std::get_if<core::ComparisonErrc>(&why)) {
    return of_refusal(*refusal, std::move(words), at, who, inputs);
  }
  // Data of a file are all there are.
  const bool another_time =
      std::holds_alternative<view::RunAtOtherTime>(why) and
      at.gauge_is_shown and is_catalog_station(at.gauge);
  const std::optional<core::TimeRange> its_time =
      another_time ? view::run_times(inputs, at.run) : std::nullopt;
  return {.text = std::move(words),
          .way_out = its_time ? WayOut{ShowTime{*its_time}} : WayOut{}};
}

}  // namespace mov::app
