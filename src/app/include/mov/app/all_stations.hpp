// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <span>

#include "mov/app/all_stations_job.hpp"
#include "mov/app/all_stations_plan.hpp"
#include "mov/app/all_stations_rows.hpp"
#include "mov/app/all_stations_table.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/estimate.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

class DisplaySetting;
class FileSaver;
class Query;
class RunPairs;
class Selection;

/// "Compare all stations" of a run: a dialog with the time to compare, the job
/// (AllStationsJob) and the table of what came of it.
///
/// Opening it asks no network: it says how many requests the comparison takes,
/// and start() sends them. What came stays when the dialog closes, so that a
/// user can look at a station and come back; it goes with its run, and with
/// the session.
///
/// Whatever gives other pairs, other values or other questions ends the job and
/// empties the table: the plan is made again on the pool, one at a time,
/// whenever RunPairs or the picked datum change. What gauges turned out to lack
/// is the job's own knowledge: a gauge that Details finds without data does not
/// empty the table. Other units and another zone word it anew, with no work.
///
/// Registered for QML by ui as the uncreatable type `AllStations`. GUI thread.
/// Not final: QML's registration derives from it.
class AllStations : public QObject {
  Q_OBJECT
  /// The dialog is open. It closes by itself when its run goes.
  Q_PROPERTY(bool active READ active NOTIFY activeChanged FINAL)
  /// "Fine mesh · All stations".
  Q_PROPERTY(QString title READ title NOTIFY changed FINAL)
  /// "Water level · 13 of 112 stations have a gauge within 100 m · on NAVD88".
  Q_PROPERTY(QString subtitle READ subtitle NOTIFY changed FINAL)
  Q_PROPERTY(mov::app::AllStationsTable* table READ table CONSTANT FINAL)
  /// What stands in the place of an empty table; empty where it has rows.
  Q_PROPERTY(QString emptyText READ emptyText NOTIFY changed FINAL)

  /// The time to compare, as its two fields have it: the run's until the user
  /// types another. A problem is why a field cannot be used; empty for none.
  Q_PROPERTY(
      QString fromText READ fromText WRITE setFromText NOTIFY changed FINAL)
  Q_PROPERTY(QString toText READ toText WRITE setToText NOTIFY changed FINAL)
  Q_PROPERTY(QString fromProblem READ fromProblem NOTIFY changed FINAL)
  Q_PROPERTY(QString toProblem READ toProblem NOTIFY changed FINAL)
  /// The zone of the two: "UTC", "CST".
  Q_PROPERTY(QString zone READ zone NOTIFY changed FINAL)

  /// "1,200 downloads, about 4 min": what start() would send at least, and how
  /// long that takes, from a minute on. Empty while the job runs, and where
  /// there is nothing to compare.
  Q_PROPERTY(QString downloadsText READ downloadsText NOTIFY changed FINAL)
  Q_PROPERTY(bool canStart READ canStart NOTIFY changed FINAL)
  /// What start() does, for its button: "Compare"; "Try 2 again", of those that
  /// failed, where all others are done; "Compare again"; or "Download again",
  /// where nothing is left and the gauges would be asked anew.
  Q_PROPERTY(QString startText READ startText NOTIFY changed FINAL)
  /// There is something left to compare, or to try again.
  Q_PROPERTY(bool hasWork READ hasWork NOTIFY changed FINAL)
  /// Some stations have numbers.
  Q_PROPERTY(bool compared READ compared NOTIFY changed FINAL)
  Q_PROPERTY(bool running READ running NOTIFY changed FINAL)
  /// Of the running job, 0 to 1.
  Q_PROPERTY(double progress READ progress NOTIFY changed FINAL)
  /// "10 of 13 stations compared"; while it runs, how far it is.
  Q_PROPERTY(QString statusText READ statusText NOTIFY changed FINAL)
  /// The job has ended by itself, and some stations have numbers.
  Q_PROPERTY(bool finished READ finished NOTIFY changed FINAL)
  Q_PROPERTY(bool canExport READ canExport NOTIFY changed FINAL)

 public:
  /// Each must outlive the object.
  struct Services {
    RunPairs& pairs;
    Query& query;
    const DisplaySetting& display;
    Selection& selection;
    SavedAnswers& saved;
    FileSaver& saver;
    StationSources stations;
    FetchProviders providers;
    const Clock& clock;
    TimerSource& timers;
  };

  explicit AllStations(const Services& services, QObject* parent = nullptr);
  AllStations(const AllStations&) = delete;
  AllStations& operator=(const AllStations&) = delete;
  AllStations(AllStations&&) = delete;
  AllStations& operator=(AllStations&&) = delete;
  ~AllStations() override;

  /// Opens the dialog on a run; nothing for a layer that is none.
  Q_INVOKABLE void open(const mov::app::LayerKey& run);
  /// Closes it, which ends the job.
  Q_INVOKABLE void close();
  Q_INVOKABLE void start();
  /// Ends the job: what is compared stays.
  Q_INVOKABLE void cancel();

  /// The days of the two fields, as the calendar counts them; undefined while
  /// one holds no time. And each on another day, at its time.
  Q_INVOKABLE [[nodiscard]] QVariant fromDay() const;
  Q_INVOKABLE [[nodiscard]] QVariant toDay() const;
  Q_INVOKABLE void setFromDay(int day);
  Q_INVOKABLE void setToDay(int day);
  Q_INVOKABLE [[nodiscard]] int today() const;

  /// Selects the station of `row`, which the map flies to.
  Q_INVOKABLE void select(int row);
  /// Does what the button beside the reason of `row` says.
  Q_INVOKABLE void takeWayOut(int row);
  /// Proposes the table as a CSV, in the order shown (io::write_skill_csv).
  /// Empty, with nothing taken, where canExport() is false, and unless the
  /// saver is idle.
  Q_INVOKABLE [[nodiscard]] QUrl proposeStatistics();

  [[nodiscard]] bool active() const noexcept { return active_; }
  [[nodiscard]] QString title() const;
  [[nodiscard]] QString subtitle() const;
  [[nodiscard]] AllStationsTable* table() noexcept { return &table_; }
  [[nodiscard]] QString emptyText() const;
  [[nodiscard]] QString fromText() const { return from_.text; }
  [[nodiscard]] QString toText() const { return to_.text; }
  void setFromText(const QString& text);
  void setToText(const QString& text);
  [[nodiscard]] QString fromProblem() const { return from_.problem; }
  [[nodiscard]] QString toProblem() const { return to_.problem; }
  [[nodiscard]] QString zone() const;
  [[nodiscard]] QString downloadsText() const;
  [[nodiscard]] bool canStart() const;
  [[nodiscard]] QString startText() const;
  [[nodiscard]] bool hasWork() const noexcept { return due_.stations > 0; }
  [[nodiscard]] bool compared() const noexcept { return compared_ > 0; }
  [[nodiscard]] bool running() const noexcept { return job_.running(); }
  [[nodiscard]] double progress() const;
  [[nodiscard]] QString statusText() const;
  [[nodiscard]] bool finished() const;
  [[nodiscard]] bool canExport() const;

 Q_SIGNALS:
  void activeChanged();
  void changed();
  /// The dialog that shifts a layer, or that states its units, is wanted.
  void shiftRequested(const mov::app::LayerKey& layer);
  void unitsRequested(const mov::app::LayerKey& layer);

 private:
  /// One of the two fields.
  struct Bound {
    QString text{};
    QString problem{};
    /// The user has written in it: then its text stays as it is.
    bool is_typed = false;
    /// What the user typed; nullopt for the run's own, or no time.
    std::optional<core::Time> own{};
  };

  /// What the fields ask for.
  [[nodiscard]] TimeToCompare time() const {
    return {.from = from_.own, .to = to_.own};
  }
  /// The run's first and last time, as a field has them when nothing is typed.
  [[nodiscard]] std::optional<core::Time> own_time(const Bound& bound) const;
  void type(Bound& bound, const QString& text);
  void set_day(Bound& bound, int day);
  [[nodiscard]] QVariant day_of(const Bound& bound) const;
  /// Words the fields that the user left alone.
  void word_times();
  void check_times();
  [[nodiscard]] bool has_problem() const;


  /// What is to compare now: of the run that is shown with what its gauges
  /// turned out to lack.
  [[nodiscard]] AllStationsAsked asked_now() const;
  /// By pointer, since to move a plan can throw on Windows. Null where there is
  /// no such run any more, or it has nothing to compare.
  using Planned =
      std::expected<std::unique_ptr<AllStationsPlan>, fetch::Thrown>;
  /// The plan of `asked`; that of `same_pairs` over another time where that is
  /// not null.
  [[nodiscard]] static QFuture<Planned> plan_on_pool(
      AllStationsAsked asked, std::unique_ptr<AllStationsPlan> same_pairs);
  /// Has the plan made again; while one is being made, once it is done.
  void plan();
  void on_planned(AllStationsAsked asked, Planned planned);
  void on_inputs();
  void on_news();
  void show_rows(std::span<const std::size_t> places);
  /// All rows in the words of the display as it is, each where it is.
  void word_rows();
  /// Another zone or other units.
  void on_display();
  void on_name();
  void forget();
  void set_active(bool active);
  void show_all();
  /// Counts anew what is asked and what has numbers.
  void tell();
  /// Of the plan that is shown.
  [[nodiscard]] RowContext context() const;
  [[nodiscard]] PairRow row_at(std::size_t place, const RowContext& in) const;
  [[nodiscard]] QString run_name() const;
  /// What start() is for.
  [[nodiscard]] AllStationsJob::Scope scope() const noexcept {
    return hasWork() ? AllStationsJob::Scope::due : AllStationsJob::Scope::anew;
  }

  Services services_;
  AllStationsJob job_;
  AllStationsTable table_;
  bool active_ = false;
  std::optional<view::LayerId> run_;
  Bound from_;
  Bound to_;
  /// A plan is being made, and it is out of date already.
  bool planning_ = false;
  bool plan_again_ = false;
  /// The plan is made to ask all gauges anew, those without data too.
  bool anew_ = false;
  fetch::RequestsByHost requests_{};
  AllStationsJob::Due due_;
  std::size_t compared_ = 0;
  /// Of context(), which refers to it.
  QString name_;
};

}  // namespace mov::app
