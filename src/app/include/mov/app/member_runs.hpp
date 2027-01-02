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
  friend bool operator==(const RunAtMember&, const RunAtMember&) = default;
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
/// It hears nothing itself, so that its owner reads it in step. The owner calls
/// follow() after every change of the set, of a member's state (the display's
/// units come with that) and of the pairs: RunPairs::changed tells of another
/// run, of its stations' series and of how they are moved, too. GUI thread.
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

  /// Brings the lines of `run` (nullopt: of none) to the members, the pairs and
  /// the layers as they are now. Whether what some member has is another.
  bool follow(std::optional<view::LayerId> run);

  /// What member `id` has of the run; null while there is no run, and for a
  /// member that is not Ready. Good until the next turn or follow().
  [[nodiscard]] const MemberRun* of(MemberId id) const;
  /// Whether some lines are still in the units before their member's.
  [[nodiscard]] bool units_are_changing() const;
  /// Whether some member's lines are being made: its first ones, or those that
  /// take the place of what of() has.
  [[nodiscard]] bool on_their_way() const;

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
  /// What needed no work: why a member has no lines, or those that it has
  /// itself, as a station of the run.
  struct Settled {
    MemberRun run;
  };
  struct Made {
    std::shared_ptr<const Recipe> recipe;
    MemberRun run;
  };
  /// Lines that stay while newer ones are made, and the units they are in.
  struct Held {
    MemberRun run;
    core::UnitSystem units;
  };
  struct Making {
    std::shared_ptr<const Recipe> recipe;
    std::optional<Held> held;
  };
  struct Entry {
    MemberId id;
    std::variant<Settled, Made, Making> state;
  };
  /// What a member is to have: as it is, or made of a recipe.
  using Wanted = std::variant<MemberRun, std::shared_ptr<const Recipe>>;

  /// Null of what was not made.
  [[nodiscard]] static std::shared_ptr<const Recipe> recipe_of(
      const Entry& entry);
  /// What `before` has to draw until the lines of `station` are made.
  [[nodiscard]] static std::optional<Held> held_of(
      Entry before, const view::ProjectStationRef& station);

  /// nullopt for a member that is not Ready.
  [[nodiscard]] std::optional<Wanted> wanted(const Member& member) const;
  /// The same for a member beside the run's station `at`.
  [[nodiscard]] Wanted beside(const Ready& ready, const view::RunBeside& at,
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
