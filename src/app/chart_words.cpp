// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_words.hpp"

#include <QChar>
#include <QDate>
#include <QLatin1StringView>
#include <QList>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTime>
#include <QtCore/QtTypes>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/plain_line.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/units.hpp"
#include "mov/view/axis_key.hpp"
#include "mov/view/chart_facts.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/tick_space.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/value_digits.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app::chart_words {
namespace {

/// What clocks in the zone read, as Qt's date and time.
struct WallClock {
  QDate date;
  QTime time;
};

[[nodiscard]] WallClock wall_clock(core::Time at,
                                   const view::ZoneOffsets& zone) {
  const view::LocalTime local = zone.local(at);
  const auto day = std::chrono::floor<std::chrono::days>(local);
  return {.date = QDate{1970, 1, 1}.addDays(day.time_since_epoch().count()),
          .time = QTime::fromMSecsSinceStartOfDay(
              static_cast<int>((local - day).count()))};
}

[[nodiscard]] QString name_of(const view::ClockSetting& clock) {
  return clock.abbreviation.empty()
             ? QString::fromStdString(offset_name(clock.offset))
             : QString::fromStdString(clock.abbreviation);
}

/// What every offset_name begins with.
constexpr QLatin1StringView utc{"UTC"};

/// How the zone's clocks are set at `at`, for a time read by itself.
[[nodiscard]] QString clock_name(core::Time at, const view::ZoneOffsets& zone) {
  const view::ClockSetting& clock = zone.clock_at(at);
  return zone.names_tell_apart(zone.local(at))
             ? QString::fromStdString(clock.abbreviation)
             : QString::fromStdString(offset_name(clock.offset));
}

/// Offsets as one name, which must be short: "UTC+11/+10", with minutes in all
/// when one has them.
[[nodiscard]] QString offsets_together(
    const QList<view::ClockSetting>& clocks) {
  static constexpr std::chrono::hours hour{1};
  const bool whole_hours =
      std::ranges::all_of(clocks, [](const view::ClockSetting& clock) {
        return clock.offset % hour == std::chrono::seconds::zero();
      });
  QStringList numbers = to_list(
      clocks | std::views::transform([&](const auto& clock) {
        const QString number =
            clock.offset == std::chrono::seconds::zero()
                ? QStringLiteral("+00:00")
                : QString::fromStdString(offset_name(clock.offset))
                      .sliced(utc.size());
        return whole_hours ? number.first(number.indexOf(u':')) : number;
      }));
  numbers.removeDuplicates();
  return utc + numbers.join(u'/');
}

[[nodiscard]] QString hours_minutes(const QLocale& locale, QTime time) {
  return locale.toString(time, QStringLiteral("HH:mm"));
}

/// "14:00", and "01:00 CDT" for one that occurs twice.
[[nodiscard]] QString time_of_day(const QLocale& locale, core::Time at,
                                  const view::ZoneOffsets& zone) {
  QString text = hours_minutes(locale, wall_clock(at, zone).time);
  if (std::holds_alternative<view::Ambiguous>(zone.instants(zone.local(at)))) {
    text += QLatin1Char(' ') + clock_name(at, zone);
  }
  return text;
}

/// How the times that occur twice in `span` are told apart, a sample of each:
/// "01:59 CDT", "01:00 CST". Empty when none does.
[[nodiscard]] QStringList repeated_times(const QLocale& locale,
                                         core::TimeRange span,
                                         const view::ZoneOffsets& zone) {
  QStringList out;
  for (const view::Transition& change : zone.transitions()) {
    const core::Time before = change.at - core::Time::duration{1};
    const core::Time::duration set_back =
        zone.clock_at(before).offset - change.clock.offset;
    // A time is read twice as long before the change as after it.
    if (set_back <= core::Time::duration::zero() or
        change.at - set_back > span.end() or
        change.at + set_back <= span.begin()) {
      continue;
    }
    out << time_of_day(locale, before, zone)
        << time_of_day(locale, change.at, zone);
  }
  out.removeDuplicates();
  return out;
}

[[nodiscard]] QString date_text(const QLocale& locale, QDate date, Year year) {
  return locale.toString(date, year == Year::named
                                   ? QStringLiteral("MMM d, yyyy")
                                   : QStringLiteral("MMM d"));
}

[[nodiscard]] Year year_unless_same(QDate a, QDate b) {
  return a.year() == b.year() ? Year::left_out : Year::named;
}

/// Whether, to the minute, `at` is when its day begins: midnight, or the
/// first time after it where clocks skip it.
[[nodiscard]] bool begins_day(core::Time at, const view::ZoneOffsets& zone) {
  const auto day = std::chrono::floor<std::chrono::days>(zone.local(at));
  const std::optional<core::Time> first = zone.first_instant(day);
  return first and at - *first < std::chrono::minutes{1};
}

[[nodiscard]] QString shown_text(
    const QLocale& locale, const ChartSeries& s,
    const std::optional<core::ValueRange>& values) {
  if (not values) {
    return QStringLiteral("%1 has no value here.").arg(name(s));
  }
  const view::LabelNotation notation = view::notation_over(*values);
  const std::optional<core::Unit> unit = s.series->series().meta().unit();
  return QStringLiteral("%1 from %2 to %3.")
      .arg(name(s), quantity(locale, values->min, notation, unit),
           with_datum(s, quantity(locale, values->max, notation, unit)));
}

[[nodiscard]] view::FactInputs fact_inputs(const ChartContent& content,
                                           const std::vector<bool>& visible,
                                           core::TimeRange window) {
  assert(visible.size() == content.series().size());
  const auto drawn = [window](const auto& series) -> view::SeriesDrawn {
    const auto& [shown, is_visible] = series;
    if (not is_visible) {
      return view::Hidden{};
    }
    return view::Shown{.values =
                           view::visible_range(shown.series->plot(), window)};
  };
  return {.series = core::to_vector(std::views::zip(content.series(), visible) |
                                    std::views::transform(drawn)),
          .window = window,
          .panes =
              core::to_vector(content.panes(PaneLayout::overlay) |
                              std::views::transform(&view::AxisGroup::series))};
}

}  // namespace

QString number(const QLocale& locale, double value,
               view::LabelNotation notation) {
  return std::visit(
      core::Overloaded{
          [&](view::FixedNotation f) {
            const QString text = locale.toString(value, 'f', f.decimals);
            const QString zero = locale.toString(0.0, 'f', f.decimals);
            // A value that rounds to zero loses its minus sign.
            return value < 0.0 and
                           locale.toString(-value, 'f', f.decimals) == zero
                       ? zero
                       : text;
          },
          [&](view::ScientificNotation s) {
            return locale.toString(value, 'e', s.significant - 1);
          }},
      notation);
}

QString quantity(const QLocale& locale, double value,
                 view::LabelNotation notation,
                 const std::optional<core::Unit>& unit) {
  QString text = number(locale, value, notation);
  if (unit) {
    text += QLatin1Char(' ') + plain_line(core::symbol(*unit));
  }
  return text;
}

QString name(const ChartSeries& series) {
  const QString label = full_label(series);
  return series.color.has_letter()
             ? QStringLiteral("%1 %2").arg(series.color.letter(), label)
             : label;
}

QString with_datum(const ChartSeries& series, const QString& value) {
  const auto datum = series.series->series().meta().datum();
  return datum and series.color.has_letter()
             ? QStringLiteral("%1 %2").arg(value,
                                           to_qstring(core::to_string(*datum)))
             : value;
}

QString tick(const QLocale& locale, const view::TimeTick& tick,
             const view::ZoneOffsets& zone) {
  const QDate date = wall_clock(tick.at, zone).date;
  switch (tick.label) {
    case view::TickLabel::time:
      return time_of_day(locale, tick.at, zone);
    case view::TickLabel::day:
      return locale.toString(date, QStringLiteral("MMM d"));
    case view::TickLabel::month:
      return locale.toString(date, QStringLiteral("MMM yyyy"));
    case view::TickLabel::year:
      break;
  }
  return locale.toString(date, QStringLiteral("yyyy"));
}

TimeLabelSamples widest_ticks(const QLocale& locale,
                              const std::optional<core::TimeRange>& span,
                              const view::ZoneOffsets& zone) {
  TimeLabelSamples out;
  for (int month = 1; month <= 12; ++month) {
    const QDate day{2000, month, 28};
    out.days << locale.toString(day, QStringLiteral("MMM d"));
    out.months << locale.toString(day, QStringLiteral("MMM yyyy"));
  }
  if (span) {
    out.times = repeated_times(locale, *span, zone);
  }
  if (out.times.isEmpty()) {
    out.times << hours_minutes(locale, QTime{0, 0});
  }
  return out;
}

QString moment(const QLocale& locale, core::Time at,
               const view::ZoneOffsets& zone, Year year) {
  const WallClock clock = wall_clock(at, zone);
  return QStringLiteral("%1, %2 %3")
      .arg(date_text(locale, clock.date, year),
           hours_minutes(locale, clock.time), clock_name(at, zone));
}

QString window(const QLocale& locale, core::TimeRange window,
               const view::ZoneOffsets& zone) {
  const QDate first = wall_clock(window.begin(), zone).date;
  const QDate end = wall_clock(window.end(), zone).date;
  if (first < end and begins_day(window.begin(), zone) and
      begins_day(window.end(), zone)) {
    const QDate last = end.addDays(-1);
    const Year year = year_unless_same(first, last);
    return first == last ? date_text(locale, first, year)
                         : QStringLiteral("%1 to %2")
                               .arg(date_text(locale, first, year),
                                    date_text(locale, last, year));
  }
  const QString from = time_of_day(locale, window.begin(), zone);
  const QString to = time_of_day(locale, window.end(), zone);
  if (first == end) {
    return QStringLiteral("%1, %2 – %3")
        .arg(date_text(locale, first, Year::left_out), from, to);
  }
  const Year year = year_unless_same(first, end);
  return QStringLiteral("%1, %2 to %3, %4")
      .arg(date_text(locale, first, year), from, date_text(locale, end, year),
           to);
}

QString window_in_full(const QLocale& locale, core::TimeRange window,
                       const view::ZoneOffsets& zone) {
  return QStringLiteral("%1 to %2")
      .arg(moment(locale, window.begin(), zone, Year::named),
           moment(locale, window.end(), zone, Year::named));
}

Year year_for(core::TimeRange range, const view::ZoneOffsets& zone) {
  return year_unless_same(wall_clock(range.begin(), zone).date,
                          wall_clock(range.end(), zone).date);
}

QString zone_names(core::TimeRange window, const view::ZoneOffsets& zone) {
  QList<view::ClockSetting> clocks{zone.clock_at(window.begin())};
  std::ranges::transform(zone.changes_inside(window),
                         std::back_inserter(clocks), &view::Transition::clock);
  QStringList names = to_list(clocks | std::views::transform(name_of));
  names.removeDuplicates();
  const bool offsets_alone =
      std::ranges::all_of(clocks, [](const view::ClockSetting& clock) {
        return name_of(clock) ==
               QString::fromStdString(offset_name(clock.offset));
      });
  return names.size() > 1 and offsets_alone ? offsets_together(clocks)
                                            : names.join(u'/');
}

QString pane_title(const ChartContent& content, const view::AxisGroup& pane) {
  const core::QuantityId& quantity = pane.key.quantity();
  if (quantity == core::QuantityId{core::Quantity::difference}) {
    return QString::fromStdString(
        view::series_label(*content.series()[pane.series.front()].series));
  }
  const auto* const known = std::get_if<core::Quantity>(&quantity);
  return known != nullptr ? to_qstring(core::info(*known).long_name)
                          : QString::fromStdString(view::quantity_title(
                                content.series()[pane.series.front()]
                                    .series->series()
                                    .meta()));
}

QString station_pane_title(const ChartContent& content,
                           const view::AxisGroup& pane) {
  const ChartSeries& series = content.series()[pane.series.front()];
  const QString quantity = pane_title(content, pane);
  const bool several = std::ranges::any_of(
      content.panes(PaneLayout::stacked), [&](const view::AxisGroup& other) {
        return pane_title(content, other) != quantity;
      });
  QStringList parts{series.color.letter()};
  if (several) {
    parts << quantity;
  }
  parts << full_label(series);
  return parts.join(QStringLiteral(" · "));
}

QString nothing_observed_yet() { return QStringLiteral("No observations yet"); }

QString no_values_in_range() {
  return QStringLiteral("No values in this range");
}

QString no_values_here() { return QStringLiteral("No values here"); }

QString every_series_hidden() {
  return QStringLiteral("Every series is hidden");
}

QString no_table() { return QStringLiteral("The table could not be made"); }

QString now() { return QStringLiteral("Now"); }

QString value_at(const QLocale& locale, const QString& value, core::Time at,
                 core::Time from, const view::ZoneOffsets& zone) {
  const QString time = time_of_day(locale, at, zone);
  const QDate date = wall_clock(at, zone).date;
  const QDate from_date = wall_clock(from, zone).date;
  if (date != from_date) {
    return QStringLiteral("%1 at %2, %3")
        .arg(value, date_text(locale, date, year_unless_same(date, from_date)),
             time);
  }
  return time == time_of_day(locale, from, zone)
             ? value
             : QStringLiteral("%1 at %2").arg(value, time);
}

QString reading(ReadoutState state, const QString& value) {
  switch (state) {
    case ReadoutState::none:
      break;
    case ReadoutState::value:
      return value;
    case ReadoutState::missing:
      return QStringLiteral("Missing");
    case ReadoutState::dry:
      return QStringLiteral("Dry");
    case ReadoutState::no_sample:
      return QStringLiteral("—");
  }
  return {};
}

QString spoken(const QString& name, ReadoutState state, const QString& value) {
  switch (state) {
    case ReadoutState::value:
      return QStringLiteral("%1 %2").arg(name, value);
    case ReadoutState::missing:
      return QStringLiteral("%1 missing").arg(name);
    case ReadoutState::dry:
      return QStringLiteral("%1 dry").arg(name);
    case ReadoutState::none:
    case ReadoutState::no_sample:
      break;
  }
  return QStringLiteral("%1 no value").arg(name);
}

QString spoken_at(const QString& time, const QStringList& read) {
  return read.isEmpty() ? time
                        : QStringLiteral("%1: %2").arg(
                              time, read.join(QStringLiteral(", ")));
}

QString description(const QLocale& locale, const ChartContent& content,
                    const std::vector<bool>& visible, core::TimeRange window) {
  QStringList sentences;
  QStringList hidden;
  QString shown_window;
  for (const view::ChartFact& fact :
       view::chart_facts(fact_inputs(content, visible, window))) {
    std::visit(
        core::Overloaded{[&](const view::SeriesShown& s) {
                           sentences << shown_text(
                               locale, content.series()[s.series], s.values);
                         },
                         [&](view::SeriesHidden s) {
                           hidden << name(content.series()[s.series]);
                         },
                         [&](const view::WindowFact& w) {
                           shown_window = window_in_full(locale, w.window,
                                                         content.zone()) +
                                          QLatin1Char('.');
                         },
                         // Each series' own range says as much.
                         [](view::PaneRange) {}, [](view::PaneEmpty) {}},
        fact);
  }
  if (not hidden.isEmpty()) {
    sentences
        << QStringLiteral("Hidden: %1.").arg(hidden.join(QStringLiteral(", ")));
  }
  if (not shown_window.isEmpty()) {
    sentences << shown_window;
  }
  return sentences.join(QLatin1Char(' '));
}

}  // namespace mov::app::chart_words
