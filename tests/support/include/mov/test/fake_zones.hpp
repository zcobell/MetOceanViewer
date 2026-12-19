// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QFuture>
#include <QPromise>
#include <QTimeZone>
#include <QtCore/QtTypes>
#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "mov/app/zone_source.hpp"
#include "mov/view/display.hpp"

namespace mov::test {

/// A ZoneSource whose zones a test names: it knows the ids it is given,
/// reports `system_id` as the system's, and hands out the zone menu only
/// when the test calls release(). Destroy it after the Query it serves.
class FakeZones final : public app::ZoneSource {
 public:
  explicit FakeZones(std::vector<std::string> known,
                     std::string system_id = "America/Chicago")
      : known_{std::move(known)}, system_id_{std::move(system_id)} {
    promise_.start();
  }

  /// Finishes the zone menu: view::zone_menu of the known ids.
  void release() { release(view::zone_menu(known_)); }
  /// Finishes the zone menu with `menu` as it is.
  void release(std::vector<view::DisplayZone> menu) {
    promise_.addResult(std::move(menu));
    promise_.finish();
  }

  [[nodiscard]] QFuture<std::vector<view::DisplayZone>> zone_menu()
      const override {
    return promise_.future();
  }
  [[nodiscard]] std::optional<QTimeZone> time_zone(
      const view::ZoneId& id) const override {
    if (not std::ranges::contains(known_, id.view())) {
      return std::nullopt;
    }
    return QTimeZone{
        QByteArray{id.view().data(), static_cast<qsizetype>(id.view().size())}};
  }
  [[nodiscard]] std::string system_zone_id() const override {
    return system_id_;
  }

 private:
  std::vector<std::string> known_;
  std::string system_id_;
  mutable QPromise<std::vector<view::DisplayZone>> promise_;
};

}  // namespace mov::test
