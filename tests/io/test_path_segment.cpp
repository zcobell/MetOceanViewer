// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// What can be one segment of a request's path. How one is encoded is
// test_url.cpp's (label qt).

#include <catch2/catch_test_macros.hpp>
#include <expected>
#include <string>

#include "mov/io/wire/origin.hpp"

using mov::io::wire::PathSegment;
using mov::io::wire::SegmentError;

TEST_CASE("a path segment is not empty and no step in the path",
          "[io][wire][origin]") {
  CHECK(PathSegment::make("") == std::unexpected{SegmentError::empty});
  CHECK(PathSegment::make(".") == std::unexpected{SegmentError::dots});
  CHECK(PathSegment::make("..") == std::unexpected{SegmentError::dots});
}

TEST_CASE("any other text is a path segment, kept as it is",
          "[io][wire][origin]") {
  for (const std::string text :
       {"41002", "SU37/63", "...", ".a", "%2E", "%2e%2E", " ", "a b", "\xF8"}) {
    CAPTURE(text);
    const auto segment = PathSegment::make(text);
    REQUIRE(segment.has_value());
    CHECK(segment->text() == text);
  }
}
