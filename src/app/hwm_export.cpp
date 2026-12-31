// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_export.hpp"

#include <QObject>
#include <QString>
#include <QUrl>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "mov/app/clock.hpp"
#include "mov/app/export.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_plot_surface.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/hwm.hpp"
#include "mov/io/hwm_file.hpp"
#include "mov/view/export.hpp"

namespace mov::app {

namespace {

[[nodiscard]] std::optional<view::ImageFormat> image_format(
    Export::Format format) noexcept {
  switch (format) {
    case Export::Format::Png:
      return view::ImageFormat::png;
    case Export::Format::Pdf:
      return view::ImageFormat::pdf;
    case Export::Format::Csv:
    case Export::Format::Imeds:
    case Export::Format::StationNetcdf:
      break;
  }
  return std::nullopt;
}

[[nodiscard]] std::string file_name(std::string_view what, const QString& layer,
                                    const HwmData& data,
                                    std::string_view extension) {
  return view::layer_file_name(
      what, {.name = layer.toStdString(), .file = data.content.file},
      extension);
}

}  // namespace

HwmExport::HwmExport(const Sources& sources, PlotPageSource page,
                     Export& exporter, QObject* parent)
    : QObject{parent},
      sources_{sources},
      page_{std::move(page)},
      exporter_{exporter} {}

QUrl HwmExport::proposeMarks(const LayerKey& layer) {
  const HwmLayer* const marks = sources_.layers.marks(layer);
  if (marks == nullptr) {
    return {};
  }
  return exporter_.propose(TextToSave{
      .file_name = file_name("marks", sources_.layers.find(marks->id())->name,
                             *marks->data(), "csv"),
      .text = [data = marks->data()] {
        return io::format_hwm_csv(data->content.marks,
                                  core::length_unit(data->content.unit));
      }});
}

QUrl HwmExport::proposePlot(Export::Format format) {
  const std::optional<view::ImageFormat> image = image_format(format);
  const std::optional<HwmPlotContent>& content = sources_.plot.content();
  if (not image or not content) {
    return {};
  }
  return exporter_.propose(ImageToSave{
      .file_name =
          file_name("scatter", sources_.plot.shown().title, *content->data,
                    *image == view::ImageFormat::png ? "png" : "pdf"),
      .image = plot_job(sources_.plot.shown(), *content, page_(*image),
                        sources_.clock.now())});
}

}  // namespace mov::app
