// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <optional>

#include "mov/app/layer_key.hpp"
#include "mov/app/mark_breaks.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/core/hwm.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

class NotificationListModel;
class ProjectLayerListModel;
class SettingsStore;

/// What the "Classes…" dialog of a layer of high-water marks edits: the breaks
/// of its error classes (MarkBreaks). Nothing changes until apply(), which
/// gives them to the layer and sorts the marks into them on the pool; the map
/// and the legend then change in one turn.
///
/// Registered for QML by ui as the uncreatable type `MarkClassesForm`. GUI
/// thread. Not final: QML's registration derives from it.
class MarkClassesForm : public QObject {
  Q_OBJECT
  /// It has a layer to edit: from open() until close(), and until the layer
  /// goes.
  Q_PROPERTY(bool active READ active NOTIFY changed FINAL)
  Q_PROPERTY(QString layerName READ layerName NOTIFY changed FINAL)
  /// The breaks as typed; none without a layer.
  Q_PROPERTY(mov::app::MarkBreaks* limits READ limits CONSTANT FINAL)
  /// apply() would do something: there is a layer, and no limit is wrong.
  Q_PROPERTY(bool canApply READ canApply NOTIFY canApplyChanged FINAL)
  /// apply() makes them those of new layers in this unit, too.
  Q_PROPERTY(bool forNewLayers READ forNewLayers WRITE setForNewLayers NOTIFY
                 changed FINAL)

 public:
  /// sort_marks; a test may have one that fails.
  using Sort = MarksSorted (*)(const MarkData&,
                               const core::ErrorClasses&) noexcept;
  /// Each reference must outlive the form.
  MarkClassesForm(ProjectLayerListModel& layers, SettingsStore& settings,
                  NotificationListModel& toasts, Sort sort = &sort_marks,
                  QObject* parent = nullptr);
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
  /// Gives the layer the breaks entered; whether it could (canApply).
  Q_INVOKABLE bool apply();

  [[nodiscard]] bool active() const noexcept { return edited_.has_value(); }
  [[nodiscard]] QString layerName() const;
  [[nodiscard]] MarkBreaks* limits() noexcept { return &limits_; }
  [[nodiscard]] bool canApply() const;
  [[nodiscard]] bool forNewLayers() const noexcept { return for_new_layers_; }
  void setForNewLayers(bool wanted);

 Q_SIGNALS:
  /// Any of the above, but for the limits, which tell of theirs.
  void changed();
  void canApplyChanged();

 private:
  /// Gives `layer` its `classes`, and sorts its marks into them on the pool.
  void classify(const MarkLayer& layer, const core::ErrorClasses& classes);

  ProjectLayerListModel& layers_;
  SettingsStore& settings_;
  NotificationListModel& toasts_;
  Sort sort_;
  std::optional<view::LayerId> edited_;
  MarkBreaks limits_;
  bool for_new_layers_ = false;
};

}  // namespace mov::app
