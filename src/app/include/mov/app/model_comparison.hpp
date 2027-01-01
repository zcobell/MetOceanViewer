// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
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
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/providers/chain.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/saved_answer.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// Whose series are shown, and what of them is compared.
struct ComparisonSubject {
  view::StationRef station;
  core::QuantityId quantity;
  /// What their chart spans: a line without a value in it is left out. nullopt
  /// for a chart without a time.
  std::optional<core::TimeRange> span;
  friend bool operator==(const ComparisonSubject&,
                         const ComparisonSubject&) = default;
};

/// What the comparison is of, for a shown station; nullopt when it has nothing
/// to compare. Of a run its first compared quantity
/// (view::compared_quantities); of any other station that of the first series
/// shown, no direction, where a predicted level is a water level.
[[nodiscard]] std::optional<ComparisonSubject> comparison_subject(
    const Arrival& arrival, const Displayed& shown);

/// How a run's compared series is drawn: by its layer's name, in its layer's
/// color and line style.
struct RunLook {
  QString name;
  ChartColor color;
  view::LineStyle line = view::LineStyle::solid;
  friend bool operator==(const RunLook&, const RunLook&) = default;
};
/// nullopt for a layer that is no layer of stations.
[[nodiscard]] std::optional<RunLook> look_of(const ProjectLayer& layer);
[[nodiscard]] ChartSeries in_look(ChartSeries series, const RunLook& look);

// ---- What stands beside a station -------------------------------------------

/// A run's station.
struct RunLine {
  view::ProjectStationRef station;
  /// What of the gauge the run is compared with, and how far that stands.
  view::ComparedWith against;
  core::Length distance;
  friend bool operator==(const RunLine&, const RunLine&) = default;
};
/// A station of observations from the user's own file.
struct FileGauge {
  view::ProjectStationRef station;
  friend bool operator==(const FileGauge&, const FileGauge&) = default;
};
/// A network's gauge, and what was asked of it.
struct NetworkGauge {
  view::StationRef station;
  view::SavedChoice asked;
};

/// A station beside the shown one, and the series it has.
struct Beside {
  std::variant<RunLine, FileGauge, NetworkGauge> who;
  Derivation of;
  /// Its series, perhaps of an earlier `of`; null before the first, and where
  /// they could not be made.
  std::shared_ptr<const view::DisplayedSeries> series;
  /// `series` are of `of`.
  bool landed = false;
};
[[nodiscard]] view::StationRef station_of(const Beside& beside);

// ---- How it stands with the gauge of a run's station ------------------------

/// No run's station is shown, or the user wants no gauge beside it.
struct NothingToCompare {
  friend constexpr bool operator==(NothingToCompare,
                                   NothingToCompare) = default;
};
/// Which gauge it is depends on a station list that is still to come.
struct ListsAwaited {
  friend constexpr bool operator==(ListsAwaited, ListsAwaited) = default;
};
struct NoGaugeNear {
  /// As far as one was looked for.
  core::Length within;
  friend bool operator==(const NoGaugeNear&, const NoGaugeNear&) = default;
};
/// The gauge that the user chose is no partner any more.
struct ChosenGaugeGone {
  view::WhyGone why;
  friend constexpr bool operator==(const ChosenGaugeGone&,
                                   const ChosenGaugeGone&) = default;
};
/// Its data are on their way from its network, for the first time.
struct GaugeAwaited {
  view::StationRef station;
  friend bool operator==(const GaugeAwaited&, const GaugeAwaited&) = default;
};
/// Its data are in memory, and its line is being made.
struct GaugeInMemory {
  view::StationRef station;
  friend bool operator==(const GaugeInMemory&, const GaugeInMemory&) = default;
};
/// It has no data of the run's time, and no other one near has any.
struct GaugeWithoutData {
  view::StationRef station;
  friend bool operator==(const GaugeWithoutData&,
                         const GaugeWithoutData&) = default;
};
/// Its data did not come.
struct GaugeUnanswered {
  view::StationRef station;
  Unanswered why;
  friend bool operator==(const GaugeUnanswered&,
                         const GaugeUnanswered&) = default;
};
/// It has data, and none of the run's time: the station that the user chose, or
/// the nearest where nothing near has any.
struct GaugeOfAnotherTime {
  view::StationRef station;
  friend bool operator==(const GaugeOfAnotherTime&,
                         const GaugeOfAnotherTime&) = default;
};
/// Its data are here, and no line could be made of them: the memory ran out.
struct GaugeNotDrawn {
  view::StationRef station;
  friend bool operator==(const GaugeNotDrawn&, const GaugeNotDrawn&) = default;
};
/// Its line is on the chart.
struct GaugeShown {
  view::StationRef station;
  friend bool operator==(const GaugeShown&, const GaugeShown&) = default;
};
/// Why no gauge's line stands beside a run's station, or that one does.
using GaugeStatus =
    std::variant<NothingToCompare, ListsAwaited, NoGaugeNear, ChosenGaugeGone,
                 GaugeAwaited, GaugeInMemory, GaugeWithoutData, GaugeUnanswered,
                 GaugeOfAnotherTime, GaugeNotDrawn, GaugeShown>;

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
///   other units, or moved by the user stays until then, and there are no
///   lines() meanwhile: nobody sees two units on one axis.
/// - A layer's name, color and line style are put on in lines(), so another one
///   makes no series again; linesChanged() does not tell of it.
///
/// GUI thread. Its signals can come inside show(), set_units() and refresh().
class ModelComparison : public QObject {
  Q_OBJECT

 public:
  /// The most runs on a chart, the shown one included: the first in the layers'
  /// order.
  static constexpr std::size_t max_runs = 6;

  /// Each must outlive the object. Of the query it takes the datum that the
  /// user picked last, when something else has it ask a gauge: while a run is
  /// shown there is no datum menu to pick another from.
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

  /// The lines whose series are there and have a value in the subject's span,
  /// in the order they are drawn: the gauge's first. nullopt while newer series
  /// of a line are being made: linesChanged() comes then.
  [[nodiscard]] std::optional<std::vector<ChartSeries>> lines() const;

  /// All that stands beside, whether its series are there or not: the gauge
  /// first, then every run, also those that lines() has no room for.
  [[nodiscard]] const std::vector<Beside>& beside() const noexcept {
    return beside_;
  }
  /// The pair of the run's station that is shown; nullopt for any other
  /// station.
  [[nodiscard]] const std::optional<view::Pairing>& pairing() const noexcept {
    return pairing_;
  }
  [[nodiscard]] const GaugeStatus& gauge() const noexcept { return gauge_; }
  /// Whether the gauge of the run that is shown is there, or on its way.
  [[nodiscard]] bool gauge_stands() const noexcept;
  /// What the gauge's network was asked for and has answered. A gauge of the
  /// user's own file is never asked: NotAsked.
  [[nodiscard]] const PairState& gauge_data() const noexcept {
    return pair_.state();
  }
  /// The gauge's answer that its line is made of; null without one.
  [[nodiscard]] const FetchedArrival* gauge_arrival() const noexcept {
    return pair_.arrival();
  }
  [[nodiscard]] std::optional<FetchProgress> progress() const {
    return pair_.progress();
  }

  /// Whether refresh() asks for something: the shown run's gauge, or one that
  /// had no data when it was asked.
  [[nodiscard]] bool can_refresh() const;
  /// Asks the network. Where a gauge had no data, all those that had none are
  /// asked again, one after the other as before.
  void refresh();
  /// Stops the gauge's fetch.
  void cancel();

 Q_SIGNALS:
  /// lines() are others, and there are some or none, but not nullopt.
  void linesChanged();
  /// pairing(), gauge(), gauge_data() or progress() changed.
  void stateChanged();

 private:
  /// Works out what stands beside, again while that changes what it is made of.
  void update();
  void work_out();
  /// The shown station of a run, which pairing_ is of; null without one.
  [[nodiscard]] const view::ProjectStationRef* paired_run() const;
  /// Asks the gauge that pairing_ names for its data.
  void ask_gauge();
  /// What is to be asked of the gauge of `paired`; nullopt for a station in
  /// memory.
  [[nodiscard]] std::optional<PairQuestion> question_of(
      const view::Paired& paired) const;
  /// What is to stand beside the shown station, without its series.
  [[nodiscard]] std::vector<Beside> wanted() const;
  [[nodiscard]] std::vector<Beside> runs_beside(
      const view::StationRef& observed, const core::QuantityId& quantity) const;
  /// The derivation of a layer's station; nullopt when it is gone.
  [[nodiscard]] std::optional<Derivation> of_layer(
      const view::ProjectStationRef& station) const;
  [[nodiscard]] std::optional<Beside> of_file(
      const view::ProjectStationRef& station) const;
  [[nodiscard]] std::optional<Beside> of_network() const;
  /// `next` in place of beside_, with the series that are there already.
  void take(std::vector<Beside> next);
  void derive(const Beside& beside);
  void on_derived(const view::StationRef& station, const Derivation& of,
                  std::shared_ptr<const view::DisplayedSeries> series);
  /// Newer series of a line that is shown are being made.
  [[nodiscard]] bool settling() const;
  /// Tells of what changed since it was called last; of lines once they have
  /// settled.
  void tell();
  /// The lines of `beside`, those with a value in the span.
  [[nodiscard]] std::vector<ChartSeries> lines_of(const Beside& beside) const;

  [[nodiscard]] GaugeStatus status_now() const;
  /// Of a partner whose series are asked for, here or in memory.
  [[nodiscard]] GaugeStatus status_of(const view::Paired& paired) const;
  /// Of the gauge at `station`, by what came of its series.
  [[nodiscard]] GaugeStatus drawn_status(const view::StationRef& station) const;
  /// Where nothing near is a partner: the nearest that has data of other times.
  [[nodiscard]] std::optional<view::StationRef> nearest_of_another_time() const;
  /// Where no gauge near has data: the one that would be the pair, had it not
  /// been found without them.
  [[nodiscard]] std::optional<view::StationRef> gauge_without_data() const;
  /// The answers of a refresh have come, or none is under way.
  void end_renewal();

  RunPairs* pairs_;
  const ProjectLayerListModel* layers_;
  const Query* query_;
  SavedAnswers* saved_;
  std::optional<ComparisonSubject> subject_;
  core::UnitSystem units_ = core::UnitSystem::metric;
  std::optional<view::Pairing> pairing_;
  std::vector<Beside> beside_;
  GaugeStatus gauge_;
  bool updating_ = false;
  bool again_ = false;
  // What tell() has not told yet.
  bool state_changed_ = false;
  bool lines_changed_ = false;
  /// renew from refresh() until a gauge has answered with data, or none is left
  /// to ask.
  providers::CacheUse cache_ = providers::CacheUse::read;
  PairFetch pair_;
};

}  // namespace mov::app
