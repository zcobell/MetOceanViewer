// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The data formats of an export are io's, and only plan_export makes a plan
// (mov/view/export.hpp).

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <type_traits>
#include <vector>

#include "mov/core/time.hpp"
#include "mov/io/export_format.hpp"
#include "mov/view/export.hpp"

namespace io = mov::io;
namespace view = mov::view;

TEST_CASE("each data format is io's of the same name", "[view][export]") {
  STATIC_REQUIRE(view::to_io(view::DataFormat::csv) == io::ExportFormat::csv);
  STATIC_REQUIRE(view::to_io(view::DataFormat::imeds) ==
                 io::ExportFormat::imeds);
  STATIC_REQUIRE(view::to_io(view::DataFormat::station_netcdf) ==
                 io::ExportFormat::station_netcdf);
}

TEST_CASE("nobody but plan_export makes a plan", "[view][export]") {
  STATIC_REQUIRE_FALSE(std::is_default_constructible_v<view::ExportPlan>);
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<view::DataPlan, view::DataFormat,
                              std::vector<view::PlannedTable>,
                              std::optional<mov::core::TimeRange>>);
  STATIC_REQUIRE_FALSE(
      std::is_constructible_v<view::ImagePlan, view::ImageFormat>);
}
