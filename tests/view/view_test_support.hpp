// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Helpers of the view tests: catalogs read from text or files, and positions
// placed in screen pixels around a point of a view.

#pragma once

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/type_list.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "mov/test/file_text.hpp"
#include "mov/view/view_scale.hpp"

namespace mov::test::view {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// A clock after every test catalog's `generated`.
[[nodiscard]] inline core::Time reading_clock() {
  using namespace std::chrono;
  return sys_days{year{2026} / December / 31};
}

/// The catalog of P in `text` (a catalog file); REQUIREs that it reads.
template <class P>
[[nodiscard]] io::Catalog<P> catalog_from_text(std::string_view text) {
  auto read = io::parse_station_catalog(text, reading_clock(), {});
  REQUIRE(read.has_value());
  auto* catalog = std::get_if<io::Catalog<P>>(&read->value);
  REQUIRE(catalog != nullptr);
  return std::move(*catalog);
}

/// A catalog of one of the networks that the view shows.
using ShownCatalog =
    core::apply_types<core::map_types<core::AppNetworks, io::Catalog>,
                      std::variant>;

[[nodiscard]] inline ShownCatalog shown(io::StationCatalog catalog) {
  return std::visit(
      // Moved from, which clang-tidy does not see in a template.
      // NOLINTNEXTLINE(performance-unnecessary-value-param)
      []<class P>(io::Catalog<P> of_network) -> ShownCatalog {
        if constexpr (core::listed_in<P, core::AppNetworks>) {
          return std::move(of_network);
        } else {
          FAIL("the view does not show this network");
          std::unreachable();
        }
      },
      std::move(catalog));
}

/// The catalog a catalog file holds, of whichever provider.
[[nodiscard]] inline ShownCatalog catalog_file(
    const std::filesystem::path& path) {
  const std::string bytes = mov::test::file_text(path);
  auto read = io::parse_station_catalog(bytes, reading_clock(), {});
  REQUIRE(read.has_value());
  return shown(std::move(read->value));
}

/// The column of `quantity` in a recorded NDBC monthly file.
[[nodiscard]] inline core::TimeSeries stdmet_column(
    const std::filesystem::path& path, core::Quantity quantity) {
  const std::string bytes = mov::test::file_text(path);
  auto read =
      io::wire::ndbc::read_stdmet(std::as_bytes(std::span{bytes}), "text/plain",
                                  core::ndbc::FileKind::monthly, {});
  REQUIRE(read.has_value());
  const auto* part = std::get_if<io::Read<io::Part>>(&*read);
  REQUIRE(part != nullptr);
  const auto& columns = part->value.columns();
  const auto found =
      columns.find(io::ColumnKey{.quantity = core::QuantityId{quantity}});
  REQUIRE(found != columns.end());
  return found->second;
}

/// The catalog a station snapshot (data/stations/<provider>.json.gz) holds.
[[nodiscard]] inline ShownCatalog snapshot_file(
    const std::filesystem::path& path) {
  const std::string bytes = mov::test::file_text(path);
  auto read = io::parse_station_snapshot(std::as_bytes(std::span{bytes}), {});
  REQUIRE(read.has_value());
  return shown(std::move(read->value));
}

/// The scale of a view at style zoom `zoom`: 512 * 2^zoom pixels show the
/// world.
[[nodiscard]] inline mov::view::ViewScale scale_at(double zoom) {
  const auto scale = mov::view::ViewScale::make(
      1.0 / (mov::view::world_pixels_at_zoom_0 * std::exp2(zoom)));
  REQUIRE(scale.has_value());
  return *scale;
}

[[nodiscard]] inline mov::view::Pixels px(double pixels) {
  const auto p = mov::view::Pixels::make(pixels);
  REQUIRE(p.has_value());
  return *p;
}

[[nodiscard]] inline core::MercatorPoint mercator(double x, double y) {
  const auto p = core::MercatorPoint::make({.x = x, .y = y});
  REQUIRE(p.has_value());
  return *p;
}

/// Places points `dx`, `dy` screen pixels from `origin` (x east, y south)
/// in a view of `scale`, wrapping x round the world.
class Screen {
 public:
  Screen(core::MercatorPoint origin, mov::view::ViewScale scale)
      : origin_{origin}, scale_{scale} {}

  [[nodiscard]] core::MercatorPoint point(double dx, double dy) const {
    const double per_px = scale_.world_widths_per_pixel();
    double x = origin_.x() + (dx * per_px);
    x -= std::floor(x);
    return mercator(x >= 1.0 ? 0.0 : x, origin_.y() + (dy * per_px));
  }

  /// The station location drawn at that point.
  [[nodiscard]] core::Location location(double dx, double dy) const {
    return core::from_mercator(point(dx, dy));
  }

 private:
  core::MercatorPoint origin_;
  mov::view::ViewScale scale_;
};

}  // namespace mov::test::view
