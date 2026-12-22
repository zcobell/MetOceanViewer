// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Whether Mapbox takes the user's access token (docs/gui-design.md §5.1):
// the map plugin never says why a style did not load, so the token is
// checked once, before the map is made with it.

#include <QObject>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

#include "mov/app/mapbox_token.hpp"

namespace mov::app {

/// What a check found.
enum class MapboxVerdict : std::uint8_t {
  accepted,    ///< Mapbox served the style with the token
  rejected,    ///< Mapbox refused the token (401, 403)
  unverified,  ///< no answer that says either: offline, a timeout, a 5xx
};

/// The verdict of the check's HTTP status, or of no answer at all: 200 is
/// accepted; 401 (no token, an invalid or revoked one) and 403 (a token
/// without the styles scope, or restricted to other URLs) are rejected;
/// any other status, or none, is unverified, and the map tries the token.
[[nodiscard]] constexpr MapboxVerdict mapbox_verdict(
    std::optional<int> http_status) noexcept {
  constexpr int ok = 200;
  constexpr int unauthorized = 401;
  constexpr int forbidden = 403;
  if (http_status == ok) {
    return MapboxVerdict::accepted;
  }
  if (http_status == unauthorized or http_status == forbidden) {
    return MapboxVerdict::rejected;
  }
  return MapboxVerdict::unverified;
}

/// Asks Mapbox whether it takes a token. ui implements it over Qt Network
/// (ui::MapboxProbe), next to the map that will send the same token; the
/// self-test and the tests get OfflineMapboxTokenCheck
/// (AppServicesOptions::mapbox_check).
class MapboxTokenCheck {
 public:
  using Done = std::function<void(MapboxVerdict)>;

  /// The longest a check waits for Mapbox to send anything: past it, the
  /// answer is unverified.
  static constexpr std::chrono::seconds timeout{15};

  MapboxTokenCheck() = default;
  MapboxTokenCheck(const MapboxTokenCheck&) = delete;
  MapboxTokenCheck& operator=(const MapboxTokenCheck&) = delete;
  MapboxTokenCheck(MapboxTokenCheck&&) = delete;
  MapboxTokenCheck& operator=(MapboxTokenCheck&&) = delete;
  virtual ~MapboxTokenCheck() = default;

  /// Checks `token`; `done` is called once, on the calling thread, after
  /// check() returns, unless the check is destroyed first. The token never
  /// reaches a log.
  virtual void check(const MapboxToken& token, Done done) = 0;
};

/// A check that never asks: every token is unverified, so the map tries
/// it. For the self-test and the tests (no network in ctest).
class OfflineMapboxTokenCheck final : public QObject, public MapboxTokenCheck {
 public:
  using QObject::QObject;

  void check(const MapboxToken& token, Done done) override;
};

}  // namespace mov::app
