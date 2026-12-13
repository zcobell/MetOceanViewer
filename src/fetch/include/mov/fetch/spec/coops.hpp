// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The CO-OPS data stage (docs/providers-design.md §5.2, §6.1): one window per
// unit, one exchange per window (two for observed versus predicted), parsed
// by io's read_data and folded into the product's shape.

#include <cstdint>
#include <expected>
#include <variant>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/stop_token.hpp"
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

/// A half of observed versus predicted.
enum class PairHalf : std::uint8_t { observed, predicted };

/// Observed versus predicted with one half that had no data in any window:
/// the other half, and which is missing (a PartlyAbsent warning per window
/// says where).
struct PartialPair {
  core::TimeSeries present;
  PairHalf missing;
  friend bool operator==(const PartialPair&, const PartialPair&) = default;
};

/// A CO-OPS fetch's value, by the product's shape (core::coops::shape): one
/// series; observed and predicted water levels, both or one; wind.
using Result =
    std::variant<core::TimeSeries, core::ObsVsPred, PartialPair, WindSeries>;

/// One datagetter exchange: its request and the series its body holds.
struct DataTarget {
  io::wire::Composed request;
  io::wire::coops::Series series;
  friend bool operator==(const DataTarget&, const DataTarget&) = default;
};

/// A window and its requests, spelled when the plan was made (so targets()
/// cannot fail): one, or two for a pair.
struct SpelledWindow {
  Unit window;
  std::vector<DataTarget> targets;
  friend bool operator==(const SpelledWindow&, const SpelledWindow&) = default;
};

/// The parse's error for a CO-OPS answer that is not 2xx (a 400, which
/// classify() reads for its refusal; decision 40): the refusal its body
/// states (io::wire::coops::read_refusal), or HttpError with the status
/// and the API's origin when it states none.
[[nodiscard]] Error refusal_of(io::wire::coops::Api api, const Body& body);

/// The data stage. Units are fetch::coops's windows; a window whose request
/// cannot be spelled (a year outside 0000-9999) fails the fetch at start
/// with UnsupportedRange. A body is classified before it is read: "No data
/// was found" is Absent (a gap), a refusal a ServiceError (§5.3 says which
/// are retried); a 400's body only for its refusal (refusal_of).
struct DataSpec {
  using Request = core::coops::Request;
  using Unit = SpelledWindow;
  using Target = DataTarget;
  using Parsed = io::Part;
  using Part = io::Part;
  using Value = Result;

  [[nodiscard]] static std::expected<std::vector<Unit>, Error> initial(
      const Request& request, core::Time now);
  [[nodiscard]] static std::vector<Target> targets(const Request& /*request*/,
                                                   const Unit& unit) {
    return unit.targets;
  }
  [[nodiscard]] static Origin origin(const Target& /*target*/) noexcept {
    return Origin::coops_data;
  }
  [[nodiscard]] static UnitLabel label(const Request& /*request*/,
                                       const Unit& unit) noexcept {
    return coops::label(unit.window);
  }
  /// CO-OPS units have no successors.
  [[nodiscard]] static std::expected<std::vector<Unit>, Error> next(
      const Request& request, const Unit& unit,
      const UnitOutcome<Parsed>& outcome);
  /// The slots' columns in one part (a pair's halves are two quantities).
  [[nodiscard]] static Part into_part(Received<Parsed> received);
  [[nodiscard]] static bool has_data(const Part& part) noexcept;
  /// The parts folded in plan order (io::fold), then shaped by the
  /// product (core::coops::shape): a series has one column; a pair has
  /// water_level and water_level_prediction (or one: a PartialPair); wind
  /// has wind_speed, wind_direction and wind_gust. Columns of another shape
  /// are FormatError inconsistent_metadata (subject "coops"): read_data
  /// never makes them.
  [[nodiscard]] static std::expected<io::Read<Value>, Error> merge(
      const Request& request, std::vector<Part> parts,
      const core::StopToken& stop);

  [[nodiscard]] static WireRequest wire(const Target& target) {
    return WireRequest{.target = target.request};
  }
  [[nodiscard]] static ParseResult<Parsed> parse(const Target& target,
                                                 const Body& body,
                                                 const io::ReadContext& ctx);
};
static_assert(WireSpec<DataSpec>);

}  // namespace mov::fetch::coops
