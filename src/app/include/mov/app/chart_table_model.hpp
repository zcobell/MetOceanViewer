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
#include <memory>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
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
  /// "0.589", "Missing", "Dry", or "—" without a sample at that time.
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
/// too.
///
/// The rows' times are merged on the pool, anew for another window, visibility
/// or content; the table stays as it was until they come, but for other
/// content, which empties it at once. The same times keep their rows: there is
/// no reset, and a view stays where it is. A cell is looked up when it is asked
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
  /// The rows have come for the chart's content: that there are none is
  /// known, too.
  Q_PROPERTY(bool ready READ ready NOTIFY readyChanged FINAL)

 public:
  enum Role : int {
    /// "Dec 21, 20:54 CST", with the year where the window needs it. QML's name
    /// is `timeText`.
    TimeRole = Qt::UserRole,
    /// A QList<ChartTableCell>, one per column.
    CellsRole,
    /// The row in a sentence: "Dec 21, 20:54 CST: Observed 0.589 m, Predicted
    /// missing".
    SpokenRole,
  };

  explicit ChartTableModel(QObject* parent = nullptr);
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
  [[nodiscard]] bool ready() const noexcept { return ready_; }

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 Q_SIGNALS:
  void chartChanged();
  void columnsChanged();
  void readyChanged();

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
    bool names_year = false;
  };

  /// Merges the times for the chart as it is now. One merge at a time: while
  /// one is under way this waits for it, drops its rows and goes on with what
  /// the chart is then, so a pan does not fill the pool.
  void merge();
  /// Shows `next`, made from the content that the chart has.
  void show(Table next, bool ready);
  /// No rows until the next merge, and none of an earlier one.
  void drop_rows();
  /// The columns of `chart` over `window`, and no times yet.
  [[nodiscard]] static Table table_over(const Chart& chart,
                                        core::TimeRange window);
  void say_rows_changed(const QList<int>& roles);
  [[nodiscard]] QList<ChartTableCell> cells(const Chart& chart,
                                            core::Time at) const;
  [[nodiscard]] QString time_text(const Chart& chart, core::Time at) const;
  [[nodiscard]] QString spoken(const Chart& chart, core::Time at) const;

  QPointer<Chart> chart_;
  Table table_;
  bool ready_ = false;
  bool merging_ = false;
  /// Of the last merge asked for: the only one whose times are shown.
  std::uint64_t merge_key_ = 0;
};

}  // namespace mov::app
