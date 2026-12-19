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
#include <span>
#include <vector>

#include "mov/app/displayed.hpp"
#include "mov/view/series_display.hpp"

namespace mov::app {

/// The selected station's series as values (docs/gui-design.md §1.3): one
/// row each, with its label, quantity, unit, datum, color and
/// visibility. The Details panel lists them; Phase 5's chart and export
/// read the series themselves through series(). Empty until a fetch's
/// series are displayed. Registered for QML by ui as the uncreatable type
/// `SeriesListModel`. GUI thread. Not final: QML's registration derives
/// from it.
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
  };

  explicit SeriesListModel(QObject* parent = nullptr);
  SeriesListModel(const SeriesListModel&) = delete;
  SeriesListModel& operator=(const SeriesListModel&) = delete;
  SeriesListModel(SeriesListModel&&) = delete;
  SeriesListModel& operator=(SeriesListModel&&) = delete;
  ~SeriesListModel() override;

  /// Shows `shown`'s series (none when null) with `visible` as their
  /// visibility when it has one flag per series (Details passes the rows'
  /// visibility of the same fetch shown before), else each at its first.
  void set(std::shared_ptr<const Displayed> shown,
           std::vector<bool> visible = {});

  /// The rows' visibility, in row order.
  [[nodiscard]] const std::vector<bool>& visibility() const noexcept;

  /// The series of the rows, in row order.
  [[nodiscard]] std::span<const view::ShownSeries> series() const noexcept;

  /// Shows or hides the series of `row`; an index that is not a row is
  /// ignored.
  Q_INVOKABLE void setVisible(int row, bool visible);

  [[nodiscard]] int rowCount(const QModelIndex& parent) const override;
  [[nodiscard]] QVariant data(const QModelIndex& index,
                              int role) const override;
  [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

 private:
  std::shared_ptr<const Displayed> shown_;
  /// One per row.
  std::vector<bool> visible_;
};

/// The Details panel's stat tiles (Displayed::tile_texts): label, value, when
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
