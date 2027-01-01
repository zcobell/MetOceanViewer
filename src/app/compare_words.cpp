// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_words.hpp"

#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app::compare_words {

namespace {

/// "1 station", "5 stations".
[[nodiscard]] QString counted(std::size_t stations) {
  return stations == 1 ? QStringLiteral("1 station")
                       : QStringLiteral("%1 stations").arg(stations);
}

/// Why a member in `standing`, of what `subject` says besides, has no line;
/// empty for a Drawn.
[[nodiscard]] QString state_text(const MemberStanding& standing,
                                 const RowSubject& subject) {
  return std::visit(
      core::Overloaded{
          [](const Waiting&) { return progress_words({}); },
          [](const Fetching& fetching) {
            return progress_words(fetching.progress);
          },
          [](const Displaying&) { return QStringLiteral("Preparing"); },
          [](const Drawn&) { return QString{}; },
          [](const NoValues&) {
            return QStringLiteral("No data in this range");
          },
          [](const Elsewhere&) { return chart_words::no_values_in_range(); },
          [&subject](const view::SitsOut& why) {
            return QStringLiteral("Sits out: %1")
                .arg(reason(why, subject.measure.run));
          },
          [](const Unlisted& unlisted) {
            return unlisted_words(unlisted.station.reason).title;
          },
          [&subject](const NotOffered& refused) {
            return not_offered_words(refused.problem, subject.source).title;
          },
          [&subject](const Failed& failed) {
            return failure_words(failed.failure, subject.source,
                                 subject.published)
                .title;
          },
          [&subject](const Stalled&) {
            return stalled_words(subject.source).title;
          },
          [](const Cancelled&) { return QStringLiteral("Cancelled"); },
          [](const HeldBack& held) { return held_back_words(held).title; }},
      standing);
}

/// Why what the station has cannot be taken from the run; nullptr when that is
/// not what `standing` says.
[[nodiscard]] const view::NotSubtracted* why_not_subtracted(
    const MemberStanding& standing) {
  const auto* const out = std::get_if<view::SitsOut>(&standing);
  return out != nullptr ? std::get_if<view::NotSubtracted>(out) : nullptr;
}

/// What `subject`'s line does not say, or why there is none; mostly empty.
[[nodiscard]] QString line_note(const RowSubject& subject,
                                const QTimeZone& zone, core::Time now) {
  if (const auto* const elsewhere = std::get_if<Elsewhere>(&subject.standing)) {
    return QStringLiteral("Its values: %1")
        .arg(days_text(elsewhere->values, zone, Years::named));
  }
  if (const auto* const not_subtracted = why_not_subtracted(subject.standing)) {
    return comparison_words::not_compared(
        not_subtracted->why,
        {.run = subject.measure.run,
         .gauge = subject.station,
         .run_datum = not_subtracted->run_datum,
         .gauge_datum = not_subtracted->gauge_datum},
        {.zone = zone, .now = now});
  }
  const auto* const drawn = std::get_if<Drawn>(&subject.standing);
  if (drawn != nullptr and
      view::is_stand_in(subject.measure.measure, *drawn->series)) {
    return QStringLiteral("Predicted only");
  }
  if (drawn != nullptr and subject.compared_with != nullptr and
      std::holds_alternative<view::PredictedTide>(*subject.compared_with) and
      std::holds_alternative<view::ModelMinusObserved>(
          subject.measure.measure)) {
    return QStringLiteral("Less the predicted tide");
  }
  const bool answered =
      drawn != nullptr or std::holds_alternative<NoValues>(subject.standing);
  if (answered and subject.cut_at_today) {
    return no_data_after_today();
  }
  if (std::holds_alternative<NoValues>(subject.standing) and
      subject.published == view::Published::once_verified) {
    return not_yet_verified_words();
  }
  return {};
}

/// RowText::note: what was asked in vain first, then what `subject`'s line does
/// not say.
[[nodiscard]] QString note_text(const RowSubject& subject,
                                const QTimeZone& zone, core::Time now) {
  QStringList notes;
  if (subject.not_refreshed) {
    const auto ended =
        std::visit([](const auto& end) { return MemberStanding{end}; },
                   *subject.not_refreshed);
    notes << not_refreshed_words(state_text(ended, subject));
  }
  if (subject.gone) {
    notes
        << QStringLiteral("No longer offers %1").arg(gone_label(*subject.gone));
  }
  notes << line_note(subject, zone, now);
  notes.removeAll(QString{});
  return notes.join(QStringLiteral(" · "));
}

/// Whose the line is: its station's source, or the run.
[[nodiscard]] QString origin_of(const RowSubject& subject) {
  return std::visit(
      core::Overloaded{[&](view::SeriesMeasure) { return subject.source; },
                       [&](view::ModelMeasure) { return subject.measure.run; },
                       [&](view::ModelMinusObserved) {
                         return QStringLiteral("%1 \u2212 %2")
                             .arg(subject.measure.run, subject.source);
                       }},
      subject.measure.measure);
}

/// RowText::parts, of a row whose state is `state`.
[[nodiscard]] QStringList parts_of(const RowSubject& subject,
                                   const QString& state) {
  if (not state.isEmpty()) {
    return state.contains(subject.source) ? QStringList{state}
                                          : QStringList{subject.source, state};
  }
  if (subject.refreshing) {
    // Without the source: beside the peak there is no room for both.
    return {
        state_text(std::visit([](const auto& p) { return MemberStanding{p}; },
                              *subject.refreshing),
                   subject)};
  }
  QStringList parts{origin_of(subject)};
  if (const auto* const drawn = std::get_if<Drawn>(&subject.standing)) {
    if (const auto datum = drawn->series->series().meta().datum()) {
      parts << to_qstring(core::to_string(*datum));
    }
    if (const auto step = drawn->series->plot().step()) {
      parts << to_qstring(view::interval_label(*step));
    }
  }
  return parts;
}

[[nodiscard]] QString own_name(view::SeriesMeasure measure) {
  switch (measure) {
    case view::SeriesMeasure::observed:
      return QStringLiteral("Observed");
    case view::SeriesMeasure::predicted:
      return QStringLiteral("Predicted");
    case view::SeriesMeasure::residual:
      return QStringLiteral("Residual");
  }
  std::unreachable();  // the switch is total
}

}  // namespace

NamedMeasure named(const view::Measure& measure, StationSources stations) {
  const std::optional<view::LayerId> run = view::run_of(measure);
  if (not run) {
    return {.measure = measure, .run = {}};
  }
  const ProjectLayer* const layer = stations.projects.find(*run);
  return layer != nullptr
             ? NamedMeasure{.measure = measure, .run = layer->name}
             : NamedMeasure{.measure = view::SeriesMeasure::observed,
                            .run = {}};
}

QString reason(const view::SitsOut& why, const QString& run) {
  return std::visit(
      core::Overloaded{
          [](view::NoObservations) {
            return QStringLiteral("no observations");
          },
          [](view::OnlyDirection) {
            return QStringLiteral("a direction is not compared with a run");
          },
          [](view::NoPredictions) { return QStringLiteral("no predictions"); },
          [](const view::ResidualUndefined&) {
            return QStringLiteral(
                "observations and predictions can't be subtracted");
          },
          [&run](view::NoStationOfRun) {
            return QStringLiteral("no station of %1 here").arg(run);
          },
          [](const view::NotSubtracted& of) {
            return std::holds_alternative<view::PredictedTide>(of.against)
                       ? QStringLiteral("the predictions can't be subtracted")
                       : QStringLiteral("the observations can't be subtracted");
          }},
      why);
}

QString measure_name(const view::Measure& measure) {
  return std::visit(
      core::Overloaded{
          [](view::SeriesMeasure own) { return own_name(own); },
          [](view::ModelMeasure) { return QStringLiteral("Model"); },
          [](view::ModelMinusObserved) {
            return to_qstring(view::model_minus_observed_label);
          }},
      measure);
}

QString full_name(const NamedMeasure& of) {
  const QString name = measure_name(of.measure);
  return of.run.isEmpty() ? name : QStringLiteral("%1 · %2").arg(name, of.run);
}

view::Menu measure_menu(std::span<const NamedMeasure> measures,
                        const view::Measure& chosen) {
  const auto found =
      std::ranges::find(measures, chosen, &NamedMeasure::measure);
  return {.rows = core::to_vector(
              measures | std::views::transform([](const NamedMeasure& of) {
                const QString group = view::run_of(of.measure)
                                          ? of.run
                                          : QStringLiteral("Stations");
                return view::MenuRow{
                    .label = measure_name(of.measure).toStdString(),
                    .detail = {},
                    .group = group.toStdString()};
              })),
          .chosen = found != measures.end()
                        ? std::optional{static_cast<std::size_t>(
                              std::distance(measures.begin(), found))}
                        : std::nullopt};
}

namespace {

/// Two peaks that are both known, of `series` and of the station `other`.
[[nodiscard]] QString known_against(const QLocale& locale,
                                    const view::PeakAgainst& peak,
                                    const QString& other,
                                    const view::ShownSeries& series) {
  using comparison_words::duration;
  const std::chrono::milliseconds later =
      core::as_finely_as_known(peak.later, peak.step);
  const QString within = QStringLiteral("within %1").arg(duration(peak.step));
  const QString apart = QStringLiteral("%1 %2").arg(
      duration(std::chrono::abs(later)),
      later.count() > 0 ? QStringLiteral("later") : QStringLiteral("earlier"));
  if (not peak.higher) {
    return later.count() == 0 ? QStringLiteral("%1 of %2").arg(within, other)
                              : QStringLiteral("%1 than %2").arg(apart, other);
  }
  const core::SeriesMeta& meta = series.series().meta();
  const auto told = [&, notation = series.notation()](double value) {
    return chart_words::quantity(locale, value, notation, meta.unit());
  };
  const QString size = told(std::abs(*peak.higher));
  const QString height =
      size == told(0.0)  ? (core::peak_is_lowest(meta.quantity())
                                ? QStringLiteral("as low as")
                                : QStringLiteral("as high as"))
      : *peak.higher > 0 ? QStringLiteral("%1 higher than").arg(size)
                         : QStringLiteral("%1 lower than").arg(size);
  return QStringLiteral("%1 %2, %3")
      .arg(height, other, later.count() == 0 ? within : apart);
}

[[nodiscard]] QString missed_words(view::PeakMissed missed,
                                   const QString& other) {
  switch (missed) {
    case view::PeakMissed::by_other:
      return QStringLiteral("%1 has no values at this peak").arg(other);
    case view::PeakMissed::by_one:
      return QStringLiteral("no values at the peak of %1").arg(other);
    case view::PeakMissed::by_both:
      return QStringLiteral(
                 "neither this nor %1 has values at the other's peak")
          .arg(other);
    case view::PeakMissed::beside_gap:
      return QStringLiteral("a gap may hide the peak, here or at %1")
          .arg(other);
  }
  std::unreachable();  // the switch is total
}

}  // namespace

QString against_highlighted(const QLocale& locale,
                            const AgainstHighlighted& against,
                            const view::ShownSeries& series) {
  return std::visit(
      core::Overloaded{[&](const view::PeakAgainst& peak) {
                         return known_against(locale, peak, against.letter,
                                              series);
                       },
                       [&](view::PeakMissed missed) {
                         return missed_words(missed, against.letter);
                       }},
      against.peak);
}

namespace {

/// `of` where its name alone would not say what it is.
[[nodiscard]] QString measure_in_full(const NamedMeasure& of) {
  return std::visit(
      core::Overloaded{[](view::SeriesMeasure own) {
                         return own == view::SeriesMeasure::residual
                                    ? QStringLiteral("Observed minus predicted")
                                    : own_name(own);
                       },
                       [&of](view::ModelMeasure) { return of.run; },
                       [&of](view::ModelMinusObserved) {
                         return QStringLiteral("%1 minus observed").arg(of.run);
                       }},
      of.measure);
}

/// What `series` is told by (view::peak_of).
[[nodiscard]] QString peak_word(const view::ShownSeries& series) {
  return view::is_difference(series.role()) ? QStringLiteral("largest")
         : core::peak_is_lowest(series.series().meta().quantity())
             ? QStringLiteral("lowest")
             : QStringLiteral("peak");
}

}  // namespace

RowText row_text(const RowSubject& subject, const QLocale& locale,
                 const QTimeZone& zone, core::Time now) {
  const QString state = state_text(subject.standing, subject);
  RowText text{.parts = parts_of(subject, state),
               .peak = {},
               .peak_time = {},
               .peak_word = {},
               .state = state,
               .against = {},
               .note = note_text(subject, zone, now)};
  const auto* const drawn = std::get_if<Drawn>(&subject.standing);
  if (drawn == nullptr) {
    return text;
  }
  if (const auto peak = view::peak_of(*drawn->series, subject.range)) {
    text.peak =
        chart_words::quantity(locale, peak->value, drawn->series->notation(),
                              drawn->series->series().meta().unit());
    text.peak_time = time_text(locale, peak->time, zone, now);
    text.peak_word = peak_word(*drawn->series);
  }
  if (subject.against) {
    text.against =
        against_highlighted(locale, *subject.against, *drawn->series);
  }
  return text;
}

QString second_line(const RowText& text) {
  return text.parts.join(QStringLiteral(" · "));
}

QString peak_line(const RowText& text) {
  return text.peak.isEmpty()
             ? QString{}
             : QStringLiteral("%1 %2").arg(text.peak_word, text.peak_time);
}

QString row_sentence(const QString& letter, const QString& name,
                     const RowText& text, bool shown, bool highlighted) {
  QStringList parts{letter, name};
  parts += text.parts;
  if (not text.peak.isEmpty()) {
    parts << QStringLiteral("%1 %2 at %3")
                 .arg(text.peak_word, text.peak, text.peak_time);
  }
  if (not text.against.isEmpty()) {
    parts << text.against;
  }
  if (not text.note.isEmpty()) {
    parts << text.note;
  }
  parts << (shown ? QStringLiteral("shown") : QStringLiteral("hidden"));
  if (highlighted) {
    parts << QStringLiteral("highlighted");
  }
  return parts.join(QStringLiteral(", "));
}

QString card_title(const ChartContent& chart, const NamedMeasure& measure,
                   std::size_t members) {
  if (members == 0) {
    return QStringLiteral("Compare stations");
  }
  const auto& panes = chart.panes(PaneLayout::overlay);
  return panes.size() == 1 ? chart_words::pane_title(chart, panes.front())
                           : full_name(measure);
}

QString chart_title(const ChartContent& chart, const NamedMeasure& measure) {
  const auto& panes = chart.panes(PaneLayout::overlay);
  if (panes.empty()) {
    return {};
  }
  if (panes.size() > 1) {
    return chart_words::pane_title(chart, panes.front());
  }
  // "Residual" is the card's title then, and says nothing twice.
  return measure_in_full(measure);
}

QString heading(const ChartContent& chart,
                std::span<const view::AxisGroup> panes,
                const NamedMeasure& measure) {
  if (std::holds_alternative<view::ModelMinusObserved>(measure.measure)) {
    return measure_in_full(measure);
  }
  const bool difference = view::is_difference(measure.measure);
  QStringList quantities;
  std::ranges::transform(
      panes, std::back_inserter(quantities),
      [&chart, difference](const view::AxisGroup& pane) {
        // A residual whose own quantity is a difference is one of water levels,
        // always (core::residual).
        return difference and pane.key.quantity() ==
                                  core::QuantityId{core::Quantity::difference}
                   ? to_qstring(
                         core::info(core::Quantity::water_level).long_name)
                   : chart_words::pane_title(chart, pane);
      });
  quantities.removeDuplicates();
  const QString of = measure_in_full(measure);
  return quantities.isEmpty() ? of
                              : QStringLiteral("%1 · %2").arg(
                                    quantities.join(QStringLiteral(", ")), of);
}

QString unit_line(const ChartContent& chart) {
  const auto& panes = chart.panes(PaneLayout::overlay);
  if (panes.empty()) {
    return {};
  }
  return plain_line(view::unit_line(
      chart.series()[panes.front().series.front()].series->series().meta()));
}

QString saved(core::Time fetched, const QLocale& locale, const QTimeZone& zone,
              core::Time now) {
  return QStringLiteral("Saved %1").arg(time_text(locale, fetched, zone, now));
}

QString loaded(std::size_t answered, std::size_t members) {
  return QStringLiteral("%1 of %2 loaded").arg(answered).arg(counted(members));
}

QString not_refreshed(std::size_t stations, std::size_t members) {
  return QStringLiteral("%1 of %2 not refreshed")
      .arg(stations)
      .arg(counted(members));
}

QString refreshing(std::size_t stations) {
  return QStringLiteral("Refreshing %1").arg(counted(stations));
}

QString no_chart(bool loading) {
  return loading ? QStringLiteral("Loading the stations' data")
                 : QStringLiteral("None of these stations has a line to draw");
}

QString added(const QString& station, const QString& letter) {
  return QStringLiteral("%1 added to compare as %2").arg(station, letter);
}

QString already_in(const QString& station, const QString& letter) {
  return QStringLiteral("%1 is in compare already, as %2").arg(station, letter);
}

QString taken_out(const QString& station) {
  return QStringLiteral("%1 removed from compare").arg(station);
}

QString all_taken_out(std::size_t stations) {
  return QStringLiteral("%1 removed from compare").arg(counted(stations));
}

QString all_back(std::size_t stations) {
  return QStringLiteral("%1 back in compare").arg(counted(stations));
}

QString undo_name(std::size_t stations) {
  return QStringLiteral("Undo, bring back %1").arg(counted(stations));
}

QString layer_left(const QString& layer, std::size_t members) {
  return members == 1
             ? QStringLiteral("%1 removed: one of its stations left compare")
                   .arg(layer)
             : QStringLiteral("%1 removed: %2 of its stations left compare")
                   .arg(layer)
                   .arg(members);
}

QString full() {
  return QStringLiteral("Compare holds %1 stations")
      .arg(view::CompareSlot::count);
}

}  // namespace mov::app::compare_words
