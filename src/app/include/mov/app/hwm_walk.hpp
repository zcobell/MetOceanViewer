// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/hwm_legend.hpp"
#include "mov/app/layer_key.hpp"

namespace mov::app {

class ProjectLayerListModel;
class Selection;

/// Takes a legend's rows to the marks of their class, one after another: the
/// way to a high-water mark without the pointer.
///
/// Registered for QML by ui as the uncreatable type `HwmWalk`. GUI thread.
/// Not final: QML's registration derives from it.
class HwmWalk : public QObject {
  Q_OBJECT

 public:
  /// Both must outlive the walk.
  HwmWalk(const ProjectLayerListModel& layers, Selection& selection,
          QObject* parent = nullptr);
  HwmWalk(const HwmWalk&) = delete;
  HwmWalk& operator=(const HwmWalk&) = delete;
  HwmWalk(HwmWalk&&) = delete;
  HwmWalk& operator=(HwmWalk&&) = delete;
  ~HwmWalk() override;

  /// Selects the mark of `hwmClass` in `layer` that comes after the selected
  /// one, or the first where none of the layer is selected (view::next_mark);
  /// the map flies to it. Nothing where the class has none.
  Q_INVOKABLE void showNext(const mov::app::LayerKey& layer,
                            const mov::app::HwmClass& hwmClass);

 private:
  const ProjectLayerListModel& layers_;
  Selection& selection_;
};

}  // namespace mov::app
