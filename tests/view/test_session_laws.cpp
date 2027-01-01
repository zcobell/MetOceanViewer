// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The laws of mov/view/session.hpp, on sessions that are made up: what is taken
// without a warning is written again as it was, what was made to fit fits, and
// no session is refused but for its size.

#include <algorithm>
#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/io/error.hpp"
#include "mov/io/session.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/session.hpp"
#include "mov/view/station_settings.hpp"
#include "session_maker.hpp"

namespace {

namespace io = mov::io;
namespace view = mov::view;
using mov::test::made::Maker;

constexpr std::uint64_t sessions = 2000;

// The array's arguments are named: Clang cannot deduce them of a thousand.
constexpr auto ids = []<std::size_t... I>(std::index_sequence<I...> /*all*/) {
  return std::array<view::LayerId, sizeof...(I)>{
      view::LayerId{static_cast<std::uint32_t>((3 * I) + 7)}...};
}(std::make_index_sequence<io::session_limits::layers>{});
[[nodiscard]] io::Read<view::SessionState> taken(const io::SessionFile& file) {
  return view::from_file(file, ids);
}
[[nodiscard]] io::SessionFile written(const view::SessionState& state,
                                      const io::SessionFile& like) {
  return view::to_file(state, {.application = like.application,
                               .saved = like.saved,
                               .display = like.display});
}

/// Does to `state` what the application can: a layer goes, becomes a run or
/// observations, or has a name that no file can have, and stations go.
void change(view::SessionState& state, std::mt19937_64& random) {
  const auto chance = [&random] { return random() % 3 == 0; };
  std::erase_if(state.layers, [&](const auto&) { return chance(); });
  std::ranges::for_each(state.layers, [&](view::LayerState& layer) {
    auto* const stations = std::get_if<view::StationsLayer>(&layer.content);
    if (stations != nullptr and chance()) {
      stations->set.role =
          chance() ? view::LayerRole::model : view::LayerRole::observations;
    }
    if (chance()) {
      layer.name = "..\\a/\xFF";
      layer.source =
          std::string(io::session_limits::string_bytes, 's') + "\xC3\xA9/";
    }
  });
  if (state.compare) {
    std::ranges::for_each(state.compare->members, [&](auto& member) {
      if (chance()) {
        member.reset();
      }
    });
  }
  if (chance()) {
    state.look.compare.reset();
  }
}

}  // namespace

TEST_CASE("a session that is taken whole is written as it was",
          "[view][session]") {
  std::size_t whole = 0;
  // A loop: a failure names its seed.
  for (const std::uint64_t seed :
       std::views::iota(std::uint64_t{0}, sessions)) {
    io::SessionFile file = Maker{seed}.session();
    CAPTURE(seed);
    if (not io::check_session(file)) {
      continue;
    }
    // The two that from_file() takes otherwise without a word.
    file.view.camera.zoom = std::clamp(file.view.camera.zoom, 0.0,
                                       view::CameraPosition::max_zoom_level);
    file.view.range = file.view.range.value_or(view::default_range);
    const auto read = taken(file);
    if (read.warnings.empty()) {
      ++whole;
      REQUIRE(written(read.value, file) == file);
    }
  }
  CHECK(whole > sessions / 20);
}

TEST_CASE("a session that was made to fit fits, whatever was done to it",
          "[view][session]") {
  std::size_t changed = 0;
  for (const std::uint64_t seed :
       std::views::iota(std::uint64_t{0}, sessions)) {
    const io::SessionFile file = Maker{seed}.session();
    CAPTURE(seed);
    if (not io::check_session(file)) {
      continue;
    }
    view::SessionState state = taken(file).value;
    std::mt19937_64 random{seed};
    change(state, random);
    const io::SessionFile fits = written(state, file);
    const auto checked = io::check_session(fits);
    if (not checked) {
      INFO(checked.error().subject);
      REQUIRE(checked.error().code == io::FormatErrc::over_limit);
      continue;
    }
    ++changed;
    const auto again = taken(fits);
    CHECK(again.warnings.empty());
    REQUIRE(written(again.value, file) == fits);
  }
  CHECK(changed > sessions / 4);
}
