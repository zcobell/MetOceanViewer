// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/zone_source.hpp"

#include <QByteArray>
#include <QFuture>
#include <QList>
#include <QThreadPool>
#include <QTimeZone>
#include <QtCore/QtTypes>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "mov/core/to_vector.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/view/display.hpp"

namespace mov::app {

QFuture<std::vector<view::DisplayZone>> PlatformZones::zone_menu() const {
  // Reads the platform's zone database: file work, so on a worker.
  return providers::run_guarded(
      *QThreadPool::globalInstance(),
      [] {
        return view::zone_menu(
            core::to_vector(QTimeZone::availableTimeZoneIds() |
                            std::views::transform([](const QByteArray& id) {
                              return id.toStdString();
                            })));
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
