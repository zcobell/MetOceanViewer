// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <expected>
#include <map>
#include <optional>
#include <vector>

#include "mov/app/layer_key.hpp"
#include "mov/app/mark_legend.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/units.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

class NotificationListModel;
class ProjectLayerListModel;
class SettingsStore;

/// What the "Classes…" dialog of a layer of high-water marks edits
/// (docs/phase6-design.md §4.1): the seven breaks of its error classes, in the
/// unit of its file. Nothing changes until apply(), which sorts the marks into
/// the new classes on the pool; the map and the legend then change in one turn.
///
/// A field that was not edited keeps the break the layer has, of which it shows
/// three decimals.
///
/// Registered for QML by ui as the uncreatable type `MarkClassesForm`. GUI
/// thread. Not final: QML's registration derives from it.
class MarkClassesForm : public QObject {
  Q_OBJECT
  /// It has a layer to edit: from open() until close(), and until the layer
  /// goes.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)
  Q_PROPERTY(QString layerName READ layerName NOTIFY changed FINAL)
  /// The breaks as typed, lowest first; empty without a layer.
  Q_PROPERTY(QStringList breaks READ breaks NOTIFY changed FINAL)
  /// The unit they are in, the file's: "m", "ft".
  Q_PROPERTY(QString unit READ unit NOTIFY changed FINAL)
  /// The first field that cannot be right, -1 for none, and why.
  Q_PROPERTY(int problemAt READ problemAt NOTIFY changed FINAL)
  Q_PROPERTY(QString problem READ problem NOTIFY changed FINAL)
  /// apply() makes them those of new layers in this unit, too.
  Q_PROPERTY(bool forNewLayers READ forNewLayers WRITE setForNewLayers NOTIFY
                 changed FINAL)

 public:
  /// Each must outlive the form.
  MarkClassesForm(ProjectLayerListModel& layers, SettingsStore& settings,
                  NotificationListModel& toasts, QObject* parent = nullptr);
  MarkClassesForm(const MarkClassesForm&) = delete;
  MarkClassesForm& operator=(const MarkClassesForm&) = delete;
  MarkClassesForm(MarkClassesForm&&) = delete;
  MarkClassesForm& operator=(MarkClassesForm&&) = delete;
  ~MarkClassesForm() override;

  /// Edits `layer`, from the classes it has; nothing for one that is not there
  /// or has no marks.
  Q_INVOKABLE void open(const mov::app::LayerKey& layer);
  /// Lets go of the layer.
  Q_INVOKABLE void close();
  /// Types `text` into field `index`.
  Q_INVOKABLE void setBreak(int index, const QString& text);
  /// The class below break `index`, or, at the count of breaks, the highest;
  /// dry for another index.
  Q_INVOKABLE [[nodiscard]] mov::app::MarkClass classAt(int index) const;
  /// Enters core::ErrorClasses' own for the unit (decision 54).
  Q_INVOKABLE void reset();
  /// Gives the layer the breaks entered; whether it could (problem is empty).
  Q_INVOKABLE bool apply();

  [[nodiscard]] bool active() const noexcept { return edited_.has_value(); }
  [[nodiscard]] QString layerName() const;
  [[nodiscard]] QStringList breaks() const;
  [[nodiscard]] QString unit() const;
  [[nodiscard]] int problemAt() const;
  [[nodiscard]] QString problem() const;
  [[nodiscard]] bool forNewLayers() const noexcept { return for_new_layers_; }
  void setForNewLayers(bool wanted);

 Q_SIGNALS:
  /// Any of the above.
  void changed();

 private:
  struct Edited {
    view::LayerId layer;
    core::MarkUnit unit;
  };
  struct Field {
    QString text;
    /// The break that `text` shows, until it is typed over.
    std::optional<core::Length> exact;
  };
  /// Why a field cannot be right.
  struct Problem {
    std::size_t at;
    QString why;
  };
  using Entered = std::expected<core::ErrorClasses, Problem>;

  void fill(const core::ErrorClasses& classes);
  /// The fields as heights in the unit of the layer's file. Precondition:
  /// active().
  [[nodiscard]] Entered entered(core::MarkUnit file_unit) const;
  [[nodiscard]] std::optional<Problem> fault() const;
  /// Sorts the marks of `layer` into `classes` on the pool.
  void classify(const MarkLayer& layer, const core::ErrorClasses& classes);
  void on_classified(view::LayerId layer, core::ErrorClasses classes,
                     MarkLayer::Build made);

  ProjectLayerListModel& layers_;
  SettingsStore& settings_;
  NotificationListModel& toasts_;
  std::optional<Edited> edited_;
  std::vector<Field> fields_;
  bool for_new_layers_ = false;
  /// What a layer was last asked to have, while the pool works on it: an
  /// earlier answer that comes later is dropped.
  std::map<view::LayerId, core::ErrorClasses> wanted_;
};

}  // namespace mov::app
