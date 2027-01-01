// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/chart/chart_image.hpp"

#include <QColor>
#include <QGuiApplication>
#include <QJSValue>
#include <QList>
#include <QLocale>
#include <QObject>
#include <QPageLayout>
#include <QPainter>
#include <QQmlEngine>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

#include "mov/app/chart_page.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/plot_picture.hpp"
#include "mov/core/stop_token.hpp"
#include "mov/ui/chart/chart_painter.hpp"
#include "mov/ui/chart/picture_file.hpp"
#include "mov/ui/chart/plot_painter.hpp"
#include "mov/view/export.hpp"

namespace mov::ui {

namespace {

/// 16 to 9 for one or two panes, a slide's shape, and for each further pane
/// what keeps it legible.
constexpr double png_height = 540.0;
constexpr double png_pane_height = 150.0;
/// The most, for some 50 panes. Past 17,476 Qt's own reader would refuse the
/// file: 256 MB in memory (QImageReader::allocationLimit).
constexpr double png_max_height = 8192.0;

/// 4 to 3: the plot's square, and the column beside it.
constexpr double plot_png_height = 720.0;

[[nodiscard]] QColor color(const QObject& palette, const char* name) {
  return palette.property(name).value<QColor>();
}
[[nodiscard]] QList<QColor> colors(const QObject& palette, const char* name) {
  return palette.property(name).value<QList<QColor>>();
}

/// Tokens, and its colors of one theme. The engine owns them.
struct ThemeColors {
  const QObject& tokens;
  const QObject& chart;
  const QObject& map;
};

[[nodiscard]] ThemeColors colors_of(QQmlEngine& engine, PictureTheme theme) {
  const auto tokens_js = engine.singletonInstance<QJSValue>(
      QStringLiteral("MetOceanViewer.Design"), QStringLiteral("Tokens"));
  assert(tokens_js.isQObject());
  const QObject& tokens = *tokens_js.toQObject();
  const bool dark =
      theme == PictureTheme::shown and tokens.property("dark").toBool();
  const QObject* const chart =
      tokens_js.property(QStringLiteral("palette"))
          .callWithInstance(tokens_js,
                            {dark, tokens.property("highContrast").toBool()})
          .toQObject();
  assert(chart != nullptr);
  // A mark or a layer's line is of the color that its markers have on the map.
  const QObject* const map = tokens_js.property(QStringLiteral("mapPalette"))
                                 .callWithInstance(tokens_js, {dark})
                                 .toQObject();
  assert(map != nullptr);
  return {.tokens = tokens, .chart = *chart, .map = *map};
}

/// The opaque color that `color` has on `ground`.
[[nodiscard]] QColor laid_on(const QColor& ground, const QColor& color) {
  const auto mixed = [share = color.alphaF()](float under, float over) {
    return std::lerp(under, over, share);
  };
  return QColor::fromRgbF(mixed(ground.redF(), color.redF()),
                          mixed(ground.greenF(), color.greenF()),
                          mixed(ground.blueF(), color.blueF()));
}

}  // namespace

PictureStyle picture_style(QQmlEngine& engine, PictureTheme theme) {
  const ThemeColors theme_colors = colors_of(engine, theme);
  const QObject& tokens = theme_colors.tokens;
  const QObject& palette = theme_colors.chart;
  const auto size = [&tokens](const char* name) {
    return tokens.property(name).toDouble();
  };
  return {.surface = color(palette, "surface"),
          .text_primary = color(palette, "textPrimary"),
          .text_secondary = color(palette, "textSecondary"),
          .grid = color(palette, "gridLine"),
          .axis = color(palette, "axisLine"),
          .series_colors = colors(palette, "seriesColors"),
          .compare_slots = colors(palette, "compareSlots"),
          .project_palette = colors(theme_colors.map, "projectPalette"),
          .letter = color(palette, "compareSlotText"),
          .line_widths = {.observed = size("chartLineWidth"),
                          .other = size("chartSecondaryLineWidth")},
          .point_size = size("chartPointSize"),
          .rule_width = size("chartRuleWidth"),
          .now_width = size("nowLineWidth"),
          .faces = {.family = QGuiApplication::font().family(),
                    .title_px = tokens.property("titleSize").toInt(),
                    .label_px = tokens.property("labelSize").toInt(),
                    .letter_px = tokens.property("overlineSize").toInt()}};
}

PlotStyle plot_style(QQmlEngine& engine, PictureTheme theme) {
  const ThemeColors theme_colors = colors_of(engine, theme);
  const QObject& tokens = theme_colors.tokens;
  PictureStyle picture = picture_style(engine, theme);
  return {
      .accent = color(theme_colors.chart, "textAccent"),
      .band = laid_on(picture.surface, color(theme_colors.chart, "accentSoft")),
      .discs = {.fills = colors(theme_colors.map, "hwmClasses"),
                .edge = color(theme_colors.map, "hwmEdge"),
                .edge_width = tokens.property("outlineWidth").toDouble(),
                .radius = tokens.property("plotDiscRadius").toDouble()},
      .band_line_width = tokens.property("plotBandLineWidth").toDouble(),
      .band_dashes = tokens.property("plotBandDashes").value<QList<qreal>>(),
      .picture = std::move(picture)};
}

app::ImageBytes paint_png(const app::ChartPicture& picture,
                          const PictureStyle& style,
                          const core::StopToken& stop) {
  return png_bytes(picture.size, picture.scale, style.surface,
                   [&](QPainter& painter) {
                     return ChartPainter{style, PictureMedium::pixels}.paint(
                         painter, picture, stop);
                   });
}

app::ImageBytes paint_pdf(const app::ChartPicture& picture,
                          const PictureStyle& style, const QPageLayout& page,
                          const core::StopToken& stop) {
  return pdf_bytes(picture.title, picture.scale, page, [&](QPainter& painter) {
    return ChartPainter{style, PictureMedium::page}.paint(painter, picture,
                                                          stop);
  });
}

app::ChartPage chart_page(QQmlEngine& engine, view::ImageFormat format,
                          std::size_t panes, const QLocale& locale) {
  if (format == view::ImageFormat::png) {
    const double further =
        panes > 2 ? png_pane_height * static_cast<double>(panes - 2) : 0.0;
    const PictureStyle style = picture_style(engine, PictureTheme::shown);
    return {
        page_for<app::ChartPicture>(
            png_sheet(std::min(png_height + further, png_max_height)), style,
            [style](const app::ChartPicture& picture,
                    const core::StopToken& stop) {
              return paint_png(picture, style, stop);
            }),
        png_sheet(png_max_height).size.height(), style.line_widths};
  }
  const PictureStyle style = picture_style(engine, PictureTheme::light);
  const QPageLayout page = pdf_page(locale);
  const Sheet sheet = pdf_sheet(page);
  return {page_for<app::ChartPicture>(
              sheet, style,
              [style, page](const app::ChartPicture& picture,
                            const core::StopToken& stop) {
                return paint_pdf(picture, style, page, stop);
              }),
          sheet.size.height(), style.line_widths};
}

app::ImageBytes paint_plot_png(const app::PlotPicture& picture,
                               const PlotStyle& style,
                               const core::StopToken& stop) {
  return png_bytes(picture.size, picture.scale, style.picture.surface,
                   [&](QPainter& painter) {
                     return paint_plot(painter, picture, style, stop);
                   });
}

app::ImageBytes paint_plot_pdf(const app::PlotPicture& picture,
                               const PlotStyle& style, const QPageLayout& page,
                               const core::StopToken& stop) {
  return pdf_bytes(picture.title, picture.scale, page, [&](QPainter& painter) {
    return paint_plot(painter, picture, style, stop);
  });
}

app::PlotPage plot_page(QQmlEngine& engine, view::ImageFormat format,
                        const QLocale& locale) {
  if (format == view::ImageFormat::png) {
    const PlotStyle style = plot_style(engine, PictureTheme::shown);
    return {page_for<app::PlotPicture>(
                png_sheet(plot_png_height), style.picture,
                [style](const app::PlotPicture& picture,
                        const core::StopToken& stop) {
                  return paint_plot_png(picture, style, stop);
                }),
            std::numeric_limits<std::size_t>::max()};
  }
  const PlotStyle style = plot_style(engine, PictureTheme::light);
  const QPageLayout page = pdf_page(locale);
  return {page_for<app::PlotPicture>(
              pdf_sheet(page), style.picture,
              [style, page](const app::PlotPicture& picture,
                            const core::StopToken& stop) {
                return paint_plot_pdf(picture, style, page, stop);
              }),
          pdf_most_discs};
}

}  // namespace mov::ui
