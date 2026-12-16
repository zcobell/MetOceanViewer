// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <catch2/catch_test_macros.hpp>
#include <concepts>
#include <cstdint>
#include <limits>
#include <type_traits>

#include "mov/view/layer_id.hpp"

using mov::view::LayerId;

// No cost over the integer it wraps.
static_assert(sizeof(LayerId) == sizeof(std::uint32_t));

TEST_CASE("A LayerId keeps the value it was handed out with",
          "[view][layer_id]") {
  STATIC_REQUIRE(LayerId{0}.value() == 0);
  STATIC_REQUIRE(LayerId{7}.value() == 7);
  constexpr std::uint32_t largest = std::numeric_limits<std::uint32_t>::max();
  STATIC_REQUIRE(LayerId{largest}.value() == largest);
}

TEST_CASE("LayerIds compare by value", "[view][layer_id]") {
  STATIC_REQUIRE(LayerId{3} == LayerId{3});
  STATIC_REQUIRE(LayerId{3} != LayerId{4});
  STATIC_REQUIRE(LayerId{3} < LayerId{4});
  STATIC_REQUIRE(std::totally_ordered<LayerId>);
}

TEST_CASE("A LayerId is not an integer", "[view][layer_id]") {
  // No implicit conversion either way: an index cannot pass for an id.
  STATIC_REQUIRE(not std::is_convertible_v<std::uint32_t, LayerId>);
  STATIC_REQUIRE(not std::is_convertible_v<LayerId, std::uint32_t>);
  STATIC_REQUIRE(not std::is_default_constructible_v<LayerId>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<LayerId>);
}
