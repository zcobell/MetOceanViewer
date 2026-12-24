// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Only plan_export makes a plan, and a station on its way into a file is of
// one source (mov/view/export.hpp).

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <type_traits>

#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/export.hpp"
#include "mov/view/station_ref.hpp"

namespace view = mov::view;

TEST_CASE("nobody but plan_export makes a plan", "[view][export]") {
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<view::ExportPlan>);
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<view::DataPlan, view::DataPlan::Tables,
                              std::optional<mov::core::TimeRange>>);
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<view::ImagePlan, view::ImageFormat>);
}

TEST_CASE("an export station cannot be two stations", "[view][export]") {
  // Neither a catalog's id with a file's station, nor one without a source.
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<view::ExportStation,
                              view::CatalogRef<mov::core::provider::Coops>,
                              mov::core::FileStation>);
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<view::ExportStation, mov::core::FileStation>);
}
