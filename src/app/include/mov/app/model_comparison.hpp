// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/data_state.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/pair_fetch.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// Whose series are shown, and what of them is compared.
struct ComparisonSubject {
  view::StationRef station;
  core::QuantityId quantity;
  friend bool operator==(const ComparisonSubject&,
                         const ComparisonSubject&) = default;
};

/// What the comparison is of, for a shown station; nullopt when it has nothing
/// to compare. Of a run its first compared quantity
/// (view::compared_quantities); of any other station that of the first series
/// shown, no direction, where a predicted level is a water level.
[[nodiscard]] std::optional<ComparisonSubject> comparison_subject(
    const Arrival& arrival, const view::DisplayedSeries& shown);

/// `series` of a station of the run `layer` as its comparison draws it: with
/// the layer's name, color and line style.
[[nodiscard]] ChartSeries as_run_line(ChartSeries series,
                                      const ProjectLayer& layer);

/// What stands beside the station that Details shows: beside a gauge the runs
/// that have it as their partner, beside a run's station its gauge and the
/// other runs there. It owns their series and the fetch of the gauge
/// (PairFetch), and knows nothing of Details, which asks for lines() and puts
/// them on its chart behind its own.
///
/// - show() says what is shown. The pairs are RunPairs' and are looked up again
///   when those change; what is unchanged stays, and nothing is fetched or
///   derived twice.
/// - The series are made on the pool. A line that is to be another one goes at
///   once, and comes back when its series are there; one that is only newer, in
///   other units, or moved by the user stays until then, and settling() says so
///   meanwhile: nobody sees two units on one axis.
/// - A layer's name, color and line style are put on in lines(), so another one
///   makes no series again.
///
/// GUI thread. Its signals can come inside show(), set_units() and refresh().
class ModelComparison : public QObject {
  Q_OBJECT

 public:
  /// The most runs on a chart, the shown one included: the first in the layers'
  /// order.
  static constexpr std::size_t max_runs = 6;

  /// Each must outlive the object. Of the query it takes the datum that the
  /// user picked last.
  struct Sources {
    RunPairs& pairs;
    const ProjectLayerListModel& layers;
    const Query& query;
    SavedAnswers& saved;
  };
  ModelComparison(Sources sources, FetchProviders providers, const Clock& clock,
                  TimerSource& timers, QObject* parent = nullptr);
  ModelComparison(const ModelComparison&) = delete;
  ModelComparison& operator=(const ModelComparison&) = delete;
  ModelComparison(ModelComparison&&) = delete;
  ModelComparison& operator=(ModelComparison&&) = delete;
  ~ModelComparison() override;

  /// Compares `subject`; nullopt: nothing, at once.
  void show(std::optional<ComparisonSubject> subject);
  void set_units(core::UnitSystem units);

  /// The lines whose series are there, in the order they are drawn: the gauge's
  /// first. Precondition of whoever draws them: not settling().
  [[nodiscard]] std::vector<ChartSeries> lines() const;
  /// Newer series of a line that is shown are being made.
  [[nodiscard]] bool settling() const;

  /// The pair of the run's station that is shown; nullopt for any other
  /// station.
  [[nodiscard]] const std::optional<view::Pairing>& pairing() const noexcept {
    return pairing_;
  }
  /// Where no gauge is near that has data: the one that would be the pair, had
  /// it not been found without them. nullopt otherwise.
  [[nodiscard]] std::optional<view::StationRef> found_without() const;
  /// How far a gauge may stand from a run's station.
  [[nodiscard]] core::Length tolerance() const {
    return pairs_->inputs().tolerance;
  }
  /// How far the data of the gauge are that pairing() names.
  [[nodiscard]] const PairState& pair() const noexcept { return pair_.state(); }
  [[nodiscard]] std::optional<FetchProgress> progress() const {
    return pair_.progress();
  }

  /// Whether refresh() asks for something: the shown run's gauge, or one that
  /// had no data when it was asked.
  [[nodiscard]] bool can_refresh() const;
  void refresh();
  /// Stops the gauge's fetch.
  void cancel();

 Q_SIGNALS:
  /// lines() are others, and none of them is settling().
  void linesChanged();
  /// pairing() or pair() changed.
  void stateChanged();

 private:
  /// A station beside the shown one, and the series it has.
  struct Beside {
    view::StationRef station;
    /// Of a run; nullopt for what was observed.
    std::optional<view::LayerId> run;
    Derivation of;
    /// What was asked of a gauge; nullopt for a layer's station.
    std::optional<view::SavedChoice> asked;
    /// Its series, perhaps of an earlier `of`; null before the first.
    std::shared_ptr<const view::DisplayedSeries> series;
    /// `series` are of `of`.
    bool landed = false;
  };

  /// Works out what stands beside, again while that changes what it is made of.
  void update();
  void work_out();
  /// The shown station of a run, which pairing_ is of; null without one.
  [[nodiscard]] const view::ProjectStationRef* paired_run() const;
  /// Asks the gauge that pairing_ names for its data.
  void ask_gauge();
  /// What is to stand beside the shown station, without its series.
  [[nodiscard]] std::vector<Beside> wanted() const;
  [[nodiscard]] std::vector<Beside> runs_beside(
      const view::StationRef& observed, const core::QuantityId& quantity) const;
  [[nodiscard]] std::optional<Beside> of_layer(
      const view::ProjectStationRef& station,
      std::optional<view::LayerId> run) const;
  [[nodiscard]] std::optional<Beside> of_gauge() const;
  /// `next` in place of beside_, with the series that are there already.
  void take(std::vector<Beside> next);
  void derive(const Beside& beside);
  void on_derived(const view::StationRef& station, const Derivation& of,
                  std::shared_ptr<const view::DisplayedSeries> series);
  /// linesChanged, unless one of them is settling.
  void tell_lines();
  void add_lines(const Beside& beside, std::vector<ChartSeries>& lines) const;

  RunPairs* pairs_;
  const ProjectLayerListModel* layers_;
  const Query* query_;
  std::optional<ComparisonSubject> subject_;
  core::UnitSystem units_ = core::UnitSystem::metric;
  std::optional<view::Pairing> pairing_;
  std::vector<Beside> beside_;
  bool updating_ = false;
  bool again_ = false;
  /// pair() changed, which stateChanged has not told yet.
  bool pair_changed_ = false;
  PairFetch pair_;
};

}  // namespace mov::app
