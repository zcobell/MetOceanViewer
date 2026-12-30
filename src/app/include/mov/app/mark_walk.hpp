// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>

#include "mov/app/layer_key.hpp"
#include "mov/app/mark_legend.hpp"

namespace mov::app {

class ProjectLayerListModel;
class Selection;

/// Takes a legend's rows to the marks of their class, one after another: the
/// way to a high-water mark without the pointer.
///
/// Registered for QML by ui as the uncreatable type `MarkWalk`. GUI thread.
/// Not final: QML's registration derives from it.
class MarkWalk : public QObject {
  Q_OBJECT

 public:
  /// Both must outlive the walk.
  MarkWalk(const ProjectLayerListModel& layers, Selection& selection,
           QObject* parent = nullptr);
  MarkWalk(const MarkWalk&) = delete;
  MarkWalk& operator=(const MarkWalk&) = delete;
  MarkWalk(MarkWalk&&) = delete;
  MarkWalk& operator=(MarkWalk&&) = delete;
  ~MarkWalk() override;

  /// Selects the mark of `markClass` in `layer` that comes after the selected
  /// one, or the first where none of the layer is selected (view::next_mark);
  /// the map flies to it. Nothing where the class has none.
  Q_INVOKABLE void showNext(const mov::app::LayerKey& layer,
                            const mov::app::MarkClass& markClass);

 private:
  const ProjectLayerListModel& layers_;
  Selection& selection_;
};

}  // namespace mov::app
