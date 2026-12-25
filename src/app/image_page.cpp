// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/image_page.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <cstddef>
#include <optional>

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

/// Details' one station has nothing to stack.
constexpr PaneLayout details_layout = PaneLayout::overlay;

/// Text from outside.
[[nodiscard]] QString shown(const QString& text) {
  return QString::fromStdString(fetch::printable(text.toStdString()));
}

/// "NOAA CO-OPS · 8729840"; the source alone for a station named by its id.
[[nodiscard]] QString source_line(const StationFacts& station) {
  return station.id == station.name or station.id.isEmpty()
             ? shown(station.label)
             : QStringLiteral("%1 · %2").arg(shown(station.label),
                                             shown(station.id));
}

/// "MetOceanViewer 5.0.0 · made Dec 25, 2026, 09:12 UTC". In UTC, since the
/// chart's zone table need not reach as far as now.
[[nodiscard]] QString made_line(const QLocale& locale, core::Time made) {
  return QStringLiteral("%1 · made %2")
      .arg(made_by(),
           chart_words::moment(locale, made, view::ZoneOffsets::utc(),
                               chart_words::Year::named));
}

}  // namespace

QString made_by() {
  return QStringLiteral("MetOceanViewer %1")
      .arg(QCoreApplication::applicationVersion());
}

std::size_t picture_panes(const Chart& chart) {
  return chosen_panes({.content = chart.content(),
                       .visible = chart.visibility(),
                       .layout = details_layout,
                       .max_panes = std::nullopt})
      .drawn.size();
}

PictureInputs picture_inputs(const Chart& chart, const view::Viewport& viewport,
                             const StationFacts& station, const ImagePage& page,
                             core::Time made) {
  const QLocale locale;
  return {.content = chart.content(),
          .visible = chart.visibility(),
          .layout = details_layout,
          .viewport = viewport,
          .now = made,
          .size = page.size,
          .max_height = page.max_height,
          .dpi = page.dpi,
          .min_dashed_swing_px = page.min_dashed_swing_px,
          .title = shown(station.name),
          .title_lines = {source_line(station),
                          chart_words::window_in_full(locale, viewport.window(),
                                                      chart.content().zone())},
          .footer = made_line(locale, made),
          .text_size = page.text_size,
          .locale = locale};
}

}  // namespace mov::app
