// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/image_job.hpp"

#include <QCoreApplication>
#include <QLocale>
#include <QString>

#include "mov/app/chart_words.hpp"
#include "mov/core/time.hpp"
#include "mov/view/zone_offsets.hpp"

namespace mov::app {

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

}  // namespace mov::app
