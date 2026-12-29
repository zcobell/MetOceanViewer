// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <expected>
#include <optional>
#include <vector>

#include "mov/app/edited_series.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/units.hpp"
#include "mov/view/series_settings.hpp"

namespace mov::app {

class LayerKey;
class ProjectLayerListModel;
class StationLayer;

/// One thing a file says of a series, or that the user states because it does
/// not. QML's name is `statedField`.
struct StatedField {
  Q_GADGET
  /// There is such a thing: a wind speed has no datum.
  Q_PROPERTY(bool applies MEMBER applies FINAL)
  /// The file says it, so it cannot be changed: `text`.
  Q_PROPERTY(bool known MEMBER known FINAL)
  Q_PROPERTY(QString text MEMBER text FINAL)
  /// What can be stated, "Not stated" first, and the row that is; empty where
  /// the file knows.
  Q_PROPERTY(QStringList choices MEMBER choices FINAL)
  Q_PROPERTY(int index MEMBER index FINAL)

 public:
  bool applies = false;
  bool known = false;
  QString text;
  QStringList choices;
  int index = 0;
  friend bool operator==(const StatedField&, const StatedField&) = default;
};

/// What the "Units and datum…" dialog of a project layer edits
/// (docs/phase6-design.md §2.1): what each column measures, in which unit and
/// above which datum, where the file leaves it out. Nothing changes until
/// apply().
///
/// Registered for QML by ui as the uncreatable type `UnitsForm`. GUI thread.
/// Not final: QML's registration derives from it.
class UnitsForm : public QObject {
  Q_OBJECT
  /// As ShiftForm::active.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)
  Q_PROPERTY(QString layerName READ layerName NOTIFY changed FINAL)
  /// The layer's series, and the one edited.
  Q_PROPERTY(QStringList columnNames READ columnNames NOTIFY changed FINAL)
  Q_PROPERTY(int column READ column WRITE setColumn NOTIFY changed FINAL)
  Q_PROPERTY(mov::app::StatedField quantity READ quantity NOTIFY changed FINAL)
  Q_PROPERTY(mov::app::StatedField unit READ unit NOTIFY changed FINAL)
  Q_PROPERTY(mov::app::StatedField datum READ datum NOTIFY changed FINAL)
  /// The file leaves nothing out of the series edited: there is nothing to
  /// state.
  Q_PROPERTY(bool complete READ complete NOTIFY changed FINAL)
  /// Something is entered that the layer does not have.
  Q_PROPERTY(bool edited READ edited NOTIFY changed FINAL)
  /// Why it cannot be applied; empty when it can.
  Q_PROPERTY(QString problem READ problem NOTIFY changed FINAL)

 public:
  /// `layers` must outlive the form.
  explicit UnitsForm(ProjectLayerListModel& layers, QObject* parent = nullptr);
  UnitsForm(const UnitsForm&) = delete;
  UnitsForm& operator=(const UnitsForm&) = delete;
  UnitsForm(UnitsForm&&) = delete;
  UnitsForm& operator=(UnitsForm&&) = delete;
  ~UnitsForm() override;

  /// As ShiftForm's.
  Q_INVOKABLE void open(const mov::app::LayerKey& layer);
  Q_INVOKABLE void close();
  Q_INVOKABLE bool apply();
  /// States a row of the field's choices. Another quantity or unit keeps what
  /// goes with it, and clears the rest (view::without_misfits).
  Q_INVOKABLE void chooseQuantity(int row);
  Q_INVOKABLE void chooseUnit(int row);
  Q_INVOKABLE void chooseDatum(int row);

  [[nodiscard]] bool active() const { return stations() != nullptr; }
  [[nodiscard]] QString layerName() const;
  [[nodiscard]] QStringList columnNames() const;
  [[nodiscard]] int column() const {
    return static_cast<int>(edited_.column());
  }
  void setColumn(int column);
  [[nodiscard]] StatedField quantity() const;
  [[nodiscard]] StatedField unit() const;
  [[nodiscard]] StatedField datum() const;
  [[nodiscard]] bool complete() const;
  [[nodiscard]] bool edited() const;
  [[nodiscard]] QString problem() const;

 Q_SIGNALS:
  /// Any of the above.
  void changed();

 private:
  /// The entries as settings, or why they are none.
  using Entered = std::expected<view::SeriesSettings, QString>;

  [[nodiscard]] const StationLayer* stations() const {
    return edited_.stations();
  }
  /// The edited column's statement, and what the file says of it; null without
  /// a layer.
  [[nodiscard]] view::ColumnStatement* stated();
  [[nodiscard]] const view::ColumnStatement* stated() const;
  [[nodiscard]] const core::SeriesMeta* file() const { return edited_.file(); }
  /// What the file says and leaves open of the edited column, given its
  /// statement. Precondition: active.
  [[nodiscard]] view::ColumnFields fields() const;
  /// The units that can be stated. Precondition: active.
  [[nodiscard]] std::vector<core::Unit> units() const;
  /// Makes `next` the edited column's statement, but for what does not go with
  /// the rest of it.
  void state(const view::ColumnStatement& next);
  [[nodiscard]] Entered entered() const;

  ProjectLayerListModel& layers_;
  EditedSeries edited_;
  /// One for each column of the layer; empty without one.
  std::vector<view::ColumnStatement> stated_;
};

}  // namespace mov::app
