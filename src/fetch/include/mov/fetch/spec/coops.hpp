// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The CO-OPS data stage (docs/providers-design.md §5.2, §6.1): one window per
// unit, one exchange per window (two for observed versus predicted), parsed
// by io's read_data and folded into the product's shape.

#include <expected>
#include <variant>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/coops.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/part.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/coops.hpp"
#include "mov/io/wire/origin.hpp"

namespace mov::fetch::coops {

/// Wind as CO-OPS serves it: speed, direction and gust on one time axis
/// (an all-Missing column included).
struct WindSeries {
  core::TimeSeries speed;
  core::TimeSeries direction;
  core::TimeSeries gust;
  friend bool operator==(const WindSeries&, const WindSeries&) = default;
};

/// A CO-OPS fetch's value, by the product's shape (core::coops::shape): one
/// series; observed and predicted water levels; wind. A paired product
/// whose one half had no data in any window is the other half alone, a
/// TimeSeries, with a PartlyAbsent warning per window.
using Result = std::variant<core::TimeSeries, core::ObsVsPred, WindSeries>;

/// One datagetter exchange: its request and the series its body holds.
struct DataTarget {
  io::wire::Composed request;
  io::wire::coops::Series series;
  friend bool operator==(const DataTarget&, const DataTarget&) = default;
};

/// The data stage. Units are fetch::coops's windows; a window whose request
/// cannot be spelled (a year outside 0000-9999) fails the fetch at start
/// with UnsupportedRange. A body is classified before it is read: "No data
/// was found" is Absent (a gap), a refusal a ServiceError (§5.3 says which
/// are retried).
struct DataSpec {
  using Request = core::coops::Request;
  using Unit = coops::Unit;
  using Target = DataTarget;
  using Parsed = io::Part;
  using Part = io::Part;
  using Value = Result;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& request,
                                                   const Unit& unit);
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::coops_data;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) noexcept {
    return coops::label(unit);
  }
  /// CO-OPS units have no successors.
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  /// The slots' columns in one part (a pair's halves are two quantities).
  [[nodiscard]] static Part into_part(std::vector<SlotResult<Parsed>> slots);
  [[nodiscard]] static bool has_data(const Part& part) noexcept;
  /// The parts folded in plan order (io::fold), then shaped by their
  /// columns: one column a TimeSeries; water_level and
  /// water_level_prediction an ObsVsPred; wind_speed, wind_direction and
  /// wind_gust a WindSeries. Any other set of columns is FormatError
  /// inconsistent_metadata (subject "coops"): read_data never makes one.
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      std::vector<Part> parts);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 Body body,
                                                 const io::ReadContext& ctx);
};
static_assert(WireSpec<DataSpec>);

}  // namespace mov::fetch::coops
