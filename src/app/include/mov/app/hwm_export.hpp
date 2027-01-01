// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QUrl>
#include <QtCore/QtTypes>

#include "mov/app/layer_key.hpp"
#include "mov/app/plot_picture.hpp"

namespace mov::app {

class Clock;
class FileSaver;
class HwmPlotPanel;
class ProjectLayerListModel;

/// The files that are made of a layer of high-water marks: the marks as CSV,
/// and their scatter plot as an image. Each is proposed to the FileSaver: give
/// the save dialog the file returned here, then FileSaver::saveTo or
/// dropProposal.
///
/// Registered for QML by ui as the uncreatable type `HwmExport`. GUI thread.
/// Not final: QML's registration derives from it.
class HwmExport : public QObject {
  Q_OBJECT

 public:
  /// view::ImageFormat for QML.
  enum class PlotFormat : quint8 { Png, Pdf };
  Q_ENUM(PlotFormat)

  /// Each must outlive the object.
  struct Services {
    const ProjectLayerListModel& layers;
    const HwmPlotPanel& plot;
    const Clock& clock;
    FileSaver& saver;
  };
  /// `page` gives a plot's page as ui has it.
  HwmExport(const Services& services, PlotPageSource page,
            QObject* parent = nullptr);

  /// The marks of `layer` in the unit of their file, which reads them back
  /// (io::write_hwm_csv). Empty, with nothing taken, for a layer that is gone
  /// or has none, and unless the saver is idle.
  [[nodiscard]] Q_INVOKABLE QUrl proposeMarks(const mov::app::LayerKey& layer);
  /// The plot that is open, as it is now: its settings, lines and words in the
  /// units shown, without the rings of single marks. Empty, with nothing taken,
  /// where nothing is plotted, and unless the saver is idle.
  [[nodiscard]] Q_INVOKABLE QUrl
  proposePlot(mov::app::HwmExport::PlotFormat format);

 private:
  Services services_;
  PlotPageSource page_;
};

}  // namespace mov::app
