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

#include "mov/app/displayed.hpp"

namespace mov::app {

class Chart;

/// A chart's series as rows (docs/gui-design.md §1.3): one each, in the
/// content's order, with its label, quantity, unit, datum, color and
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
    /// view::series_label: "Observed", "Predicted", a product's label.
    LabelRole = Qt::UserRole + 1,
    /// The quantity's token ("water_level").
    QuantityRole,
    /// The unit's symbol ("m"); empty without a unit.
    UnitRole,
    /// The vertical datum ("MLLW"); empty without one.
    DatumRole,
    /// The series' color, an index into Tokens.seriesColors
    /// (view::SeriesColor); QML's role name is `swatch`.
    ColorRole,
    /// Whether the chart draws the series (the residual starts hidden);
    /// QML's role name is `shown`.
    VisibleRole,
    /// Whether it is the predicted series, whose line and swatch are dashed
    /// (docs/chart-design.md §7.1); QML's role name is `predicted`.
    PredictedRole,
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

/// The Details panel's stat tiles (DisplayText::tiles): label, value, when
/// and swatch per tile. Registered for QML by ui as the uncreatable type
/// `StatListModel`. GUI thread. Not final: QML's registration derives from
/// it.
class StatListModel : public QAbstractListModel {
  Q_OBJECT

 public:
  enum Role : int {
    LabelRole = Qt::UserRole + 1,
    ValueRole,
    WhenRole,
    /// The series' color, an index into Tokens.seriesColors.
    SwatchRole,
  };

  explicit StatListModel(QObject* parent = nullptr);
  StatListModel(const StatListModel&) = delete;
  StatListModel& operator=(const StatListModel&) = delete;
  StatListModel(StatListModel&&) = delete;
  StatListModel& operator=(StatListModel&&) = delete;
  ~StatListModel() override;

  /// Shows `shown`'s tiles (none when null).
  void set(std::shared_ptr<const Displayed> shown);

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 private:
  std::shared_ptr<const Displayed> shown_;
};

}  // namespace mov::app
