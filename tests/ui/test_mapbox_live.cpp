// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Mapbox token check against Mapbox itself (label live; docs/gui-design.md
// §5.1): the token in MOV_MAPBOX_TOKEN is accepted, and one that is not a
// token Mapbox issued is refused. It skips without MOV_LIVE_API=1 or
// without the token; the token is never printed.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>

#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/test/env.hpp"
#include "mov/test/live.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/ui/mapbox_probe.hpp"

namespace {

using mov::app::MapboxVerdict;
using namespace std::chrono_literals;

[[nodiscard]] std::optional<MapboxVerdict> verdict_of(
    const mov::app::MapboxToken& token) {
  mov::ui::MapboxProbe probe;
  std::optional<MapboxVerdict> verdict;
  probe.check(token, [&verdict](MapboxVerdict v) { verdict = v; });
  static_cast<void>(
      mov::test::drive_until([&verdict] { return verdict.has_value(); }, 30s));
  return verdict;
}

}  // namespace

TEST_CASE("Mapbox accepts the user's token and refuses a made-up one",
          "[live][mapbox]") {
  mov::test::require_live_api();
  const std::optional<std::string> text = mov::test::env("MOV_MAPBOX_TOKEN");
  if (not text or text->empty()) {
    SKIP("set MOV_MAPBOX_TOKEN to a Mapbox public token to run it");
  }
  const auto token = mov::app::MapboxToken::make(*text);
  REQUIRE(token.has_value());
  CHECK(verdict_of(*token) == MapboxVerdict::accepted);
  CHECK(verdict_of(mov::app::MapboxToken::make(
                       "pk.eyJ1IjoibW92LW5vYm9keSJ9.not-a-signature")
                       .value()) == MapboxVerdict::rejected);
}
