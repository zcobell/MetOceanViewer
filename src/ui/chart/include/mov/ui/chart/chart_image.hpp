// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QLocale>
#include <QPageLayout>
#include <cstddef>
#include <cstdint>

#include "mov/app/chart_page.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/ui/chart/chart_painter.hpp"
#include "mov/ui/chart/plot_painter.hpp"
#include "mov/view/export.hpp"

class QQmlEngine;

/// A chart and a scatter plot as the bytes of a PNG or a PDF file, and their
/// pages for app::Export and app::HwmExport, which have them made.
namespace mov::ui {

/// Which of Tokens.palette's themes: the window's, or the light one, for paper.
/// Either way in the window's contrast.
enum class PictureTheme : std::uint8_t { shown, light };

/// The style of a theme, read from `engine`'s Tokens. Precondition: the engine
/// has the MetOceanViewer.Design module. GUI thread.
[[nodiscard]] PictureStyle picture_style(QQmlEngine& engine,
                                         PictureTheme theme);

/// The same of the scatter plot of high-water marks.
[[nodiscard]] PlotStyle plot_style(QQmlEngine& engine, PictureTheme theme);

/// png_bytes of `picture`. Any thread.
[[nodiscard]] app::ImageBytes paint_png(const app::ChartPicture& picture,
                                        const PictureStyle& style,
                                        const core::StopToken& stop);
[[nodiscard]] app::ImageBytes paint_plot_png(const app::PlotPicture& picture,
                                             const PlotStyle& style,
                                             const core::StopToken& stop);

/// pdf_bytes of `picture`, whose size is page's paint rectangle at the
/// picture's resolution. GUI thread (app::PaintThread::gui).
[[nodiscard]] app::ImageBytes paint_pdf(const app::ChartPicture& picture,
                                        const PictureStyle& style,
                                        const QPageLayout& page,
                                        const core::StopToken& stop);
[[nodiscard]] app::ImageBytes paint_plot_pdf(const app::PlotPicture& picture,
                                             const PlotStyle& style,
                                             const QPageLayout& page,
                                             const core::StopToken& stop);

/// app::ChartPageSource's answer. A PNG is 960 logical pixels wide in twice as
/// many, whatever the window's size and screen, and as tall as `panes` need; a
/// PDF is pdf_page at 300 dots per inch.
[[nodiscard]] app::ChartPage chart_page(QQmlEngine& engine,
                                        view::ImageFormat format,
                                        std::size_t panes,
                                        const QLocale& locale);
/// So many discs a PDF of a plot has at most. It is painted on the GUI thread,
/// 7 to 8 us a disc (optimized, at 2.2 GHz): that is under 50 ms, and 0.7 s for
/// 100,000 scattered marks with a disc each.
inline constexpr std::size_t pdf_most_discs = 5000;
/// app::PlotPageSource's: as wide, and 4 to 3.
[[nodiscard]] app::PlotPage plot_page(QQmlEngine& engine,
                                      view::ImageFormat format,
                                      const QLocale& locale);

}  // namespace mov::ui
