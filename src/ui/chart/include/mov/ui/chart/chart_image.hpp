// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QLocale>
#include <QPageLayout>
#include <cstddef>
#include <cstdint>
#include <expected>

#include "mov/app/chart_image.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/ui/chart/chart_painter.hpp"
#include "mov/view/export.hpp"

class QQmlEngine;

/// The chart as the bytes of a PNG or a PDF file (docs/chart-design.md §6.4,
/// K13), and app::ImagePage for Export, which has them made.
namespace mov::ui {

/// Which of Tokens.palette's themes: the window's, or the light one, for paper.
/// Either way in the window's contrast.
enum class PictureTheme : std::uint8_t { shown, light };

/// The style of a theme, read from `engine`'s Tokens. Precondition: the engine
/// has the MetOceanViewer.Design module. GUI thread.
[[nodiscard]] PictureStyle picture_style(QQmlEngine& engine,
                                         PictureTheme theme);

/// A PNG of `picture`, opaque, with its resolution in it, so that a document
/// shows it at its logical size. Any thread. app::export_cancelled() once
/// `stop` ended it.
[[nodiscard]] std::expected<QByteArray, app::ExportError> paint_png(
    const app::ChartPicture& picture, const PictureStyle& style,
    const core::StopToken& stop);

/// A PDF's page: landscape, half an inch free around the chart. Letter where
/// `locale` measures as the United States do, else A4.
[[nodiscard]] QPageLayout pdf_page(const QLocale& locale);

/// A PDF of `picture`, one `page`: lines as paths, texts as text in embedded
/// fonts, no transparency. The picture's size is page's paint rectangle at the
/// picture's resolution. GUI thread: QPdfWriter is not among the devices that
/// Qt lets another one paint on. app::export_cancelled() once `stop` ended it.
[[nodiscard]] std::expected<QByteArray, app::ExportError> paint_pdf(
    const app::ChartPicture& picture, const PictureStyle& style,
    const QPageLayout& page, const core::StopToken& stop);

/// app::ImagePageSource's answer. A PNG is 960 logical pixels wide in twice as
/// many, whatever the window's size and screen, and as tall as `panes` need; a
/// PDF is pdf_page at 300 dots per inch.
[[nodiscard]] app::ImagePage image_page(QQmlEngine& engine,
                                        view::ImageFormat format,
                                        std::size_t panes,
                                        const QLocale& locale);

}  // namespace mov::ui
