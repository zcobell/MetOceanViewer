// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// Whether Mapbox takes the user's access token (docs/gui-design.md §5.1):
// the map plugin never says why a style did not load, so the token is
// checked with Mapbox while the map is made with it.

#include <QByteArrayView>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>

#include "mov/app/mapbox_token.hpp"

namespace mov::app {

/// What a check found.
enum class MapboxVerdict : std::uint8_t {
  /// Mapbox served the style with the token.
  accepted,
  /// Mapbox itself refused the token: 401 or 403 with its own JSON error.
  rejected,
  /// An answer that says neither: a 5xx, a 429, a redirect, or a refusal
  /// not in Mapbox's words (a proxy's or a network filter's).
  unverified,
  /// No answer: offline, the connection refused, or nothing before the
  /// check's deadline.
  unreachable,
};

/// What came back to the check's request.
struct MapboxAnswer {
  /// The HTTP status, or none when no answer came.
  std::optional<int> status;
  /// The body is Mapbox's own JSON error (mapbox_error_body).
  bool mapbox_error = false;
};

/// The verdict of an answer: 200 is accepted. 401 (no token, an invalid or
/// revoked one) and 403 (a token without the styles scope, or restricted to
/// other URLs) are rejected only in Mapbox's own words, so a filtering
/// proxy's block page does not condemn a good token. No answer is
/// unreachable; any other answer is unverified.
[[nodiscard]] constexpr MapboxVerdict mapbox_verdict(
    const MapboxAnswer& answer) noexcept {
  constexpr int ok = 200;
  constexpr int unauthorized = 401;
  constexpr int forbidden = 403;
  if (not answer.status) {
    return MapboxVerdict::unreachable;
  }
  if (*answer.status == ok) {
    return MapboxVerdict::accepted;
  }
  if ((*answer.status == unauthorized or *answer.status == forbidden) and
      answer.mapbox_error) {
    return MapboxVerdict::rejected;
  }
  return MapboxVerdict::unverified;
}

/// The most of a refusal's body a check reads: Mapbox's errors are a few
/// dozen bytes.
inline constexpr std::int64_t mapbox_error_body_limit = 4096;

/// Whether a refusal is Mapbox's own: `content_type` is JSON's and `body`
/// (at most mapbox_error_body_limit bytes) a JSON object with a string
/// "message", as Mapbox's API answers ({"message": "Not Authorized -
/// Invalid Token"}).
[[nodiscard]] bool mapbox_error_body(QByteArrayView content_type,
                                     QByteArrayView body);

/// Asks Mapbox whether it takes a token. ui implements it over Qt Network
/// (ui::MapboxProbe), next to the map that sends the same token, and
/// ui::CompositionRoot owns the one the app uses; the tests answer with
/// their own.
class MapboxTokenCheck {
 public:
  using Done = std::function<void(MapboxVerdict)>;

  /// The longest a check listens for Mapbox's answer, in all. Without one it
  /// is unreachable then. It is counted in ten parts, each when the calling
  /// thread's event loop hears that it is over, so a stretch in which the
  /// thread turns no loop, and no answer could be heard, costs at most one
  /// part. In wall time a check ends within the deadline plus ten times the
  /// longest such stretch.
  static constexpr std::chrono::seconds deadline{15};

  MapboxTokenCheck() = default;
  MapboxTokenCheck(const MapboxTokenCheck&) = delete;
  MapboxTokenCheck& operator=(const MapboxTokenCheck&) = delete;
  MapboxTokenCheck(MapboxTokenCheck&&) = delete;
  MapboxTokenCheck& operator=(MapboxTokenCheck&&) = delete;
  virtual ~MapboxTokenCheck() = default;

  /// Checks `token`; `done` is called once, on the calling thread, after
  /// check() returns, unless the check is cancelled or destroyed first.
  /// The token never reaches a log.
  virtual void check(const MapboxToken& token, Done done) = 0;
  /// Stops every check under way: none of them answers.
  virtual void cancel() noexcept = 0;
};

}  // namespace mov::app
