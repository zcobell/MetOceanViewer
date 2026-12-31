// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

/// Some of a station's samples, one after the other.
struct SampleSpan {
  std::size_t first;
  std::size_t count;
};

/// A quantity that follows from two columns of a table: what it is, known
/// without a sample, and how to compute it. derived_columns makes them.
class DerivedColumn {
 public:
  [[nodiscard]] const SeriesMeta& meta() const& noexcept { return meta_; }
  [[nodiscard]] const SeriesMeta& meta() const&& = delete;
  /// The columns of the two components, u first.
  [[nodiscard]] std::array<ColumnIndex, 2> components() const noexcept {
    return {u_, v_};
  }

 private:
  friend std::vector<DerivedColumn> derived_columns(
      std::span<const SeriesMeta> schema);
  friend TimeSeries derive(const StationTable& table, StationIndex station,
                           const DerivedColumn& column);
  friend bool has_value(const StationTable& table, StationIndex station,
                        const DerivedColumn& column, const SampleSpan& samples);

  enum class Kind : std::uint8_t { speed, direction_from };

  DerivedColumn(SeriesMeta meta, Kind kind, ColumnIndex u, ColumnIndex v,
                Affine v_to_u_unit) noexcept
      : meta_{std::move(meta)},
        kind_{kind},
        u_{u},
        v_{v},
        v_to_u_unit_{v_to_u_unit} {}

  SeriesMeta meta_;
  Kind kind_;
  ColumnIndex u_;
  ColumnIndex v_;
  Affine v_to_u_unit_;
};

/// The speed and direction of a table's wind and the speed of its current.
/// Model files hold components; gauges report these (docs/phase6-design.md
/// section 2.4). They are for display: no file and no session stores them
/// (docs/station-netcdf.md section 6).
///
/// | Components | Derived |
/// |---|---|
/// | `wind_u`, `wind_v` | `wind_speed`, `wind_direction` |
/// | `x_wind`, `y_wind` | `wind_speed` |
/// | `current_u`, `current_v` | `current_speed` |
/// | `sea_water_x_velocity`, `sea_water_y_velocity` | `current_speed` |
///
/// The x and y pairs point along the axes of a projected grid (decision 28):
/// their direction from north is not known. Neither is a current's, since an
/// ADCIRC file does not say that its pole is rotated (docs/model-formats.md
/// section 2.4).
///
/// A pair gives nothing
/// - unless both columns have a unit of speed, so a wind stress never becomes
///   a wind speed;
/// - where another column has the CF standard name of one of the two: winds at
///   10 m and at 100 m have one name, and nothing says which u is of which v.
///
/// A quantity that the table has is not derived, and none is derived twice.
/// O(columns); reads no sample.
///
/// `schema` is the table's, or the same columns as a user describes them: a
/// unit that the file leaves out makes a pair of two components.
[[nodiscard]] std::vector<DerivedColumn> derived_columns(
    std::span<const SeriesMeta> schema);
[[nodiscard]] inline std::vector<DerivedColumn> derived_columns(
    const StationTable& table) {
  return derived_columns(table.schema());
}

/// `column` at `station`, on the station's times.
///
/// - A speed is in the u component's unit; v is converted to it.
/// - The direction is where the wind blows from, in degrees clockwise from
///   north, in [0, 360).
/// - Where both components are zero there is no direction (Missing), and the
///   speed is 0.
/// - Where a component is Missing or Dry, so is the result (Missing wins).
///
/// O(samples of the station). Preconditions: `column` is of
/// derived_columns of the table's columns, and station.value() < table.size().
[[nodiscard]] TimeSeries derive(const StationTable& table, StationIndex station,
                                const DerivedColumn& column);

/// Whether derive's series has a value: it stops at the first, and makes no
/// series. The same preconditions.
[[nodiscard]] bool has_value(const StationTable& table, StationIndex station,
                             const DerivedColumn& column);
/// The same of `samples` alone, which are of the station.
[[nodiscard]] bool has_value(const StationTable& table, StationIndex station,
                             const DerivedColumn& column,
                             const SampleSpan& samples);

}  // namespace mov::core
