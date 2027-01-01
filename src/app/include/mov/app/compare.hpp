// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <optional>

#include "mov/app/clock.hpp"
#include "mov/app/compare_announcer.hpp"
#include "mov/app/compare_chart_feed.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/compare_undo.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/export_source.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/compare_slot.hpp"

namespace mov::app {

/// What compare is made with. Each must outlive the Compare.
struct CompareServices {
  Selection& selection;
  /// Whose range the first member takes.
  Query& query;
  const DisplaySetting& display;
  /// Whose data a member of the same station takes.
  const Details& details;
  StationSources stations;
  /// Which station of a run is at a member.
  const RunPairs& pairs;
  /// The open session's answers.
  SavedAnswers& saved;
  NotificationListModel& toasts;
  FetchProviders providers;
  const Clock& clock;
  TimerSource& timers;
  /// The chart's (AppStateServices::chart_timers).
  TimerSource& chart_timers;
};

/// The comparison of a session: view::CompareWork and what the user looked at
/// of it, with the stations that can still be found.
struct RestoredCompare {
  /// At least one.
  KeptMembers members;
  core::QueryRange range;
  /// The instants that the range was; nullopt to have those of now.
  std::optional<core::TimeRange> at;
  view::Measure measure;
  /// The slot of the member singled out.
  std::optional<view::CompareSlot> highlighted;
};

/// Up to six stations side by side (docs/chart-design.md §6.3): the parts of
/// compare, connected. Composition only, as AppState is: what a part does is in
/// the part.
///
/// | Part             | What it holds or does                        |
/// |------------------|----------------------------------------------|
/// | CompareSet       | who is compared, in which slot, and shown    |
/// | CompareData      | the one range, and each member's data        |
/// | CompareUndo      | takes all out, and brings them back          |
/// | CompareChartFeed | the measure, and the chart of the members    |
/// | ComparePanel     | all of it as the card shows it, for QML      |
/// | CompareAnnouncer | what is said of it: to a reader, and a toast |
///
/// Each knows those above it and none below. GUI thread.
class Compare {
 public:
  explicit Compare(CompareServices services);
  Compare(const Compare&) = delete;
  Compare& operator=(const Compare&) = delete;
  Compare(Compare&&) = delete;
  Compare& operator=(Compare&&) = delete;
  ~Compare();

  /// Takes all out, for another session: it is not offered to undo, and no
  /// reader or toast tells of it, here and below. The measure is the first one
  /// again.
  void forget();
  /// Puts in a session's stations. Only into an empty set.
  void restore(const RestoredCompare& session);

  /// What is drawn of each station.
  [[nodiscard]] view::Measure measure() const noexcept {
    return feed_.measure();
  }

  /// For whoever adds, marks or finds the compared stations.
  [[nodiscard]] CompareSet& set() noexcept { return set_; }
  [[nodiscard]] CompareData& data() noexcept { return data_; }
  /// For QML, the chart included.
  [[nodiscard]] ComparePanel& panel() noexcept { return panel_; }
  /// The chart and its members' data, for Export. It refers to this object.
  [[nodiscard]] ExportSource export_source() const;

 private:
  StationSources stations_;
  // Declared before what refers to them: destroyed after.
  CompareSet set_;
  CompareData data_;
  CompareUndo undo_;
  CompareChartFeed feed_;
  ComparePanel panel_;
  CompareAnnouncer announcer_;
};

}  // namespace mov::app
