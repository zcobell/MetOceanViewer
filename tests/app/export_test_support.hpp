// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What the tests of exports share: ui's image page and painter, played by a
// test.

#include <QByteArray>
#include <QCoreApplication>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <iterator>
#include <memory>
#include <new>
#include <optional>

#include "mov/app/chart_picture.hpp"
#include "mov/app/image_page.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/export.hpp"

namespace mov::test::app {

[[nodiscard]] inline QUrl url_of(const std::filesystem::path& path) {
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()));
}
[[nodiscard]] inline std::filesystem::path path_of(const QUrl& url) {
  return std::filesystem::path{url.toLocalFile().toStdU16String()};
}

/// ui's page and painter of images, played by a test: a page of 1,000 by 700,
/// and "bytes" that name the picture.
class FakePage {
 public:
  /// ExportServices::image_page.
  [[nodiscard]] mov::app::ImagePageSource source() {
    return [this](view::ImageFormat format, std::size_t panes) {
      asked_for = format;
      asked_panes = panes;
      return mov::app::ImagePage{
          .size = size,
          .max_height = size.height(),
          .dpi = 96.0,
          .line_widths = {},
          .text_size =
              [](const QString& text, mov::app::PictureFont) {
                return QSizeF{7.0 * static_cast<double>(text.size()), 14.0};
              },
          .paint = [painted = painted_, fails = fails, throws = throws](
                       const mov::app::ChartPicture& picture,
                       const core::StopToken& stop)
              -> std::expected<QByteArray, mov::app::ExportError> {
            painted->on_gui_thread = QThread::currentThread() ==
                                     QCoreApplication::instance()->thread();
            ++painted->times;
            painted->texts.clear();
            std::ranges::transform(picture.texts,
                                   std::back_inserter(painted->texts),
                                   &mov::app::PictureText::text);
            if (stop.stop_requested()) {
              return std::unexpected{mov::app::export_cancelled()};
            }
            if (throws) {
              throw std::bad_alloc{};
            }
            if (fails) {
              return std::unexpected{*fails};
            }
            return bytes_of(picture);
          },
          .paint_on = format == view::ImageFormat::pdf
                          ? mov::app::PaintThread::gui
                          : mov::app::PaintThread::pool};
    };
  }
  [[nodiscard]] static QByteArray bytes_of(
      const mov::app::ChartPicture& picture) {
    return "an image of " + picture.title.toUtf8() + " with " +
           QByteArray::number(picture.legend.size()) + " series";
  }
  [[nodiscard]] int times_painted() const { return painted_->times; }
  /// The texts of the last picture. Once its export has ended.
  [[nodiscard]] const QStringList& texts() const { return painted_->texts; }
  [[nodiscard]] bool painted_on_gui_thread() const {
    return painted_->on_gui_thread;
  }

  /// What the next page is and does.
  QSizeF size{1000.0, 700.0};
  std::optional<mov::app::ImageExportError> fails;
  bool throws = false;
  /// What the last one was asked for.
  std::optional<view::ImageFormat> asked_for;
  std::size_t asked_panes = 0;

 private:
  struct Painted {
    std::atomic<int> times{0};
    std::atomic<bool> on_gui_thread{false};
    QStringList texts;
  };
  std::shared_ptr<Painted> painted_ = std::make_shared<Painted>();
};

}  // namespace mov::test::app
