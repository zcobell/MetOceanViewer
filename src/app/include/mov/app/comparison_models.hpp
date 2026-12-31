// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QString>
#include <QStringList>
#include <cstdint>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/view/line_style.hpp"

/// The list models of the comparison in Details: its table, a row a run, and
/// "All measures", a row a measure.
namespace mov::app {

/// A row of the comparison's table.
struct RunRow {
  /// The run's name, and its line's look on the chart.
  QString name{};
  ChartColor color{};
  view::LinePattern pattern = view::LinePattern::solid;
  /// The place of its line among the chart's series; -1 without one, as one
  /// past the most lines that the chart has room for.
  int line = -1;
  bool line_shown = false;
  /// "against the predicted tide"; empty against a measurement.
  QString against{};
  /// Its numbers are on their way.
  bool waiting = false;
  // Empty where `reason` is not.
  QString count{};
  QString bias{};
  QString rmse{};
  QString r_squared{};
  /// "−0.21 m" with "38 min late" under it, or "not observed".
  QString peak{};
  QString peak_timing{};
  bool peak_known = false;
  /// Why it has no numbers, and the button that helps; both empty otherwise,
  /// or the button's alone where nothing helps.
  QString reason{};
  QString way_out{};
  friend bool operator==(const RunRow&, const RunRow&) = default;
};

/// Registered for QML by ui as the uncreatable type `RunRowListModel`. GUI
/// thread. Not final: QML's registration derives from it.
class RunRowListModel : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)

 public:
  enum Role : int {
    NameRole = Qt::UserRole + 1,
    ColorRole,
    PatternRole,
    LineRole,
    LineShownRole,
    AgainstRole,
    WaitingRole,
    CountRole,
    BiasRole,
    RmseRole,
    RSquaredRole,
    PeakRole,
    PeakTimingRole,
    PeakKnownRole,
    ReasonRole,
    WayOutRole,
    /// The row in one sentence, for a screen reader.
    SentenceRole,
    /// Its measures in a line where the table has no room, or what stands in
    /// their place: "Bias +0.03 m · RMSE 0.07 m · R² 0.99".
    SummaryRole,
    /// "Peak −0.21 m, 38 min late"; empty without measures.
    PeakSummaryRole,
  };

  explicit RunRowListModel(QObject* parent = nullptr);
  RunRowListModel(const RunRowListModel&) = delete;
  RunRowListModel& operator=(const RunRowListModel&) = delete;
  RunRowListModel(RunRowListModel&&) = delete;
  RunRowListModel& operator=(RunRowListModel&&) = delete;
  ~RunRowListModel() override;

  /// Shows `rows`. As many as before keep their delegates, and with them the
  /// focus.
  void set(std::vector<RunRow> rows);
  [[nodiscard]] const std::vector<RunRow>& rows() const noexcept {
    return rows_;
  }
  [[nodiscard]] int count() const noexcept {
    return static_cast<int>(rows_.size());
  }

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 Q_SIGNALS:
  void countChanged();

 private:
  std::vector<RunRow> rows_;
};

/// A row of "All measures": a measure of every run.
struct MeasureRow {
  QString name;
  /// What it says, in a line.
  QString meaning;
  /// One for each run.
  QStringList values;
  /// Whether each is a value, and not the reason why there is none.
  QList<bool> known;
  friend bool operator==(const MeasureRow&, const MeasureRow&) = default;
};

/// Registered for QML by ui as the uncreatable type `MeasureListModel`. GUI
/// thread. Not final: QML's registration derives from it.
class MeasureListModel : public QAbstractListModel {
  Q_OBJECT
  Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)

 public:
  enum Role : int {
    NameRole = Qt::UserRole + 1,
    MeaningRole,
    ValuesRole,
    KnownRole,
  };

  explicit MeasureListModel(QObject* parent = nullptr);
  MeasureListModel(const MeasureListModel&) = delete;
  MeasureListModel& operator=(const MeasureListModel&) = delete;
  MeasureListModel(MeasureListModel&&) = delete;
  MeasureListModel& operator=(MeasureListModel&&) = delete;
  ~MeasureListModel() override;

  void set(std::vector<MeasureRow> rows);
  [[nodiscard]] const std::vector<MeasureRow>& rows() const noexcept {
    return rows_;
  }
  [[nodiscard]] int count() const noexcept {
    return static_cast<int>(rows_.size());
  }

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 Q_SIGNALS:
  void countChanged();

 private:
  std::vector<MeasureRow> rows_;
};

}  // namespace mov::app
