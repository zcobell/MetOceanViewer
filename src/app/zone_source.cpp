// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/zone_source.hpp"

#include <QByteArray>
#include <QFuture>
#include <QList>
#include <QThreadPool>
#include <QTimeZone>
#include <QtCore/QtTypes>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/view/display.hpp"

namespace mov::app {

QFuture<std::vector<view::DisplayZone>> PlatformZones::zone_menu() const {
  // Reads the platform's zone database: file work, so on a worker.
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [] {
        const QList<QByteArray> ids = QTimeZone::availableTimeZoneIds();
        std::vector<std::string> available;
        available.reserve(static_cast<std::size_t>(ids.size()));
        for (const QByteArray& id : ids) {
          available.push_back(id.toStdString());
        }
        return view::zone_menu(available);
      },
      // No allocation here: the task may have run out of memory.
      [](fetch::Thrown /*thrown*/) noexcept {
        return std::vector<view::DisplayZone>{};
      });
}

std::optional<QTimeZone> PlatformZones::time_zone(
    const view::ZoneId& id) const {
  QTimeZone zone{
      QByteArray{id.view().data(), static_cast<qsizetype>(id.view().size())}};
  if (not zone.isValid()) {
    return std::nullopt;
  }
  return zone;
}

std::string PlatformZones::system_zone_id() const {
  return QTimeZone::systemTimeZoneId().toStdString();
}

}  // namespace mov::app
