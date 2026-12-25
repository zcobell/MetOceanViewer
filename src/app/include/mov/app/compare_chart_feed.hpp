// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QTimeZone>
#include <optional>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/compare_fetch.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {

/// What a CompareChartFeed reads. Each must outlive it.
struct CompareChartSources {
  CompareSet& set;
  const CompareFetch& fetch;
  const DisplaySetting& display;
  StationSources stations;
};

/// The compared stations' chart (docs/chart-design.md §6.3). It owns a Chart
/// and the measure, and keeps the chart's content at the lines of the set's
/// members: of each Ready one the series that `row` draws under the measure,
/// in slot order, in its slot's color, named after its station. A prediction
/// that stands in for the observations a station does not have says so in its
/// name: "Shell Beach (predicted)".
///
/// **The window**, and the keyboard's crosshair with it:
///
/// | What happened                                    | Window          |
/// |--------------------------------------------------|-----------------|
/// | a member landed, left, was hidden or renamed;    | stays, clamped  |
/// | another measure, the units or the zone           | into the span   |
/// | the same range fetched again, which clears the   | as it was left  |
/// | chart until the first member lands               |                 |
/// | another range; the first member of an empty set  | the whole span  |
///
/// **Who is shown.** Member::shown, the set's, is the one flag, since a member
/// has it before it has a line. The chart's flags are copies of it. A change of
/// either is passed on to the other here: a box in the member list writes to
/// the set, and a box in the chart's legend to the Chart (Chart::setVisible),
/// as it does in Details, without knowing of a set.
///
/// **One zone table** for all lines: the display zone's over the chart's span,
/// kept while it covers that, and built again when a member reaches past it.
///
/// **One system of units.** Other units reach the members one after the other,
/// as each display is made. Until the last has them the chart stays in the old
/// ones: in two units the lines of one quantity would stand in two panes. A
/// member that lands meanwhile, or another measure, waits for that too.
///
/// The chart follows inside the signals of the set, the fetches, the catalogs
/// and the display setting. So its signals can come inside the set's, where no
/// listener may add or remove a member (CompareSet).
///
/// GUI thread.
class CompareChartFeed : public QObject {
  Q_OBJECT

 public:
  /// `clock` and `timers`, the chart's (Chart), must outlive the object.
  CompareChartFeed(CompareChartSources sources, const Clock& clock,
                   TimerSource& timers, QObject* parent = nullptr);
  CompareChartFeed(const CompareChartFeed&) = delete;
  CompareChartFeed& operator=(const CompareChartFeed&) = delete;
  CompareChartFeed(CompareChartFeed&&) = delete;
  CompareChartFeed& operator=(CompareChartFeed&&) = delete;
  ~CompareChartFeed() override;

  /// To show it, zoom it and hide its series. Its content is this object's.
  [[nodiscard]] Chart* chart() noexcept { return &chart_; }
  [[nodiscard]] const Chart& chart() const noexcept { return chart_; }

  [[nodiscard]] view::Measure measure() const noexcept { return measure_; }
  /// Draws another measure of every member. Fetches nothing.
  void set_measure(view::Measure measure);

 Q_SIGNALS:
  /// After the chart has followed.
  void measureChanged();

 private:
  /// The offsets of `zone` over the spans shown so far.
  struct ZoneTable {
    QTimeZone zone;
    view::ZoneOffsets offsets;
  };

  /// Brings the chart to the members as they are now; nothing when it is
  /// there.
  void follow();
  void on_range_changed();
  /// The set hid or showed member `id`: so does the chart.
  void show_in_chart(MemberId id);
  /// The chart hid or showed a series: so does the set.
  void show_in_set();

  /// The members' lines, in slot order.
  [[nodiscard]] std::vector<ChartSeries> lines() const;
  /// Whether some members' displays are still in the units before.
  [[nodiscard]] bool units_are_changing() const;
  /// The line of `member` as the chart shows it, or null.
  [[nodiscard]] const ChartSeries* line_of(const Member& member) const;
  /// The content of `lines`; brings the zone table up to it.
  [[nodiscard]] ChartContent content_of(
      std::vector<ChartSeries> lines,
      const std::optional<core::TimeRange>& requested);

  CompareChartSources sources_;
  view::Measure measure_ = view::Measure::observed;
  Chart chart_;
  /// The range the chart's content was made with.
  std::optional<core::TimeRange> requested_;
  std::optional<ZoneTable> table_;
  /// The range last fetched, as it was asked for: "the last day" fetched
  /// again is the same.
  std::optional<core::QueryRange> asked_;
  /// How the user left the chart when its last line went, while that is still
  /// of the range asked for; nullopt while there are lines.
  std::optional<ChartState> left_;
};

}  // namespace mov::app
