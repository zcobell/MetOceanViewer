// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QVariant>
#include <memory>
#include <optional>

#include "mov/app/chart_color.hpp"
#include "mov/app/displayed.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

class Chart;

/// A chart's series as rows (docs/gui-design.md §1.3): one each, in the
/// content's order, with its label, unit, datum, color and
/// visibility. The Details panel lists them as chips. It holds none of it: the
/// chart owns the series and their visibility (docs/chart-design.md K19), so
/// a chip, the legend and the lines cannot disagree. It is reset with every
/// new content. Registered for QML by ui as the uncreatable type
/// `SeriesListModel`. GUI thread. Not final: QML's registration derives from
/// it.
class SeriesListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role : int {
    /// full_label: "Observed", "Predicted", a product's label.
    LabelRole = Qt::UserRole + 1,
    /// The unit's symbol ("m"); empty without a unit.
    UnitRole,
    /// The vertical datum ("MLLW"); empty without one.
    DatumRole,
    /// The series' ChartColor; QML's role name is `seriesColor`.
    ColorRole,
    /// Whether the chart draws the series (the residual starts hidden);
    /// QML's role name is `shown`.
    VisibleRole,
    /// The view::LinePattern of its line and swatch (docs/chart-design.md
    /// §7.1); QML's role name is `linePattern`.
    PatternRole,
  };

  /// `chart` must outlive this object.
  explicit SeriesListModel(Chart& chart, QObject* parent = nullptr);
  SeriesListModel(const SeriesListModel&) = delete;
  SeriesListModel& operator=(const SeriesListModel&) = delete;
  SeriesListModel(SeriesListModel&&) = delete;
  SeriesListModel& operator=(SeriesListModel&&) = delete;
  ~SeriesListModel() override;

  /// Chart::setVisible: shows or hides the series of `row`; an index that is
  /// not a row is ignored.
  Q_INVOKABLE void setVisible(int row, bool visible);

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 private:
  Chart* chart_;
  /// Between modelAboutToBeReset and modelReset.
  bool resetting_ = false;
};

/// Another color on the chart than its own for the series at the place `series`
/// of DisplayedSeries::series: a run's, which has its layer's.
struct Recolored {
  std::size_t series;
  ChartColor to;
  friend bool operator==(const Recolored&, const Recolored&) = default;
};

/// Stat tiles, those of the Details panel (DisplayText::tiles) and of the
/// comparison (ComparisonCard): label, value, when
/// and color per tile. Registered for QML by ui as the uncreatable type
/// `StatListModel`. GUI thread. Not final: QML's registration derives from
/// it.
class StatListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role : int {
    LabelRole = Qt::UserRole + 1,
    ValueRole,
    WhenRole,
    /// The ChartColor of the series it is of; QML's role name is
    /// `seriesColor`.
    ColorRole,
    /// All of it in one text (in_a_line).
    LineRole,
  };

  explicit StatListModel(QObject* parent = nullptr);
  StatListModel(const StatListModel&) = delete;
  StatListModel& operator=(const StatListModel&) = delete;
  StatListModel(StatListModel&&) = delete;
  StatListModel& operator=(StatListModel&&) = delete;
  ~StatListModel() override;

  void set(std::vector<StatText> tiles,
           std::optional<Recolored> recolored = std::nullopt);
  /// Colors the tiles shown otherwise.
  void recolor(std::optional<Recolored> recolored);

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 private:
  std::vector<StatText> tiles_;
  std::optional<Recolored> recolored_;
};

}  // namespace mov::app
