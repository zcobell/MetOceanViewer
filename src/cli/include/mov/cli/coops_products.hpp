// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The CO-OPS product rule table of `fetch coops` (docs/providers-design.md
// section 9.1, Bd SF12): (`--product`, `--interval`, `--datum`) -> the
// core::coops::Product and, for wind, the column kept. One spelling per
// observed series; the first interval of a row is its default; `--datum`
// is required for the water-level rows and refused for the others.

#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "mov/cli/network_command.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"

namespace mov::cli {

/// Why a (product, interval, datum) triple names no CO-OPS request.
enum class CoopsProductErrc : std::uint8_t {
  unknown_product,
  /// The product takes intervals, but not this one (or this is no interval
  /// token at all).
  interval_not_allowed,
  /// air_gap takes no interval.
  interval_refused,
  /// A water-level row without `--datum`: the API needs one, and a silent
  /// default would mislabel what a script expected.
  datum_required,
  /// `--datum` for a product that has none.
  datum_refused,
};

/// The `--product` names, in the table's order.
[[nodiscard]] std::span<const std::string_view> coops_product_names() noexcept;

/// The intervals `product` takes, default first ("6m, 1h, 1m"); empty for
/// air_gap and for a name that is not a product.
[[nodiscard]] std::string allowed_intervals(std::string_view product);

/// The `--datum` names, lower case: mhhw, mhw, mtl, msl, mlw, mllw, navd88,
/// stnd, igld85.
[[nodiscard]] std::span<const std::string_view> coops_datum_names() noexcept;

/// The `--datum` name of a datum ("navd88", not the API's "NAVD").
[[nodiscard]] std::string_view coops_datum_name(
    core::coops::Datum datum) noexcept;

/// The `--datum` names of the datums a station serves: its station datum
/// first (every station serves it), then those its datums.json lists.
[[nodiscard]] std::vector<std::string_view> served_datum_names(
    const core::Capabilities<core::provider::Coops>& caps);

/// A datum by its name, ignoring case; also CO-OPS' own NAVD and IGLD.
[[nodiscard]] std::optional<core::coops::Datum> parse_coops_datum(
    std::string_view text) noexcept;

/// The table: `interval` absent means the row's default.
[[nodiscard]] std::expected<CoopsChoice, CoopsProductErrc> coops_product(
    std::string_view product, std::optional<std::string_view> interval,
    std::optional<core::coops::Datum> datum);

}  // namespace mov::cli
