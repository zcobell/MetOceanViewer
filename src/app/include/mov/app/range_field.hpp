// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariant>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstdint>
#include <optional>

#include "mov/app/clock.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/view/history_limit.hpp"

namespace mov::app {

/// Whether a range's days are written with their years.
enum class Years : std::uint8_t { left_out, named };

/// The days `range` touches in `zone`: "Aug 25 – Sep 3, 2005", "Sep 10 – 14,
/// 2008" within one month, or one day. One that ends at midnight does not touch
/// the day that begins there.
[[nodiscard]] QString days_text(core::TimeRange range, const QTimeZone& zone,
                                Years years);

/// The day of `t` on the calendar of `zone`.
[[nodiscard]] std::chrono::sys_days day_in(const QTimeZone& zone, core::Time t);

/// "No data after today": what a range that goes on after it says of a station
/// without predictions, under the bar and in the station's row.
[[nodiscard]] QString no_data_after_today();

/// A time range as the bar's Range field and its popover show and edit it
/// (docs/gui-design.md §4.7): the presets, a Custom range typed or picked,
/// and which days have no data and why. The words and the calendar's
/// arithmetic are here; whose range it is, and what an edit does, is the
/// derived class's: the selected station's (Query) or the compared stations'
/// (CompareRangeField).
///
/// QML picks presets by index, validated here; an index that is no row is
/// logged and changes nothing. The texts are in the display zone. Days for
/// the calendar are counted from 1970-01-01 on the display zone's calendar,
/// so the days before are negative, and an instant or a day there is none of
/// is undefined. Registered for QML by ui as the uncreatable type
/// `RangeField`. GUI thread.
class RangeField : public QObject {
  Q_OBJECT
  /// The range menu: the presets ("Last 3 days"), then Custom.
  Q_PROPERTY(QStringList rangeNames READ rangeNames CONSTANT FINAL)
  /// The range's row; Custom's is the last.
  Q_PROPERTY(int rangeIndex READ rangeIndex NOTIFY rangeChanged FINAL)
  /// The Range field's text: the preset's name, or the days a Custom
  /// range touches ("Nov 28 – Dec 4", "Dec 19 – 25" within one month,
  /// "Dec 19"; one that ends at midnight ends the day before). Unless both
  /// are in the current year, the last has its year, and the first too when
  /// they differ ("Aug 25 – 31, 2005", "Dec 19, 2025 – Jan 25, 2026").
  /// Of a preset with the instants of a session, those days; of files' data
  /// (of_files) the days that they have. rangeDescription has the times.
  Q_PROPERTY(QString rangeText READ rangeText NOTIFY rangeChanged FINAL)
  /// The range in full, for the field's tooltip and screen readers: a
  /// preset's name and that it ends now, or a Custom range's bounds, or those
  /// of a session or of files' data, with their times, years and zone.
  Q_PROPERTY(
      QString rangeDescription READ rangeDescription NOTIFY rangeChanged FINAL)
  /// The instants the range covers when read, in milliseconds since the
  /// epoch (undefined when it covers none at the clock's now, which a real
  /// clock never reaches). A preset's move with the clock, and the
  /// properties are not re-notified for that: read them when needed.
  Q_PROPERTY(QVariant rangeStartMs READ rangeStartMs NOTIFY rangeChanged FINAL)
  Q_PROPERTY(QVariant rangeEndMs READ rangeEndMs NOTIFY rangeChanged FINAL)
  /// Why the Range field is off; empty while it is not.
  Q_PROPERTY(QString rangeNote READ rangeNote NOTIFY rangeNotesChanged FINAL)
  /// Why some days of the range have no data here, as can happen with a range
  /// carried over from another station or parameter: the provider's history
  /// limit ("NDBC data begin in 1970"), or "No data after today" when nothing
  /// asked for has predictions, or their reach. Empty when the range is within
  /// both.
  Q_PROPERTY(
      QString rangeLimitNote READ rangeLimitNote NOTIFY rangeNotesChanged FINAL)
  /// Why the days before earliestDay() are off ("NDBC data begin in 1970").
  Q_PROPERTY(
      QString historyNote READ historyNote NOTIFY rangeNotesChanged FINAL)
  /// Why the days after latestDay() are off ("After today", "Predictions
  /// reach 2 years ahead").
  Q_PROPERTY(QString futureNote READ futureNote NOTIFY rangeNotesChanged FINAL)

 public:
  /// What setCustomRange did. Capitalized, as QML reads enum keys.
  enum class RangeOutcome : quint8 {
    Accepted,          ///< the range is the Custom range
    OutOfBounds,       ///< a bound is beyond the times a range can hold
    EmptyOrInverted,   ///< the start is not before the end
    BeforeHistory,     ///< the start is before the provider's data
    AfterToday,        ///< the end is after today, with no predictions
    AfterPredictions,  ///< the end is too far ahead for predictions
  };
  Q_ENUM(RangeOutcome)

  RangeField(const RangeField&) = delete;
  RangeField& operator=(const RangeField&) = delete;
  RangeField(RangeField&&) = delete;
  RangeField& operator=(RangeField&&) = delete;
  ~RangeField() override;

  /// Chooses a preset, by its row of rangeNames. Custom's row is no edit:
  /// setCustomRange makes one.
  Q_INVOKABLE void chooseRange(int row);
  /// "Fetch range": sets the Custom range and asks for its data, even when it
  /// is the range already. Nothing changes unless accepted.
  Q_INVOKABLE mov::app::RangeField::RangeOutcome setCustomRange(qint64 startMs,
                                                                qint64 endMs);
  /// The days `range` that a session of MetOceanViewer 4 showed, as if the user
  /// had chosen them. Why not, for days that nobody could choose or that are
  /// more than a year (view::imported_range_problem): nothing changes then.
  /// nullopt when they are the range.
  [[nodiscard]] std::optional<QString> choose_imported(
      const core::TimeRange& range);
  /// Each preset's span at the clock's now, in rangeNames' order (Custom
  /// has none): "Dec 21, 21:12 – now"; of the one shown with the instants of a
  /// session, those: "Sep 28, 03:00 – Oct 1, 03:00".
  Q_INVOKABLE [[nodiscard]] QStringList presetSpans() const;
  /// The instant typed in a date field (view::parse_civil_time), in the
  /// display zone, in milliseconds since the epoch; undefined when
  /// textProblem has something to say. A time that the clocks pass twice (the
  /// hour repeated in autumn) is the first of the two.
  Q_INVOKABLE [[nodiscard]] QVariant parseInstant(const QString& text) const;
  /// Why `text` gives no instant: it is no date and time, or a time the
  /// clocks skip in spring; empty when it does.
  Q_INVOKABLE [[nodiscard]] QString textProblem(const QString& text) const;
  /// Why no range may start or end at `ms`: before the provider's data, or
  /// after today; empty when one may.
  Q_INVOKABLE [[nodiscard]] QString boundProblem(qint64 ms) const;
  /// An instant as a date field shows it, in the display zone: "Dec 19,
  /// 2026 21:12".
  Q_INVOKABLE [[nodiscard]] QString formatInstant(qint64 ms) const;
  /// The day of `ms` in the display zone (days since 1970-01-01).
  Q_INVOKABLE [[nodiscard]] int dayOfInstant(qint64 ms) const;
  /// The instant on day `day` at the time of day `like` has, in the
  /// display zone.
  Q_INVOKABLE [[nodiscard]] qint64 instantOnDay(int day, qint64 like) const;
  /// 00:00 and 23:59 on `day`, in the display zone.
  Q_INVOKABLE [[nodiscard]] qint64 startOfDay(int day) const;
  Q_INVOKABLE [[nodiscard]] qint64 endOfDay(int day) const;
  /// Today, in the display zone; it moves with the clock, so read it when
  /// it is needed, never in a binding.
  Q_INVOKABLE [[nodiscard]] int today() const;
  /// The first day the calendar offers, as of today, from the provider's
  /// history limit (view::history_table); undefined when every day is. As
  /// today(), never in a binding.
  Q_INVOKABLE [[nodiscard]] QVariant earliestDay() const;
  /// The last day the calendar offers (view::latest_day): today, or later
  /// when what is asked includes predictions (decision 121). As today(),
  /// never in a binding.
  Q_INVOKABLE [[nodiscard]] int latestDay() const;

  /// The time that the chart spans now, nullopt while it is empty. Files' data
  /// come with their own, which the field reads then (of_files); for data that
  /// were asked for it says what was asked, whatever the chart spans.
  void set_charted(std::optional<core::TimeRange> span);

  [[nodiscard]] static QStringList rangeNames();
  [[nodiscard]] int rangeIndex() const;
  [[nodiscard]] QString rangeText() const;
  [[nodiscard]] QString rangeDescription() const;
  [[nodiscard]] QVariant rangeStartMs() const;
  [[nodiscard]] QVariant rangeEndMs() const;
  [[nodiscard]] QString rangeLimitNote() const;
  [[nodiscard]] QString futureNote() const;
  [[nodiscard]] virtual QString rangeNote() const = 0;
  [[nodiscard]] virtual QString historyNote() const = 0;

 Q_SIGNALS:
  // QML's NOTIFYs. The notes depend on the range and on what is asked, so
  // rangeNotesChanged follows every rangeChanged.
  void rangeChanged();
  void rangeNotesChanged();

 protected:
  /// `clock` and `display`, which gives the zone, must outlive the object.
  RangeField(const Clock& clock, const DisplaySetting& display,
             QObject* parent);

  /// Whether all the data shown are of files: nobody asked for them over a
  /// range, and there is none to choose.
  [[nodiscard]] virtual bool of_files() const = 0;
  /// The range shown, as it was asked for.
  [[nodiscard]] virtual core::QueryRange asked_range() const = 0;
  /// The instants of asked_range() where they are not now's: those that an open
  /// session was saved with; nullopt otherwise.
  [[nodiscard]] virtual std::optional<core::TimeRange> session_instants()
      const {
    return std::nullopt;
  }
  /// The days a range may touch, as of `today`.
  [[nodiscard]] virtual view::DayLimits day_limits(
      std::chrono::sys_days today) const = 0;
  /// The user chose `range` from the presets.
  virtual void choose(const core::QueryRange& range) = 0;
  /// The user asked for the data of `range`, which may be the one shown.
  virtual void fetch(const core::QueryRange& range) = 0;

  [[nodiscard]] const Clock& clock() const noexcept { return *clock_; }
  /// Today in the display zone, as day_limits() takes it.
  [[nodiscard]] std::chrono::sys_days today_there() const;

 private:
  /// Why there are no data on the range's last day under `limits`; nullopt
  /// when there can be.
  [[nodiscard]] std::optional<view::DayProblem> end_problem(
      const view::DayLimits& limits) const;
  /// The range's instants: a session's, else at the clock's now.
  [[nodiscard]] std::optional<core::TimeRange> covered() const;
  [[nodiscard]] view::DayLimits limits_now() const;
  /// `ms` in the display zone, and its day on that zone's calendar.
  [[nodiscard]] QDateTime zoned(qint64 ms) const;
  [[nodiscard]] std::chrono::sys_days day_at(qint64 ms) const;
  /// Why a day with `problem` cannot be asked.
  [[nodiscard]] QString note_of(view::DayProblem problem) const;
  /// The days of `range`, with their years unless both are in this one.
  [[nodiscard]] QString dates_of(core::TimeRange range) const;
  /// "Sep 10, 2008 00:00 to Sep 14, 2008 06:00 UTC".
  [[nodiscard]] QString bounds_of(core::TimeRange range) const;
  /// "Dec 19, 21:12", or with its year.
  [[nodiscard]] QString bound_text(core::Time t, bool with_year) const;

  const Clock* clock_;
  const DisplaySetting* display_;
  std::optional<core::TimeRange> charted_;
};

}  // namespace mov::app
