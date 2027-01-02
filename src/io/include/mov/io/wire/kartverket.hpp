// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/windows.hpp"
#include "mov/io/error.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/io/wire/service.hpp"

/// Kartverket's water level API on the wire (docs/networks/kartverket.md): one
/// script that answers each request with XML. Errors come with HTTP 200, and
/// the format may gain elements and attributes, which are passed over.
namespace mov::io::wire::kartverket {

using Station = core::StationId<core::provider::Kartverket>;

/// What a reply is: the page, or the service's refusal.
template <class T>
using Reply = std::expected<std::variant<Read<T>, ServiceError>, Error>;

/// The series of every gauge: what it measures, and the tide tables.
[[nodiscard]] core::gauge::SeriesKey observed_key();
[[nodiscard]] core::gauge::SeriesKey predicted_key();

// ---- requests --------------------------------------------------------------

/// The permanent gauges.
[[nodiscard]] Composed station_list_target();
/// The heights of a gauge's levels.
[[nodiscard]] Composed levels_target(const Station& station);

/// Which values one exchange asks for. `both` also brings a forecast, which is
/// not read.
enum class Values : std::uint8_t { observed, predicted, both };

inline constexpr std::chrono::minutes cadence{10};

/// What one exchange can ask for: whole steps of `cadence`, at most 365 days of
/// them (a day less than what the service cuts a request to, without a word),
/// in the years 0000 to 9999.
class DataWindow {
 public:
  /// The windows that hold `range`, one after the other. They begin and end on
  /// the grid, so the first and the last reach beyond a range that does not: a
  /// window of a few minutes may hold no value of the service's, which answers
  /// it with an error. nullopt outside those years.
  [[nodiscard]] static std::optional<std::vector<DataWindow>> over(
      core::TimeRange range);

  [[nodiscard]] core::TimeRange range() const noexcept { return range_; }

  friend bool operator==(const DataWindow&, const DataWindow&) = default;

 private:
  explicit DataWindow(core::TimeRange range) noexcept : range_{range} {}

  core::TimeRange range_;
};

/// Every 10 minutes of `window`, in centimeters above chart datum.
[[nodiscard]] Composed data_target(const Station& station, Values values,
                                   const DataWindow& window);

// ---- answers ---------------------------------------------------------------

/// The listed gauges. One without a valid code, position or name, or with the
/// code of another, is left out (`station_skipped`, subject `id`, `position`,
/// `name` or `duplicate`).
[[nodiscard]] Reply<std::vector<core::GaugeStation<core::provider::Kartverket>>>
read_station_list(std::string_view body, std::string_view content_type,
                  const ReadContext& ctx);

/// Each level of `station` that is a datum (LAT, MSL, MLW, MHW, HAT, NN2000)
/// above chart datum. A gauge may lack some. `inconsistent_metadata` for the
/// levels of another gauge, those that are counted from another level, and a
/// level that is there without a height.
[[nodiscard]] Reply<core::DatumTable> read_levels(const Station& station,
                                                  std::string_view body,
                                                  std::string_view content_type,
                                                  const ReadContext& ctx);

/// The observed and the predicted values of `station`, in meters above chart
/// datum. A value whose flag says that it is another thing (an estimate) is
/// Missing. A series without a value is absent, so a location without data is
/// an empty answer. `inconsistent_metadata` for the values of another gauge.
[[nodiscard]] Reply<core::gauge::Answer> read_data(
    const Station& station, std::string_view body,
    std::string_view content_type, const ReadContext& ctx);

}  // namespace mov::io::wire::kartverket
