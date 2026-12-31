// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/image_page.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <optional>
#include <utility>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/app/chart_picture.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/describe.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {

namespace {

/// Text from outside.
[[nodiscard]] QString shown(const QString& text) {
  return QString::fromStdString(fetch::printable(text.toStdString()));
}

}  // namespace

QString made_by() {
  return QStringLiteral("MetOceanViewer %1")
      .arg(QCoreApplication::applicationVersion());
}

// In UTC, since the chart's zone table need not reach as far as now.
QString made_line(const QLocale& locale, core::Time made) {
  return QStringLiteral("%1 · made %2")
      .arg(made_by(),
           chart_words::moment(locale, made, view::ZoneOffsets::utc(),
                               chart_words::Year::named));
}

QString source_line(const StationFacts& station) {
  return station.id == station.name or station.id.isEmpty()
             ? shown(station.label)
             : QStringLiteral("%1 · %2").arg(shown(station.label),
                                             shown(station.id));
}

PictureWords station_words(const StationFacts& station) {
  return {.title = shown(station.name),
          .line = source_line(station),
          .legend_notes = {}};
}

std::size_t picture_panes(const Chart& chart) {
  return chosen_panes({.content = chart.content(),
                       .visible = chart.visibility(),
                       .layout = chart.image_layout(),
                       .max_panes = std::nullopt})
      .drawn.size();
}

PictureInputs picture_inputs(const Chart& chart, const view::Viewport& viewport,
                             PictureWords words, const ImagePage& page,
                             core::Time made) {
  const QLocale locale;
  return {.content = chart.content(),
          .visible = chart.visibility(),
          .layout = chart.image_layout(),
          .viewport = viewport,
          .now = made,
          .size = page.size,
          .max_height = page.max_height,
          .dpi = page.dpi,
          .line_widths = page.line_widths,
          .title = std::move(words.title),
          .title_lines = {std::move(words.line),
                          chart_words::window_in_full(locale, viewport.window(),
                                                      chart.content().zone())},
          .footer = made_line(locale, made),
          .legend_notes = std::move(words.legend_notes),
          .text_size = page.text_size,
          .locale = locale};
}

ImageJob chart_job(PictureInputs inputs, const ImagePage& page) {
  return image_job<ChartPicture>(
      [inputs = std::move(inputs)]() -> std::optional<ChartPicture> {
        ChartPicture picture = chart_picture(inputs);
        return picture.panes.empty() ? std::nullopt
                                     : std::optional{std::move(picture)};
      },
      page);
}

}  // namespace mov::app
