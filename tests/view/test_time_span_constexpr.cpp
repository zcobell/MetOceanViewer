// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// view::join of time spans: the smallest that holds both, nullopt its
// identity.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>

#include "mov/core/time.hpp"
#include "mov/view/time_span.hpp"

namespace {

using mov::view::join;
using Span = std::optional<mov::view::TimeSpan>;

constexpr Span span(int first, int last) {
  return mov::view::TimeSpan{
      .first = mov::core::Time{std::chrono::hours{first}},
      .last = mov::core::Time{std::chrono::hours{last}}};
}

}  // namespace

TEST_CASE("the join of time spans is the smallest that holds both",
          "[view][time_span][constexpr]") {
  STATIC_REQUIRE(join(span(1, 3), span(2, 5)) == span(1, 5));
  STATIC_REQUIRE(join(span(4, 5), span(1, 2)) == span(1, 5));
  STATIC_REQUIRE(join(span(1, 9), span(2, 3)) == span(1, 9));
}

TEST_CASE("no time span is the identity of join",
          "[view][time_span][constexpr]") {
  STATIC_REQUIRE(join(Span{}, span(1, 3)) == span(1, 3));
  STATIC_REQUIRE(join(span(1, 3), Span{}) == span(1, 3));
  STATIC_REQUIRE(join(Span{}, Span{}) == Span{});
}
