// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/comparison_models.hpp"
#include "mov/app/comparison_reason.hpp"
#include "mov/app/comparison_words.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/displayed.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/model_comparison.hpp"
#include "mov/app/pair_picker.hpp"
#include "mov/app/query.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/run_statistics.hpp"
#include "mov/app/series_list_model.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// "Model comparison" in the Details card: the measures of each run beside the
/// gauge that is shown, or of the run that is shown and the others at its
/// gauge; or why there are none, and what helps.
///
/// It follows Details and ModelComparison and tells neither anything, but for
/// what the user asks of it: another pair, another datum, another time. What it
/// says is worked out anew whenever one of them changes, and the numbers on the
/// pool, once for each StatisticsSubject. While newer ones are on their way
/// those shown stay if they are of the same stations, and every text beside
/// them says what they are of; else the rows wait, in the places that they will
/// have.
///
/// It also keeps the time that the statistics in Details are of, for a station
/// without runs too: the chart's whole time, or the window shown (`ofWindow`),
/// then once it has been still for settle_time. `tiles` are the shown station's
/// in that time.
///
/// Registered for QML by ui as the uncreatable type `ComparisonCard`. GUI
/// thread. Not final: QML's registration derives from it.
class ComparisonCard : public QObject {
  Q_OBJECT
  /// There is something to say of runs and gauges here.
  Q_PROPERTY(bool shown READ shown NOTIFY changed FINAL)
  /// It is a table, in the tiles' place; else only `reason`.
  Q_PROPERTY(bool hasRuns READ hasRuns NOTIFY changed FINAL)
  Q_PROPERTY(mov::app::RunRowListModel* runs READ runs CONSTANT FINAL)
  /// The places of the runs' lines among the chart's series: their chips are
  /// the table's.
  Q_PROPERTY(QList<int> lines READ lines NOTIFY changed FINAL)
  /// "43 m away · on NAVD88"; what the pair's button says without one, "Choose
  /// a gauge".
  Q_PROPERTY(QString pairText READ pairText NOTIFY changed FINAL)
  /// Why there is no table, and the button that helps; each can be empty.
  Q_PROPERTY(QString reason READ reason NOTIFY changed FINAL)
  Q_PROPERTY(QString wayOut READ wayOut NOTIFY changed FINAL)
  /// The highest values observed and predicted, in the time compared.
  Q_PROPERTY(mov::app::StatListModel* highest READ highest CONSTANT FINAL)
  /// What a withheld peak leaves open: "Observations stop Sep 16, 05:36, ...".
  Q_PROPERTY(QString note READ note NOTIFY changed FINAL)
  /// The highest values and the note in one text, for where they have no room.
  Q_PROPERTY(QString details READ details NOTIFY changed FINAL)

  // "All measures".
  Q_PROPERTY(mov::app::MeasureListModel* measures READ measures CONSTANT FINAL)
  /// "Pensacola 8729840 · m above NAVD88 · Sep 12 – 18, 2004".
  Q_PROPERTY(QString subtitle READ subtitle NOTIFY changed FINAL)
  /// The gauge's name.
  Q_PROPERTY(QString gaugeName READ gaugeName NOTIFY changed FINAL)
  /// Each run is measured at the times that all of them have. A look at the
  /// comparison with one gauge: with another it is off again.
  Q_PROPERTY(
      bool sameTimes READ sameTimes WRITE setSameTimes NOTIFY changed FINAL)
  /// The switch's name, "Same times for both runs"; empty where fewer than two
  /// runs have measures of their own, since it changes nothing then.
  Q_PROPERTY(QString sameTimesText READ sameTimesText NOTIFY changed FINAL)

  // The time.
  Q_PROPERTY(bool ofWindow READ ofWindow WRITE setOfWindow NOTIFY changed FINAL)
  /// What the numbers on the screen are of, where that is not all that there
  /// is: "In the window: Sep 15, 06:00 – 18:00", "At the times that both runs
  /// have".
  Q_PROPERTY(QString timeText READ timeText NOTIFY changed FINAL)
  /// The shown station's tiles, of the window where timeText says so.
  Q_PROPERTY(mov::app::StatListModel* tiles READ tiles NOTIFY changed FINAL)

  Q_PROPERTY(mov::app::PairPicker* pairs READ pairs CONSTANT FINAL)

 public:
  /// How long the window is still before its statistics are worked out.
  static constexpr std::chrono::milliseconds settle_time{300};

  /// Each must outlive the object.
  struct Sources {
    Details& details;
    ModelComparison& comparison;
    RunPairs& pairs;
    Query& query;
    const DisplaySetting& display;
    StationSources stations;
  };
  ComparisonCard(Sources sources, const Clock& clock, TimerSource& timers,
                 QObject* parent = nullptr);
  ComparisonCard(const ComparisonCard&) = delete;
  ComparisonCard& operator=(const ComparisonCard&) = delete;
  ComparisonCard(ComparisonCard&&) = delete;
  ComparisonCard& operator=(ComparisonCard&&) = delete;
  ~ComparisonCard() override;

  /// Does what the button of `run`'s row says, or that of `reason` for -1.
  Q_INVOKABLE void takeWayOut(int run);

  [[nodiscard]] bool shown() const noexcept {
    return said_.table or not said_.reason.isEmpty();
  }
  [[nodiscard]] bool hasRuns() const noexcept { return said_.table; }
  [[nodiscard]] RunRowListModel* runs() noexcept { return &runs_; }
  [[nodiscard]] QList<int> lines() const { return said_.lines; }
  [[nodiscard]] QString pairText() const { return said_.pair; }
  [[nodiscard]] QString reason() const { return said_.reason; }
  [[nodiscard]] QString wayOut() const { return said_.way_out; }
  [[nodiscard]] StatListModel* highest() noexcept { return &highest_; }
  [[nodiscard]] QString note() const { return said_.note; }
  [[nodiscard]] QString details() const { return said_.details; }
  [[nodiscard]] MeasureListModel* measures() noexcept { return &measures_; }
  [[nodiscard]] QString subtitle() const { return said_.subtitle; }
  [[nodiscard]] QString gaugeName() const { return said_.gauge; }
  [[nodiscard]] bool sameTimes() const noexcept { return same_times_; }
  void setSameTimes(bool same);
  [[nodiscard]] QString sameTimesText() const { return said_.same_times_text; }
  [[nodiscard]] bool ofWindow() const noexcept { return of_window_; }
  void setOfWindow(bool window);
  [[nodiscard]] QString timeText() const { return said_.time; }
  [[nodiscard]] StatListModel* tiles() noexcept {
    return said_.window_tiles ? &window_tiles_ : details_->stats();
  }
  [[nodiscard]] PairPicker* pairs() noexcept { return &picker_; }

  /// The numbers of the table as they are on the screen, with what they are of.
  /// What it refers to is the card's, until the next event.
  struct OnScreen {
    struct Run {
      StationFacts station;
      core::Length distance;
      const ComparedSeries& series;
      const view::Comparison& comparison;
      /// For a file, with its days in UTC: why it has no measures, or what is
      /// to say of its peak (comparison_words::peak_remark). Else empty.
      QString remark;
    };
    StationFacts gauge;
    const StatisticsSubject::AtGauge& at;
    /// The whole time, or the window.
    core::TimeRange within;
    /// Each run is measured at the times that all have.
    bool at_common_times;
    std::vector<Run> runs;
  };
  /// nullopt without a table, and while its first numbers are made or where
  /// they could not be.
  [[nodiscard]] std::optional<OnScreen> on_screen() const;

  /// The numbers on the screen are those of what is compared now: for tests.
  [[nodiscard]] bool is_settled() const;

 Q_SIGNALS:
  void changed();
  /// The dialog that states what `layer`'s file leaves out is wanted, or the
  /// one that shifts it.
  void unitsRequested(mov::app::LayerKey layer);
  void shiftRequested(mov::app::LayerKey layer);

 private:
  /// A run of the table.
  struct Run {
    view::ProjectStationRef station;
    view::ComparedWith against;
    core::Length distance;
    /// Null while they are being made, and where they could not be.
    std::shared_ptr<const view::DisplayedSeries> series;
    bool made;
  };
  /// Who stands in the table: a gauge, and the runs beside it.
  struct Table {
    view::StationRef gauge;
    /// It is the station that is shown; else a run's is.
    bool gauge_is_shown;
    /// Null while they are on their way.
    std::shared_ptr<const view::DisplayedSeries> series;
    core::QuantityId quantity;
    std::vector<Run> runs;
  };
  /// Whose statistics they are: those of the same stations stay on the screen
  /// while newer ones are made.
  struct Key {
    struct AtGauge {
      view::StationRef gauge;
      core::QuantityId quantity;
      std::vector<std::pair<view::ProjectStationRef, view::ComparedWith>> runs;
      friend bool operator==(const AtGauge&, const AtGauge&) = default;
    };
    view::StationRef shown;
    /// nullopt without a table.
    std::optional<AtGauge> compared;
    friend bool operator==(const Key&, const Key&) = default;
  };
  /// The numbers on the screen.
  struct Numbers {
    Key of;
    StatisticsSubject subject;
    StatisticsResult result;
  };
  /// The texts that are no model's.
  struct Said {
    bool table = false;
    QList<int> lines{};
    QString pair{};
    QString reason{};
    QString way_out{};
    QString note{};
    QString details{};
    QString subtitle{};
    QString gauge{};
    QString time{};
    bool window_tiles = false;
    bool of_window = false;
    bool same_times = false;
    QString same_times_text{};
    friend bool operator==(const Said&, const Said&) = default;
  };

  /// Works out everything again.
  void update();
  void work_out();
  /// Puts what is known on the models, and tells of it.
  void tell();
  /// Asks the pool for the statistics of `subject`, unless they are here or on
  /// their way.
  void ask(const Key& of, const StatisticsSubject& subject);
  /// The window has been still, or the content is another one.
  void take_window();
  void take(const WayOut& way);

  [[nodiscard]] const Ready* ready() const;
  /// What is compared of the shown station; nullopt without a chart, and where
  /// there is nothing to compare.
  [[nodiscard]] std::optional<ComparisonSubject> comparable() const;
  [[nodiscard]] std::optional<Table> table_of(
      const ComparisonSubject& subject) const;
  [[nodiscard]] std::optional<Reason> reason_without_table(
      const ComparisonSubject& subject) const;
  /// What the statistics are of; nullopt while that is not here, and where none
  /// are asked for.
  [[nodiscard]] std::optional<StatisticsSubject> subject_now() const;
  [[nodiscard]] Key key_now(const Ready& shown) const;
  /// The runs whose pair can be changed here.
  [[nodiscard]] std::vector<PairPicker::Run> runs_to_pair(
      const std::optional<ComparisonSubject>& subject) const;

  // Of the table, which is there; so are the numbers where they are asked for.
  [[nodiscard]] const Table& table() const;
  [[nodiscard]] const Numbers& numbers() const;
  [[nodiscard]] Said said_now() const;
  /// The row of `run`, and what its button does.
  [[nodiscard]] std::pair<RunRow, WayOut> row_of(std::size_t run) const;
  /// What is said of `run`, whose measures `compared` are.
  [[nodiscard]] comparison_words::MeasureTexts texts_of(
      std::size_t run, const view::Compared& compared) const;
  [[nodiscard]] Reason reason_of_row(std::size_t run,
                                     const view::NotCompared& why,
                                     const comparison_words::Times& in) const;
  /// The place of its line on the chart; -1 without one.
  [[nodiscard]] int line_of(const Run& run) const;
  [[nodiscard]] std::vector<MeasureRow> measure_rows() const;
  /// Of each run as sameTimes has it; none while there are no numbers.
  [[nodiscard]] std::span<const view::Comparison> comparisons() const;
  /// The gauge's series that `run` is compared with, as the numbers have it.
  [[nodiscard]] const view::ShownSeries* observed_by(std::size_t run) const;
  /// How many runs have measures at their own times.
  [[nodiscard]] std::ptrdiff_t measured_runs() const;
  /// The runs are measured at the times that all have, and there are several.
  [[nodiscard]] bool at_common_times() const;
  /// The numbers are here, and of a window.
  [[nodiscard]] bool of_a_window() const;
  [[nodiscard]] std::vector<StatText> highest_texts() const;
  [[nodiscard]] QString note_text() const;
  [[nodiscard]] QString range_text(const core::TimeRange& range) const;
  [[nodiscard]] QString time_text_now() const;
  [[nodiscard]] QString subtitle_text() const;
  [[nodiscard]] QString layer_name(view::LayerId layer) const;
  [[nodiscard]] comparison_words::Times times() const;

  Details* details_;
  ModelComparison* comparison_;
  RunPairs* pairs_;
  Query* query_;
  const DisplaySetting* display_;
  StationSources stations_;
  const Clock* clock_;

  std::optional<Table> table_;
  std::optional<Reason> reason_;
  /// What the buttons of the rows do.
  std::vector<WayOut> ways_;
  std::optional<Numbers> numbers_;
  /// What the task on the pool is about, and its number: a later one replaces
  /// it.
  std::optional<StatisticsSubject> under_way_;
  std::uint64_t asked_ = 0;

  bool same_times_ = false;
  /// The gauge that same_times_ was chosen for.
  std::optional<view::StationRef> looked_at_;
  bool of_window_ = false;
  /// The window that the statistics are of; nullopt for the whole time.
  std::optional<core::TimeRange> window_;
  std::unique_ptr<Timer> settled_;
  bool updating_ = false;
  bool again_ = false;

  Said said_;
  RunRowListModel runs_;
  MeasureListModel measures_;
  StatListModel highest_;
  StatListModel window_tiles_;
  PairPicker picker_;
};

}  // namespace mov::app
