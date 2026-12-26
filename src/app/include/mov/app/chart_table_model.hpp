// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariant>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/view/value_axis.hpp"

namespace mov::app {

class Chart;

/// A column of the table: a shown series. As ReadoutListModel's rows have
/// `label`, `swatch`, `letter` and `predicted`.
struct ChartTableColumn {
  Q_GADGET
  Q_PROPERTY(QString label MEMBER label FINAL)
  /// "m above MLLW", "m"; empty without a unit.
  Q_PROPERTY(QString unit MEMBER unit FINAL)
  Q_PROPERTY(int swatch MEMBER swatch FINAL)
  Q_PROPERTY(QString letter MEMBER letter FINAL)
  Q_PROPERTY(bool predicted MEMBER predicted FINAL)

 public:
  QString label;
  QString unit;
  int swatch = 0;
  QString letter;
  bool predicted = false;

  friend bool operator==(const ChartTableColumn&,
                         const ChartTableColumn&) = default;
};

/// What a series has at a row's time.
struct ChartTableCell {
  Q_GADGET
  /// "0.589", "Missing", "Dry", or "—": no sample at that time, or none that
  /// could have been observed yet (sample_state).
  Q_PROPERTY(QString text MEMBER text FINAL)
  /// A ReadoutListModel::State.
  Q_PROPERTY(int valueState MEMBER state FINAL)

 public:
  QString text;
  int state = 0;

  friend bool operator==(const ChartTableCell&,
                         const ChartTableCell&) = default;
};

/// The samples of a chart's window as a table (docs/chart-design.md §7.2): a
/// column per shown series, a row per time that any of them has a sample at.
/// Every sample counts, the Missing rows that the chart's line runs across
/// too. A value has the digits of its series (view::ShownSeries::notation),
/// and a time its year when the chart's span needs it: neither depends on the
/// window or on what else is shown.
///
/// The rows' times are merged on the pool, anew for another window, visibility
/// or content. Until they come the table stays as it was, or as it was a moment
/// ago while the window goes on moving; but other content empties it at once,
/// and a merge that fails leaves no rows and says so (`emptyText`).
///
/// Rows come and go at the end and the others change what they show: there is
/// no reset, so a view keeps its delegates. It keeps its place in the times by
/// timesAboutToChange and timesChanged. A cell is looked up when it is asked
/// for, so the rows cost their times and no more.
///
/// GUI thread. Made by the view that shows it: no table, no merging.
/// Registered as `ChartTableModel`.
class ChartTableModel : public QAbstractListModel {
  Q_OBJECT
  Q_MOC_INCLUDE("mov/app/chart.hpp")
  Q_PROPERTY(mov::app::Chart* chart READ chart WRITE setChart NOTIFY
                 chartChanged FINAL)
  Q_PROPERTY(QList<mov::app::ChartTableColumn> columns READ columns NOTIFY
                 columnsChanged FINAL)
  /// Why there are no rows, in words; empty while there are some, and while the
  /// first ones of a content are awaited.
  Q_PROPERTY(QString emptyText READ emptyText NOTIFY emptyTextChanged FINAL)

 public:
  enum Role : int {
    /// "Dec 21, 20:54 CST", with the year where the span needs it. QML's name
    /// is
    /// `timeText`.
    TimeRole = Qt::UserRole,
    /// A QList<ChartTableCell>, one per column.
    CellsRole,
    /// The row in a sentence: "Dec 21, 20:54 CST: Observed 0.589 m, Predicted
    /// missing".
    SpokenRole,
  };

  /// core::merged_times, or a test's.
  using Merge =
      core::TimeAxis (*)(std::span<const std::span<const core::Time>>);

  explicit ChartTableModel(QObject* parent = nullptr);
  explicit ChartTableModel(Merge merge_times, QObject* parent = nullptr);
  ChartTableModel(const ChartTableModel&) = delete;
  ChartTableModel& operator=(const ChartTableModel&) = delete;
  ChartTableModel(ChartTableModel&&) = delete;
  ChartTableModel& operator=(ChartTableModel&&) = delete;
  ~ChartTableModel() override;

  [[nodiscard]] Chart* chart() const noexcept { return chart_; }
  void setChart(Chart* chart);
  [[nodiscard]] const QList<ChartTableColumn>& columns() const noexcept {
    return table_.heads;
  }
  [[nodiscard]] const QString& emptyText() const noexcept {
    return empty_text_;
  }

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

  /// The time of a row in milliseconds since the epoch, as QML has numbers; NaN
  /// for no row. With rowFrom a view keeps its place when the rows change.
  [[nodiscard]] Q_INVOKABLE double timeAt(int row) const;
  /// The first row at or after `at`, or the last one when all are before it;
  /// the first for NaN, -1 without rows.
  [[nodiscard]] Q_INVOKABLE int rowFrom(double at) const;

 Q_SIGNALS:
  void chartChanged();
  void columnsChanged();
  void emptyTextChanged();
  /// Around a change of the rows' times, all of whose other signals come
  /// between the two.
  void timesAboutToChange();
  void timesChanged();

 private:
  /// A shown series of the chart's content.
  struct Column {
    std::size_t series;
    view::LabelNotation notation;
  };
  /// What one merge is to show.
  struct Table {
    std::vector<Column> columns;
    /// One per column.
    QList<ChartTableColumn> heads;
    core::TimeAxis times;
  };

  /// Merges the times for the chart as it is now. One merge at a time: while
  /// one is under way this waits for it and then goes on with what the chart is
  /// by then, so a pan does not fill the pool.
  void merge();
  void show_merged(Table next,
                   std::expected<core::TimeAxis, fetch::Thrown> times);
  /// Shows `next`, made from the content that the chart has, and `empty_text`
  /// where it has no rows.
  void show(Table next, const QString& empty_text);
  /// table_ becomes `next`; rows come and go at the end, and no other is said
  /// to have changed.
  void replace_table(Table next);
  /// No rows until the next merge, and none of an earlier one.
  void drop_rows();
  /// The columns of `chart`, and no times yet.
  [[nodiscard]] static Table table_of(const Chart& chart);
  void say_rows_changed(const QList<int>& roles);
  [[nodiscard]] QList<ChartTableCell> cells(const Chart& chart,
                                            core::Time at) const;
  [[nodiscard]] static QString time_text(const Chart& chart, core::Time at);
  [[nodiscard]] QString spoken(const Chart& chart, core::Time at) const;

  QPointer<Chart> chart_;
  Merge merge_times_;
  Table table_;
  QString empty_text_;
  bool merging_ = false;
  /// Something was changed while a merge was under way.
  bool again_ = false;
  /// Of the shown series of the content: a merge of others is not shown.
  std::uint64_t series_key_ = 0;
};

}  // namespace mov::app
