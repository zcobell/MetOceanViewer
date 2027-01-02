// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QTimeZone>
#include <optional>
#include <span>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/member_runs.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"

namespace mov::app {

/// The time that a comparison's lines are of: the set's range as it was asked
/// for, and its instants. Neither for files' stations alone, which have all of
/// their data (CompareData::covered).
struct ComparedTime {
  std::optional<core::QueryRange> asked;
  std::optional<core::TimeRange> instants;
  friend bool operator==(const ComparedTime&, const ComparedTime&) = default;
};

/// The compared stations' chart as the user left it, and what its lines were
/// of.
struct LastCompareChart {
  ComparedTime of;
  ChartState state;
};

/// What the next lines, `series` over the time `of`, do with the window, and
/// with the keyboard's crosshair, which goes with it. `last` is the chart on
/// which there were lines last; nullopt for none since the set was empty.
///
/// | What happened                                      | Window          |
/// |----------------------------------------------------|-----------------|
/// | a member landed, left or was renamed; another      | stays, clamped  |
/// | measure, the units or the zone; the same range     | into the span   |
/// | fetched again                                      |                 |
/// | another range over other instants; files' data     | the whole span  |
/// | instead of a range, or back; the first member of   |                 |
/// | an empty set                                       |                 |
///
/// "The last day" fetched again is the same range, though its instants moved.
/// So are the same instants asked for by another name. Whether the chart was
/// cleared in between makes no difference, nor which members had to be fetched.
/// Each series is shown as `starts_visible` says, which is the set's flag.
[[nodiscard]] ContentPolicy compare_policy(
    const std::optional<LastCompareChart>& last, const ComparedTime& of,
    std::span<const ChartSeries> series);

/// What a CompareChartFeed reads. Each must outlive it.
struct CompareChartSources {
  CompareSet& set;
  const CompareData& data;
  const DisplaySetting& display;
  StationSources stations;
  /// Which station of a run is at a member.
  const RunPairs& pairs;
};

/// The compared stations' chart (docs/chart-design.md §6.3). It owns a Chart
/// and the measure, and keeps the chart's content at the lines of the set's
/// members: of each Ready one the series that CompareData::standing_of draws,
/// in slot order, in its slot's color, named after its station. A prediction
/// that stands in for the observations a station does not have
/// (view::is_stand_in) says so in its name: "Shell Beach (predicted)". A
/// project layer's lines are in its style (ProjectLayerListModel::line_style).
///
/// **The runs' measures.** Under one of a run each member's line is of the
/// run's station that has it as its gauge (MemberRuns): the run's own series,
/// in the run's style, or that less the observations. They are made on the
/// pool, so the chart keeps the lines of the measure before until they are
/// there. When the run goes, or is no run any more, the measure is Observed
/// again.
///
/// With another shift, or newer data, the lines that the chart has stay until
/// the new ones are made, so that it never blinks. Another measure is not drawn
/// from what is out of date by then: the chart keeps the measure before for
/// that time, too.
///
/// **The chart spans** the set's range, not all that its lines have: a file's
/// data can lie years from it (Elsewhere), and would press all the others into
/// a sliver. Only files' stations among themselves show all they have
/// (CompareData::covered). What happens to the window is compare_policy's.
///
/// **Who is shown.** Member::shown, the set's, is the one flag, since a member
/// has it before it has a line. The chart's flags are kept equal to it. A
/// change of either is passed on to the other here: a box in the member list
/// writes to the set, and a box in the chart's legend to the Chart
/// (Chart::setVisible), as it does in Details, without knowing of a set. The
/// chart always takes all of the set's flags at once. Its own signals are
/// ignored meanwhile: they would change back a member whose change the set is
/// still announcing.
///
/// **Who stands out.** The set's highlighted member; the chart is told its slot
/// (Chart::set_highlighted), also while that member has no line.
///
/// **One zone table** for all lines: the display zone's over the chart's span,
/// made with each content.
///
/// **One system of units.** Other units reach the members one after the other,
/// as each display is made. Until the last has them the chart stays in the old
/// ones: in two units the lines of one quantity would stand in two panes. A
/// member that lands meanwhile waits for that too. A change of the measure does
/// not wait: the lines of the old measure go at once, and the chart is empty
/// until the last member has the units.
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

  [[nodiscard]] const view::Measure& measure() const noexcept {
    return measure_;
  }
  /// Draws another measure of every member. Fetches nothing. One of a run that
  /// is not there is Observed.
  void set_measure(view::Measure measure);
  /// Those that can be set now (view::measures).
  [[nodiscard]] std::vector<view::Measure> measures() const;
  /// The measure that the chart's lines are of: measure(), but for the moment
  /// that a run's lines take to be made.
  [[nodiscard]] const view::Measure& charted_measure() const noexcept;

  /// The row of member `id` under measure(); nullopt when it is not in the set.
  [[nodiscard]] std::optional<MemberStanding> standing_of(MemberId id) const;
  /// What member `id` has of the run that measure() is of (MemberRuns::of).
  [[nodiscard]] const MemberRun* run_at(MemberId id) const {
    return runs_.of(id);
  }

  /// Whether some members' displays are still in the units before: the chart
  /// has the old lines, or none (above), and the members two units.
  [[nodiscard]] bool units_are_changing() const;

 Q_SIGNALS:
  /// measure() is another one. The chart has its lines, unless
  /// charted_measure() is still the one before.
  void measureChanged();
  /// measures() are others.
  void measuresChanged();
  /// standing_of() may be another one for some members, though their data are
  /// the same: a run's lines have come, or its pairs are others.
  void standingsChanged();
  /// units_are_changing() did, and the chart has followed.
  void unitsAreChangingChanged();

 private:
  /// Brings the chart to the members as they are now, and forgets it when the
  /// set is empty: the next one is another chart.
  void follow();
  /// The runs are others, or pair otherwise.
  void follow_runs();
  /// Replaces the chart's lines by the members' unless they are the same.
  void update_lines();
  /// The set hid or showed a member: the chart takes all of its flags.
  void show_in_chart();
  /// The chart hid or showed a series: so does the set.
  void show_in_set();
  /// The set highlights another member, or none: so does the chart.
  void highlight_in_chart();

  /// Whether the chart keeps the lines that it has, as lines() tells.
  [[nodiscard]] bool keeps_lines() const;
  /// The lines to show now, in slot order: held_lines while those of another
  /// measure are made, and while the units change, or none then if they are of
  /// another measure; else drawn_lines.
  [[nodiscard]] std::vector<ChartSeries> lines() const;
  /// The members' lines under the measure, as they are now.
  [[nodiscard]] std::vector<ChartSeries> drawn_lines() const;
  /// The chart's lines, but for those whose member has no data any more.
  [[nodiscard]] std::vector<ChartSeries> held_lines() const;
  /// Brings landed_ to the members as they are now.
  void note_landings();
  /// The time of the members' data now. While another range settles it is still
  /// the one before.
  [[nodiscard]] ComparedTime time_now() const;
  /// The line that `member` has under the measure; nullopt without one.
  [[nodiscard]] std::optional<ChartSeries> line_of(view::CompareSlot slot,
                                                   const Member& member) const;
  /// The member whose line `line` is; null once it has left. By the slot in
  /// the line's color: the line's owner is the station whose data it draws,
  /// and a member's line may be of another's. A slot is given to no newcomer
  /// before the line has left the chart.
  [[nodiscard]] const Member* member_of(const ChartSeries& line) const;

  CompareChartSources sources_;
  view::Measure measure_ = view::SeriesMeasure::observed;
  std::vector<view::Measure> told_measures_;
  MemberRuns runs_;
  Chart chart_;
  /// What the chart's lines are of, their zone and their measure; without a
  /// line, those of the last ones.
  ComparedTime of_;
  QTimeZone zone_;
  view::Measure drawn_ = view::SeriesMeasure::observed;
  /// What each Ready member's data answer, and their debut: a new one for its
  /// first data and for another range, whatever the measure that draws them. A
  /// refresh and other units keep it, and so does a member that is asked again
  /// until it has failed or was stopped.
  struct Landed {
    MemberId id;
    /// The range as the user asked for it, not its instants, which a refresh
    /// moves. nullopt for a file's station, whose data are of no range.
    std::optional<core::QueryRange> asked;
    Debut debut;
  };
  std::vector<Landed> landed_;
  /// The chart sets the flags that the set told of.
  bool chart_follows_ = false;
  /// units_are_changing() as it was told last.
  bool told_changing_ = false;
  /// The chart when its lines were last replaced; nullopt since the set was
  /// empty.
  std::optional<LastCompareChart> last_;
};

}  // namespace mov::app
