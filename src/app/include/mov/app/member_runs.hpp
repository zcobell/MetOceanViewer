// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/compare_data.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// The station of a run at a member, and what it gives to draw.
struct RunAtMember {
  view::ProjectStationRef station;
  /// What of the member the run is compared with.
  view::ComparedWith against;
  view::RunLines lines;
};
/// The same, or why there is none: the lines are being made, or a catalog is
/// still to come that decides the pair; the member sits out; the memory ran
/// out.
using MemberRun =
    std::variant<Displaying, RunAtMember, view::SitsOut, fetch::Thrown>;

/// The row of a member whose run gives `run`, under `measure`, one of the run,
/// as standing() has it for a member's own series.
[[nodiscard]] MemberStanding standing(
    const MemberRun& run, const view::Measure& measure,
    const std::optional<core::TimeRange>& range);

/// What one run gives each member of the compare set to draw: the series of its
/// station that has the member as its gauge (RunPairs), and those less what the
/// member observed. Only of members that are Ready.
///
/// The lines are made on the pool, in the units of the member's display. A
/// member's lines stay while newer ones of the same station are made, for other
/// units, newer data or another shift; the first ones, and those of another
/// station, are Displaying until they are there.
///
/// It is told to follow() by whoever owns it, and hears nothing itself, so that
/// the owner reads it in step. GUI thread.
class MemberRuns : public QObject {
  Q_OBJECT

 public:
  /// What it reads. Each must outlive it.
  struct Sources {
    const CompareSet& set;
    const CompareData& data;
    const RunPairs& pairs;
    const ProjectLayerListModel& projects;
  };
  explicit MemberRuns(Sources sources, QObject* parent = nullptr);
  MemberRuns(const MemberRuns&) = delete;
  MemberRuns& operator=(const MemberRuns&) = delete;
  MemberRuns(MemberRuns&&) = delete;
  MemberRuns& operator=(MemberRuns&&) = delete;
  ~MemberRuns() override;

  /// Gives the lines of `run` from the next follow() on; nullopt: of none.
  void show(std::optional<view::LayerId> run);
  /// Brings the lines to the members, the pairs and the layers as they are now.
  /// Whether some member's changed.
  bool follow();

  /// What member `id` has of the run; null while there is no run, and for a
  /// member that is not Ready. Good until the next turn or follow().
  [[nodiscard]] const MemberRun* of(MemberId id) const;
  /// Whether some lines are still in the units before their member's.
  [[nodiscard]] bool units_are_changing() const;
  /// Whether some member's first lines are being made.
  [[nodiscard]] bool first_on_their_way() const;

 Q_SIGNALS:
  /// Lines came from the pool.
  void landed();

 private:
  /// What a member's lines are made of; equal ones give equal lines.
  struct Recipe {
    std::shared_ptr<const view::DisplayedSeries> member;
    view::ProjectStationRef station;
    Derivation run;
    view::ComparedWith against;
    core::QuantityId quantity;
    friend bool operator==(const Recipe&, const Recipe&) = default;
  };
  struct Entry {
    MemberId id;
    MemberRun run;
    /// Of the lines, or of those on their way; null where none are made.
    std::shared_ptr<const Recipe> recipe{};
    /// `run` is of an earlier recipe, or Displaying.
    bool on_its_way = false;
    /// The units that `run`'s lines are in.
    std::optional<core::UnitSystem> units{};
  };

  /// What member `member` is to have; nullopt for one that is not Ready.
  [[nodiscard]] std::optional<Entry> wanted(const Member& member) const;
  /// The entry of a member beside the run's station `at`.
  [[nodiscard]] Entry beside(MemberId id, const Ready& ready,
                             const view::RunBeside& at,
                             const core::QuantityId& quantity) const;
  void make(MemberId id, const std::shared_ptr<const Recipe>& recipe);
  /// `run` was made of `recipe`; dropped when the member has another by now.
  void on_made(MemberId id, const std::shared_ptr<const Recipe>& recipe,
               MemberRun run);

  const CompareSet* set_;
  const CompareData* data_;
  const RunPairs* pairs_;
  const ProjectLayerListModel* projects_;
  std::optional<view::LayerId> run_;
  /// In slot order.
  std::vector<Entry> entries_;
};

}  // namespace mov::app
