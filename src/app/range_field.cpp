// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/range_field.hpp"

#include <QDate>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTime>
#include <QTimeZone>
#include <QVariant>
#include <QtCore/QtLogging>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include "mov/app/clock.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/view/civil_time.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"

namespace mov::app {

namespace {

[[nodiscard]] RangeField::RangeOutcome outcome_of(
    view::CustomRangeError error) {
  switch (error) {
    case view::CustomRangeError::out_of_bounds:
      return RangeField::RangeOutcome::OutOfBounds;
    case view::CustomRangeError::empty_or_inverted:
      return RangeField::RangeOutcome::EmptyOrInverted;
    case view::CustomRangeError::before_history:
      return RangeField::RangeOutcome::BeforeHistory;
    case view::CustomRangeError::after_today:
      return RangeField::RangeOutcome::AfterToday;
    case view::CustomRangeError::after_predictions:
      return RangeField::RangeOutcome::AfterPredictions;
  }
  std::unreachable();  // the switch is total
}

[[nodiscard]] qint64 ms_of(core::Time t) {
  return static_cast<qint64>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          t.time_since_epoch())
          .count());
}

/// The calendar's day 0.
[[nodiscard]] QDate epoch_day() { return QDate{1970, 1, 1}; }

/// What the field reads of files' data while there are none on the chart.
[[nodiscard]] QString times_of_files() {
  return QStringLiteral("Times from file");
}

/// Why a date field's text gives no instant.
enum class TextProblem : std::uint8_t {
  not_a_time,
  skipped,  ///< the clocks skip it: the hour lost in spring
};

/// The instant `text` names in `zone`, in milliseconds since the epoch. Of a
/// time that comes twice (the hour repeated in autumn) it is the first: Qt
/// reads a doubtful time as one from before the change.
[[nodiscard]] std::expected<qint64, TextProblem> read_instant(
    const QString& text, const QTimeZone& zone) {
  const auto wall = view::parse_civil_time(text.toStdString());
  if (not wall) {
    return std::unexpected{TextProblem::not_a_time};
  }
  const auto minutes = wall->time_of_day.count();
  constexpr int minutes_per_hour = 60;
  const QDate date{static_cast<int>(wall->date.year()),
                   static_cast<int>(static_cast<unsigned>(wall->date.month())),
                   static_cast<int>(static_cast<unsigned>(wall->date.day()))};
  const QTime time{static_cast<int>(minutes / minutes_per_hour),
                   static_cast<int>(minutes % minutes_per_hour)};
  const QDateTime t{date, time, zone};
  // Qt moves a time in the gap past it.
  if (not t.isValid() or t.date() != date or t.time() != time) {
    return std::unexpected{TextProblem::skipped};
  }
  return t.toMSecsSinceEpoch();
}

}  // namespace

QString days_text(core::TimeRange range, const QTimeZone& zone, Years years) {
  const auto day_of = [&zone](qint64 ms) {
    return QDateTime::fromMSecsSinceEpoch(ms, zone).date();
  };
  const QDate first = day_of(ms_of(range.begin()));
  const QDate last = day_of(ms_of(range.end()) - 1);
  const QString day = QStringLiteral("MMM d");
  const QString day_and_year = QStringLiteral("MMM d, yyyy");
  const bool named = years == Years::named;
  if (first == last) {
    return last.toString(named ? day_and_year : day);
  }
  // Within one month, the month once: "Aug 25 – 31, 2005".
  if (first.year() == last.year() and first.month() == last.month()) {
    return QStringLiteral("%1 – %2").arg(
        first.toString(day),
        last.toString(named ? QStringLiteral("d, yyyy") : QStringLiteral("d")));
  }
  return QStringLiteral("%1 – %2").arg(
      first.toString(first.year() == last.year() ? day : day_and_year),
      last.toString(named ? day_and_year : day));
}

std::chrono::sys_days day_in(const QTimeZone& zone, core::Time t) {
  const QDate day = QDateTime::fromMSecsSinceEpoch(ms_of(t), zone).date();
  return std::chrono::sys_days{std::chrono::days{epoch_day().daysTo(day)}};
}

QString no_data_after_today() { return QStringLiteral("No data after today"); }

RangeField::RangeField(const Clock& clock, const DisplaySetting& display,
                       QObject* parent)
    : QObject{parent}, clock_{&clock}, display_{&display} {
  // The range's texts are in the zone.
  QObject::connect(display_, &DisplaySetting::zoneChanged, this,
                   &RangeField::rangeChanged);
  QObject::connect(this, &RangeField::rangeChanged, this,
                   &RangeField::rangeNotesChanged);
}

RangeField::~RangeField() = default;

void RangeField::chooseRange(int row) {
  if (row < 0 or std::cmp_greater_equal(row, view::range_preset_table.size())) {
    qWarning("range: no such preset; nothing changed");
    return;
  }
  choose(view::range_of(
      view::range_preset_table[static_cast<std::size_t>(row)].preset));
}

RangeField::RangeOutcome RangeField::setCustomRange(qint64 startMs,
                                                    qint64 endMs) {
  const auto range =
      view::custom_range({.ms = startMs, .day = day_at(startMs)},
                         {.ms = endMs, .day = day_at(endMs)}, limits_now());
  if (not range) {
    return outcome_of(range.error());
  }
  fetch(*range);
  return RangeOutcome::Accepted;
}

std::optional<QString> RangeField::choose_imported(
    const core::TimeRange& range) {
  const auto problem = view::imported_range_problem(
      day_at(ms_of(range.begin())), day_at(ms_of(range.end()) - 1),
      limits_now());
  if (not problem) {
    choose(core::Between{range});
    return std::nullopt;
  }
  return std::visit(
      core::Overloaded{[](view::RangeTooLong) {
                         return QStringLiteral("That is more than a year");
                       },
                       [this](view::DayProblem day) {
                         return day == view::DayProblem::after_today
                                    ? no_data_after_today()
                                    : note_of(day);
                       }},
      *problem);
}

void RangeField::set_charted(std::optional<core::TimeRange> span) {
  if (std::exchange(charted_, span) != span and of_files()) {
    Q_EMIT rangeChanged();
  }
}

std::optional<core::TimeRange> RangeField::covered() const {
  if (const auto theirs = session_instants()) {
    return theirs;
  }
  const auto range = core::range_at(asked_range(), clock_->now());
  return range ? std::optional{*range} : std::nullopt;
}

QDateTime RangeField::zoned(qint64 ms) const {
  return QDateTime::fromMSecsSinceEpoch(ms, display_->time_zone());
}

std::chrono::sys_days RangeField::day_at(qint64 ms) const {
  return std::chrono::sys_days{
      std::chrono::days{epoch_day().daysTo(zoned(ms).date())}};
}

QString RangeField::bound_text(core::Time t, bool with_year) const {
  return zoned(ms_of(t)).toString(with_year
                                      ? QStringLiteral("MMM d, yyyy HH:mm")
                                      : QStringLiteral("MMM d, HH:mm"));
}

QString RangeField::dates_of(core::TimeRange range) const {
  const auto year_of = [this](qint64 ms) { return zoned(ms).date().year(); };
  const int current = year_of(ms_of(clock_->now()));
  const bool this_year = year_of(ms_of(range.begin())) == current and
                         year_of(ms_of(range.end()) - 1) == current;
  return days_text(range, display_->time_zone(),
                   this_year ? Years::left_out : Years::named);
}

QString RangeField::bounds_of(core::TimeRange range) const {
  return QStringLiteral("%1 to %2 %3")
      .arg(bound_text(range.begin(), true), bound_text(range.end(), true),
           clock_name(zoned(ms_of(range.end()))));
}

view::DayLimits RangeField::limits_now() const {
  return day_limits(today_there());
}

std::chrono::sys_days RangeField::today_there() const {
  return day_at(ms_of(clock_->now()));
}

std::optional<view::DayProblem> RangeField::end_problem(
    const view::DayLimits& limits) const {
  const auto range = covered();
  return range ? view::day_problem(day_at(ms_of(range->end())), limits)
               : std::nullopt;
}

QStringList RangeField::rangeNames() {
  const auto names =
      view::range_menu_labels | std::views::transform(&to_qstring);
  return {names.begin(), names.end()};
}

int RangeField::rangeIndex() const {
  return static_cast<int>(view::range_row(asked_range()));
}

QString RangeField::rangeText() const {
  if (of_files()) {
    return charted_ ? dates_of(*charted_) : times_of_files();
  }
  const auto preset = view::preset_of(asked_range());
  if (preset and not session_instants()) {
    return to_qstring(view::info(*preset).label);
  }
  const auto range = covered();
  return range ? dates_of(*range) : to_qstring(view::custom_range_label);
}

QString RangeField::rangeDescription() const {
  if (of_files()) {
    return charted_ ? bounds_of(*charted_) : times_of_files();
  }
  const QString name = rangeNames().at(rangeIndex());
  if (view::preset_of(asked_range()) and not session_instants()) {
    // No bounds: they move with the clock, and this text does not.
    return QStringLiteral("%1, up to now").arg(name);
  }
  const auto range = covered();
  return range ? QStringLiteral("%1, %2").arg(name, bounds_of(*range)) : name;
}

QVariant RangeField::rangeStartMs() const {
  const auto range = covered();
  return range ? QVariant{ms_of(range->begin())} : QVariant{};
}

QVariant RangeField::rangeEndMs() const {
  const auto range = covered();
  return range ? QVariant{ms_of(range->end())} : QVariant{};
}

QString RangeField::rangeLimitNote() const {
  const auto range = covered();
  if (of_files() or not range) {
    return {};
  }
  const view::DayLimits limits = limits_now();
  // One reason, the start's first.
  const auto problem =
      view::day_problem(day_at(ms_of(range->begin())), limits).or_else([&] {
        return end_problem(limits);
      });
  if (not problem) {
    return {};
  }
  // Under the bar the reason stands alone, so it says what is missing.
  return *problem == view::DayProblem::after_today ? no_data_after_today()
                                                   : note_of(*problem);
}

QVariant RangeField::earliestDay() const {
  const auto first = limits_now().earliest;
  return first ? QVariant{static_cast<int>(first->time_since_epoch().count())}
               : QVariant{};
}

int RangeField::latestDay() const {
  return static_cast<int>(
      view::latest_day(limits_now()).time_since_epoch().count());
}

QString RangeField::futureNote() const {
  switch (limits_now().horizon) {
    case view::Horizon::today:
      return note_of(view::DayProblem::after_today);
    case view::Horizon::predictions:
      return note_of(view::DayProblem::after_predictions);
  }
  std::unreachable();  // the switch is total
}

QString RangeField::note_of(view::DayProblem problem) const {
  switch (problem) {
    case view::DayProblem::before_history:
      return historyNote();
    case view::DayProblem::after_today:
      return QStringLiteral("After today");
    case view::DayProblem::after_predictions:
      return QStringLiteral("Predictions reach %1 years ahead")
          .arg(view::prediction_reach.count());
  }
  std::unreachable();  // the switch is total
}

QStringList RangeField::presetSpans() const {
  const core::Time now = clock_->now();
  const auto theirs = session_instants();
  const auto spans =
      view::range_preset_table |
      std::views::transform([&](const view::RangePresetInfo& row) {
        if (theirs and view::range_of(row.preset) == asked_range()) {
          return QStringLiteral("%1 – %2").arg(
              bound_text(theirs->begin(), false),
              bound_text(theirs->end(), false));
        }
        const auto range = core::range_at(view::range_of(row.preset), now);
        return range ? QStringLiteral("%1 – now")
                           .arg(bound_text(range->begin(), false))
                     : QString{};
      });
  return {spans.begin(), spans.end()};
}

QVariant RangeField::parseInstant(const QString& text) const {
  const auto ms = read_instant(text, display_->time_zone());
  return ms ? QVariant{*ms} : QVariant{};
}

QString RangeField::textProblem(const QString& text) const {
  const auto ms = read_instant(text, display_->time_zone());
  if (ms) {
    return {};
  }
  switch (ms.error()) {
    case TextProblem::not_a_time:
      return QStringLiteral("Not a date and time");
    case TextProblem::skipped:
      return QStringLiteral("The clocks skip that time");
  }
  std::unreachable();  // the switch is total
}

QString RangeField::boundProblem(qint64 ms) const {
  const auto problem = view::day_problem(day_at(ms), limits_now());
  return problem ? note_of(*problem) : QString{};
}

QString RangeField::formatInstant(qint64 ms) const {
  const QDateTime t = zoned(ms);
  const QDate d = t.date();
  const QTime time = t.time();
  return QString::fromStdString(view::format_civil_time(
      {.date = std::chrono::year{d.year()} /
               std::chrono::month{static_cast<unsigned>(d.month())} /
               std::chrono::day{static_cast<unsigned>(d.day())},
       .time_of_day = std::chrono::hours{time.hour()} +
                      std::chrono::minutes{time.minute()}}));
}

int RangeField::dayOfInstant(qint64 ms) const {
  return static_cast<int>(day_at(ms).time_since_epoch().count());
}

qint64 RangeField::instantOnDay(int day, qint64 like) const {
  return QDateTime{epoch_day().addDays(day), zoned(like).time(),
                   display_->time_zone()}
      .toMSecsSinceEpoch();
}

qint64 RangeField::startOfDay(int day) const {
  return epoch_day()
      .addDays(day)
      .startOfDay(display_->time_zone())
      .toMSecsSinceEpoch();
}

qint64 RangeField::endOfDay(int day) const {
  const QTime last_minute{23, 59};
  return QDateTime{epoch_day().addDays(day), last_minute, display_->time_zone()}
      .toMSecsSinceEpoch();
}

int RangeField::today() const {
  return static_cast<int>(today_there().time_since_epoch().count());
}

}  // namespace mov::app
