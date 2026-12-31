// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

#include "mov/app/run_pairs.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/units.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::app {

/// Which gauge a run's station is compared with, to choose: every station
/// within the tolerance that has the quantity, with its distance, and "None";
/// the nearest farther away where there is none; and the one that the user
/// chose, wherever it is. With it the tolerance, and whether the run's water
/// level is compared with the predicted tide.
///
/// Beside a gauge there can be several runs: the choice is of the one that
/// `run` names. RunPairs keeps what is chosen.
///
/// It follows RunPairs and the names of the layers by itself; its owner tells
/// it the runs alone.
///
/// Registered for QML by ui as the uncreatable type `PairPicker`. GUI thread.
/// Not final: QML's registration derives from it.
class PairPicker : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(QStringList runNames READ runNames NOTIFY changed FINAL)
  Q_PROPERTY(int run READ run WRITE setRun NOTIFY changed FINAL)
  /// The row of what it is compared with; -1 where that is not in the list.
  Q_PROPERTY(int chosen READ chosen NOTIFY changed FINAL)
  /// In whole meters.
  Q_PROPERTY(int tolerance READ tolerance NOTIFY changed FINAL)
  /// The run has a water level, which the tide can be compared with.
  Q_PROPERTY(bool tideOffered READ tideOffered NOTIFY changed FINAL)
  Q_PROPERTY(bool againstTide READ againstTide WRITE setAgainstTide NOTIFY
                 changed FINAL)

 public:
  enum Role : int {
    /// The station's name, or "None".
    LabelRole = Qt::UserRole + 1,
    /// "43 m · NOAA CO-OPS · has NAVD88".
    DetailRole,
    ChosenRole,
    /// It is "None".
    NoneRole,
  };

  /// A run's station that can be paired, and its layer's name.
  struct Run {
    view::ProjectStationRef station;
    QString name;
    friend bool operator==(const Run&, const Run&) = default;
  };

  /// Each must outlive the object.
  PairPicker(RunPairs& pairs, StationSources stations,
             QObject* parent = nullptr);
  PairPicker(const PairPicker&) = delete;
  PairPicker& operator=(const PairPicker&) = delete;
  PairPicker(PairPicker&&) = delete;
  PairPicker& operator=(PairPicker&&) = delete;
  ~PairPicker() override;

  /// The choice is of `runs`, for `quantity`. The run chosen stays while it is
  /// among them.
  void set_runs(std::vector<Run> runs,
                std::optional<core::QuantityId> quantity);

  /// Compares the run with the station of `row`, or with none. The station that
  /// it would have by itself is no choice of the user's any more, but follows
  /// what is near.
  Q_INVOKABLE void choose(int row);
  /// Gives this session the tolerance that the user typed; what is none changes
  /// nothing.
  Q_INVOKABLE void typeTolerance(const QString& meters);

  [[nodiscard]] QStringList runNames() const;
  [[nodiscard]] int run() const noexcept;
  void setRun(int run);
  [[nodiscard]] int chosen() const noexcept;
  [[nodiscard]] int tolerance() const;
  [[nodiscard]] bool tideOffered() const;
  [[nodiscard]] bool againstTide() const;
  void setAgainstTide(bool tide);

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 Q_SIGNALS:
  /// The rows' choice or a property is another one.
  void changed();

 private:
  struct Row {
    /// nullopt: none.
    std::optional<view::StationRef> station;
    QString label;
    QString detail;
    bool chosen = false;
    friend bool operator==(const Row&, const Row&) = default;
  };
  /// What changed() tells of.
  struct Told {
    std::vector<Run> runs;
    std::optional<view::ProjectStationRef> run;
    int chosen;
    int tolerance;
    bool tide_offered;
    bool against_tide;
    friend bool operator==(const Told&, const Told&) = default;
  };

  /// Reads the pairs again, and the stations' names.
  void refresh();
  [[nodiscard]] Told told_now() const;
  [[nodiscard]] const Run* chosen_run() const;
  /// The stations to choose from, before "None".
  [[nodiscard]] std::vector<view::Nearby> stations(
      const Run& run, const core::QuantityId& quantity) const;
  [[nodiscard]] std::vector<Row> rows_now() const;
  [[nodiscard]] Row row_of(const view::Nearby& station,
                           const std::optional<view::Pairing>& pairing) const;

  RunPairs* pairs_;
  StationSources sources_;
  std::vector<Run> runs_;
  std::optional<core::QuantityId> quantity_;
  std::optional<view::ProjectStationRef> chosen_;
  std::vector<Row> rows_;
  std::optional<Told> told_;
};

}  // namespace mov::app
