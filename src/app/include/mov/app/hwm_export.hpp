// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QUrl>

#include "mov/app/export.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/plot_picture.hpp"

namespace mov::app {

class Clock;
class HwmPlotPanel;
class ProjectLayerListModel;

/// The files that are made of a layer of high-water marks: the marks as CSV,
/// and their scatter plot as an image. Each is proposed to Export, which has
/// the one save at a time, its folder and its toasts: give the save dialog the
/// file proposed here, then Export::saveTo or dropProposal.
///
/// Registered for QML by ui as the uncreatable type `HwmExport`. GUI thread.
/// Not final: QML's registration derives from it.
class HwmExport : public QObject {
  Q_OBJECT

 public:
  /// Each must outlive the object.
  struct Sources {
    const ProjectLayerListModel& layers;
    const HwmPlotPanel& plot;
    const Clock& clock;
  };
  /// `page` gives a plot's page as ui has it.
  HwmExport(const Sources& sources, PlotPageSource page, Export& exporter,
            QObject* parent = nullptr);

  /// The marks of `layer` in the unit of their file, which reads them back
  /// (io::format_hwm_csv). Empty, with nothing taken, for a layer that is gone
  /// or has none, and while a file is being saved.
  [[nodiscard]] Q_INVOKABLE QUrl proposeMarks(const mov::app::LayerKey& layer);
  /// The plot that is open, as it is now: its settings, lines and words in the
  /// units shown, without the rings of single marks. `format` is Export.Png or
  /// Export.Pdf. Empty, with nothing taken, where nothing is plotted, for any
  /// other format, and while a file is being saved.
  [[nodiscard]] Q_INVOKABLE QUrl proposePlot(mov::app::Export::Format format);

 private:
  Sources sources_;
  PlotPageSource page_;
  Export& exporter_;
};

}  // namespace mov::app
