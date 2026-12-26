// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/compare_words.hpp"

#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/compare_fetch.hpp"
#include "mov/app/details_words.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/station_fetch.hpp"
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

using chart_words::from_utf8;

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

/// Why `subject` has no line; empty for a Drawn.
[[nodiscard]] QString state_text(const RowSubject& subject) {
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
          [](const Cancelled&) { return QStringLiteral("Cancelled"); }},
      subject.standing);
}

[[nodiscard]] QString note_text(const RowSubject& subject) {
  const auto* const drawn = std::get_if<Drawn>(&subject.standing);
  if (drawn != nullptr and view::is_stand_in(subject.measure, *drawn->series)) {
    return QStringLiteral("Predicted: no observations");
  }
  const bool answered =
      drawn != nullptr or std::holds_alternative<NoValues>(subject.standing);
  if (answered and subject.cut_at_today) {
    return QStringLiteral("No data after today");
  }
  if (std::holds_alternative<NoValues>(subject.standing) and
      subject.published == view::Published::once_verified) {
    return not_yet_verified_words();
  }
  return {};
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

RowText row_text(const RowSubject& subject, const QLocale& locale,
                 const QTimeZone& zone) {
  QStringList detail{subject.source};
  RowText text;
  text.state = state_text(subject);
  text.note = note_text(subject);
  if (const auto* const elsewhere = std::get_if<Elsewhere>(&subject.standing)) {
    text.note = QStringLiteral("Its values: %1")
                    .arg(days_text(elsewhere->values, zone, Years::named));
  }
  if (const auto* const drawn = std::get_if<Drawn>(&subject.standing)) {
    const core::SeriesMeta& meta = drawn->series->series().meta();
    if (const auto datum = meta.datum()) {
      detail << from_utf8(core::to_string(*datum));
    }
    if (const auto step = drawn->series->plot().step()) {
      detail << from_utf8(view::interval_label(*step));
    }
    if (const auto peak = view::peak_of(*drawn->series, subject.range)) {
      text.peak = value_text(locale, peak->value, meta.unit());
      text.peak_time = time_text(locale, peak->time, zone);
    }
  }
  text.detail = detail.join(QStringLiteral(" · "));
  return text;
}

QString row_sentence(const QString& letter, const QString& name,
                     const RowText& text, bool shown, bool highlighted) {
  QStringList parts{letter, name};
  parts += text.detail.split(QStringLiteral(" · "));
  if (not text.peak.isEmpty()) {
    parts << QStringLiteral("peak %1 at %2").arg(text.peak, text.peak_time);
  }
  std::ranges::copy_if(std::array{text.state, text.note},
                       std::back_inserter(parts),
                       [](const QString& said) { return not said.isEmpty(); });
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
  return measure == view::Measure::residual
             ? QStringLiteral("Observed minus predicted")
             : measure_name(measure);
}

QString heading(const ChartContent& chart,
                std::span<const view::AxisGroup> panes, view::Measure measure) {
  const bool residual = measure == view::Measure::residual;
  QStringList quantities;
  std::ranges::transform(
      panes, std::back_inserter(quantities),
      [&chart, residual](const view::AxisGroup& pane) {
        // A residual's own quantity is a difference: of water levels, always
        // (core::residual).
        return residual ? from_utf8(
                              core::info(core::Quantity::water_level).long_name)
                        : chart_words::pane_title(chart, pane);
      });
  quantities.removeDuplicates();
  const QString of = residual ? QStringLiteral("Observed minus predicted")
                              : measure_name(measure);
  return quantities.isEmpty() ? of
                              : QStringLiteral("%1 · %2").arg(
                                    quantities.join(QStringLiteral(", ")), of);
}

QString unit_line(const ChartContent& chart) {
  const auto& panes = chart.panes(PaneLayout::overlay);
  if (panes.empty()) {
    return {};
  }
  return from_utf8(view::unit_line(
      chart.series()[panes.front().series.front()].series->series().meta()));
}

QString loaded(std::size_t answered, std::size_t members) {
  return QStringLiteral("%1 of %2 %3 loaded")
      .arg(answered)
      .arg(members)
      .arg(members == 1 ? QStringLiteral("station")
                        : QStringLiteral("stations"));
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

QString arrived(const QString& station) {
  return QStringLiteral("%1 loaded").arg(station);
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
