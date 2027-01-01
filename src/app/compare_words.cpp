// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_words.hpp"

#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <span>
#include <utility>
#include <variant>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/range_field.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/quantity.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app::compare_words {

namespace {

/// "1 station", "5 stations".
[[nodiscard]] QString counted(std::size_t stations) {
  return stations == 1 ? QStringLiteral("1 station")
                       : QStringLiteral("%1 stations").arg(stations);
}

[[nodiscard]] QString sits_out(const view::SitsOut& why) {
  return std::visit(
      core::Overloaded{
          [](view::NoObservations) {
            return QStringLiteral("Sits out: no observations");
          },
          [](view::NoPredictions) {
            return QStringLiteral("Sits out: no predictions");
          },
          [](const view::ResidualUndefined&) {
            return QStringLiteral(
                "Sits out: observations and predictions can't be subtracted");
          }},
      why);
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
          [](const view::SitsOut& why) { return sits_out(why); },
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

/// What `subject`'s line does not say, or why there is none; mostly empty.
[[nodiscard]] QString line_note(const RowSubject& subject,
                                const QTimeZone& zone) {
  if (const auto* const elsewhere = std::get_if<Elsewhere>(&subject.standing)) {
    return QStringLiteral("Its values: %1")
        .arg(days_text(elsewhere->values, zone, Years::named));
  }
  const auto* const drawn = std::get_if<Drawn>(&subject.standing);
  if (drawn != nullptr and view::is_stand_in(subject.measure, *drawn->series)) {
    return QStringLiteral("Predicted only");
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
                                const QTimeZone& zone) {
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
  notes << line_note(subject, zone);
  notes.removeAll(QString{});
  return notes.join(QStringLiteral(" · "));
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
  QStringList parts{subject.source};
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

}  // namespace

QString measure_name(view::Measure measure) {
  switch (measure) {
    case view::Measure::observed:
      return QStringLiteral("Observed");
    case view::Measure::predicted:
      return QStringLiteral("Predicted");
    case view::Measure::residual:
      return QStringLiteral("Residual");
  }
  std::unreachable();  // the switch is total
}

namespace {

/// `measure` where its name alone would not say what it is.
[[nodiscard]] QString measure_in_full(view::Measure measure) {
  switch (measure) {
    case view::Measure::observed:
    case view::Measure::predicted:
      return measure_name(measure);
    case view::Measure::residual:
      return QStringLiteral("Observed minus predicted");
  }
  std::unreachable();  // the switch is total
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
               .note = note_text(subject, zone)};
  const auto* const drawn = std::get_if<Drawn>(&subject.standing);
  if (drawn == nullptr) {
    return text;
  }
  if (const auto peak = view::peak_of(*drawn->series, subject.range)) {
    text.peak =
        chart_words::quantity(locale, peak->value, drawn->series->notation(),
                              drawn->series->series().meta().unit());
    text.peak_time = time_text(locale, peak->time, zone, now);
    text.peak_word = view::is_difference(subject.measure)
                         ? QStringLiteral("largest")
                         : QStringLiteral("peak");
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
  if (not text.note.isEmpty()) {
    parts << text.note;
  }
  parts << (shown ? QStringLiteral("shown") : QStringLiteral("hidden"));
  if (highlighted) {
    parts << QStringLiteral("highlighted");
  }
  return parts.join(QStringLiteral(", "));
}

QString card_title(const ChartContent& chart, view::Measure measure,
                   std::size_t members) {
  if (members == 0) {
    return QStringLiteral("Compare stations");
  }
  const auto& panes = chart.panes(PaneLayout::overlay);
  return panes.size() == 1 ? chart_words::pane_title(chart, panes.front())
                           : measure_name(measure);
}

QString chart_title(const ChartContent& chart, view::Measure measure) {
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
                std::span<const view::AxisGroup> panes, view::Measure measure) {
  const bool difference = view::is_difference(measure);
  QStringList quantities;
  std::ranges::transform(
      panes, std::back_inserter(quantities),
      [&chart, difference](const view::AxisGroup& pane) {
        // A line whose own quantity is a difference is one of water levels,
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
