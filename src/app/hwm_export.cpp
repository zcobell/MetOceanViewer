// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_export.hpp"

#include <QObject>
#include <QString>
#include <QUrl>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>

#include "mov/app/clock.hpp"
#include "mov/app/file_saver.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_plot_shown.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/view/export.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

namespace {

[[nodiscard]] view::ImageFormat to_view(HwmExport::PlotFormat format) noexcept {
  switch (format) {
    case HwmExport::PlotFormat::Png:
      return view::ImageFormat::png;
    case HwmExport::PlotFormat::Pdf:
      break;
  }
  return view::ImageFormat::pdf;
}

[[nodiscard]] std::string file_name(std::string_view what, const QString& layer,
                                    const HwmData& data,
                                    std::string_view extension) {
  return view::layer_file_name(
      what, {.name = layer.toStdString(), .file = data.content.file},
      extension);
}

}  // namespace

HwmExport::HwmExport(const Services& services, PlotPageSource page,
                     QObject* parent)
    : QObject{parent}, services_{services}, page_{std::move(page)} {}

QUrl HwmExport::proposeMarks(const LayerKey& layer) {
  const std::optional<view::LayerId> id = layer.id();
  const ProjectLayer* const row = id ? services_.layers.find(*id) : nullptr;
  const HwmLayer* const marks = row != nullptr ? marks_of(*row) : nullptr;
  if (marks == nullptr) {
    return {};
  }
  return services_.saver.propose(
      {.file_name = file_name("marks", row->name, *marks->data(), "csv"),
       .content = TextWriter{[data = marks->data()](
                                 std::ostream& out,
                                 const core::StopToken& stop) {
         return io::write_hwm_csv(out, data->content.marks,
                                  core::length_unit(data->content.unit), stop);
       }}});
}

QUrl HwmExport::proposePlot(PlotFormat format) {
  std::optional<HwmPlotted> plot = services_.plot.plotted();
  if (not plot or not services_.saver.idle()) {
    return {};  // before the page is made
  }
  const view::ImageFormat image = to_view(format);
  std::string name = file_name("scatter", plot->shown.title,
                               *plot->content.data, view::extension(image));
  return services_.saver.propose(
      {.file_name = std::move(name),
       .content =
           plot_job(*std::move(plot), page_(image), services_.clock.now())});
}

}  // namespace mov::app
