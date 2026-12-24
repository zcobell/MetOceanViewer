// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QFuture>
#include <QTimeZone>
#include <optional>
#include <string>
#include <vector>

#include "mov/view/display.hpp"

namespace mov::app {

/// The platform's time zones as the query and Settings use them
/// (docs/gui-design.md §4.7). Query takes one as it takes a Clock, so a
/// test chooses the zones and nothing depends on the host's.
class ZoneSource {
 public:
  ZoneSource() = default;
  ZoneSource(const ZoneSource&) = delete;
  ZoneSource& operator=(const ZoneSource&) = delete;
  ZoneSource(ZoneSource&&) = delete;
  ZoneSource& operator=(ZoneSource&&) = delete;
  virtual ~ZoneSource() = default;

  /// The zone menu (view::zone_menu of the platform's zone ids), built off
  /// the GUI thread. Empty when it could not be built.
  [[nodiscard]] virtual QFuture<std::vector<view::DisplayZone>> zone_menu()
      const = 0;
  /// The zone `id` names; nullopt when the platform does not know it.
  [[nodiscard]] virtual std::optional<QTimeZone> time_zone(
      const view::ZoneId& id) const = 0;
  /// The system zone's id now ("America/Chicago"); it may change during a
  /// session.
  [[nodiscard]] virtual std::string system_zone_id() const = 0;
};

/// The zones QTimeZone knows; the menu is built on the global pool.
class PlatformZones final : public ZoneSource {
 public:
  [[nodiscard]] QFuture<std::vector<view::DisplayZone>> zone_menu()
      const override;
  [[nodiscard]] std::optional<QTimeZone> time_zone(
      const view::ZoneId& id) const override;
  [[nodiscard]] std::string system_zone_id() const override;
};

}  // namespace mov::app
