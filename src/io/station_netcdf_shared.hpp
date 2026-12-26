// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the three station netCDF readers (v5: station_netcdf_v5.hpp; foreign CF
// and legacy v4: station_netcdf_dialects.hpp) share, all implemented in
// station_netcdf_shared.cpp: the row-wise reads of (station, sample)
// variables, attributes, station positions and the CRS of a grid mapping, the
// datum spellings, and the rule for series whose times are not strictly
// increasing. Private to src/io/.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "model_netcdf.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/io/detail/normalize.hpp"
#include "mov/io/detail/station_groups.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/read.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"

namespace mov::io::detail::station_nc {

using Vars = std::vector<nc::VarInfo>;

// ---- row-wise reads of (station, sample) variables ------------------------

/// What a read of the rows of an (station, sample) variable needs besides the
/// file: the dimensions, how many samples each station has, and which
/// stations to read.
struct RowSpec {
  int station_dim;                        // id of the station dimension
  std::size_t sample_length;              // length of the sample dimension
  std::span<const std::size_t> counts;    // samples per station of the file
  std::span<const std::size_t> selected;  // file indices, in the caller's order
  /// How much of the padding after a station's samples must be missing
  /// (`padding_not_missing`); nullopt: it is not looked at, and not read.
  std::optional<PaddingCheck> padding;
  const StopToken& stop;
};

/// A time variable may be 64-bit integers; a data variable may not.
enum class RowRole : std::uint8_t { values, times };

using RowSink = std::function<std::expected<void, Error>(
    const SelectedStation&, std::span<const core::Sample>)>;

/// Calls sink(member, kept) for each selected station with its first
/// counts[station] samples of `var` (over (station, sample), in that order),
/// masked in the variable's own type.
[[nodiscard]] std::expected<void, Error> sample_rows(const nc::File& file,
                                                     const nc::VarInfo& var,
                                                     const RowSpec& rows,
                                                     RowRole role,
                                                     const RowSink& sink);

/// The samples of `slab` of `var`, masked in the variable's own type
/// (nc::File::read_samples); a 64-bit time is read as integers.
[[nodiscard]] std::expected<std::vector<core::Sample>, Error> read_masked(
    const nc::File& file, const nc::VarInfo& var, const nc::Slab& slab,
    RowRole role, const StopToken& stop);

/// dispatch_model_numeric for a variable in `role`: a time variable may also
/// be 64-bit integers (checked_time bounds them).
template <class Run>
[[nodiscard]] std::expected<void, Error> dispatch_role_numeric(
    RowRole role, const nc::File& file, const nc::VarInfo& var, Run&& run) {
  if (role == RowRole::times and var.type == nc::Type::int64) {
    return run.template operator()<std::int64_t>();
  }
  return dispatch_model_numeric(file, var, std::forward<Run>(run));
}

using FlagSink = std::function<std::expected<void, Error>(
    const SelectedStation&, std::span<const std::int8_t>)>;

/// Calls sink(member, flags) for each selected station with the first
/// counts[station] values of the byte variable `var` (over (station, sample)),
/// as they are: a flag outside valid_range must be seen, not masked. What the
/// read covers of the padding after them (rows.padding: the first element, or
/// all of it) must be `fill` (`padding_not_missing`).
[[nodiscard]] std::expected<void, Error> flag_rows(
    const nc::File& file, const nc::VarInfo& var, const RowSpec& rows,
    std::optional<std::int8_t> fill, const FlagSink& sink);

/// The most samples one of the `selected` stations (indices into `counts`)
/// holds; 0 for no station.
template <std::ranges::input_range Selected>
[[nodiscard]] std::size_t longest_selected(std::span<const std::size_t> counts,
                                           Selected&& selected) {
  return std::ranges::fold_left(
      std::forward<Selected>(selected) |
          std::views::transform([counts](std::size_t i) { return counts[i]; }),
      std::size_t{0}, std::ranges::max);
}

/// How far into a sample dimension of `length` a read of the `selected`
/// stations goes: as far as the longest one's samples reach and the first
/// padding element (`padding` is boundary), or all of it (whole). Without a
/// padding check nothing past the samples is read.
template <std::ranges::input_range Selected>
[[nodiscard]] std::size_t read_extent(std::size_t length,
                                      std::span<const std::size_t> counts,
                                      Selected&& selected,
                                      std::optional<PaddingCheck> padding) {
  if (padding == PaddingCheck::whole) {
    return length;
  }
  const std::size_t longest =
      longest_selected(counts, std::forward<Selected>(selected));
  return std::min(length, padding ? longest + 1 : longest);
}

/// The sample count of each catalog station, in file order.
[[nodiscard]] std::vector<std::size_t> catalog_counts(
    std::span<const CatalogStation> stations);

/// The catalog rows: `stations[i]` (moved from) with `counts[i]` samples.
/// The two have one length (asserted).
[[nodiscard]] std::vector<CatalogStation> catalog_stations(
    std::vector<core::FileStation> stations,
    std::span<const std::size_t> counts);

/// The rows of a table of the `selected` stations (positions in `stations`),
/// in the selection's order: all on axis 0 when the axis is shared, else
/// each on its own (row p on axis p).
[[nodiscard]] std::vector<core::StationRow> station_rows(
    std::span<const CatalogStation> stations,
    std::span<const std::size_t> selected, bool shared_axis);

/// The samples of the `selected` stations (`counts` per file station), or
/// nullopt when the sum does not fit in std::size_t.
[[nodiscard]] std::optional<std::size_t> sum_selected(
    std::span<const std::size_t> counts, std::span<const std::size_t> selected);

/// `too_large` (an NcError about `variable`) unless `samples` (nullopt: more
/// than a std::size_t) samples of `columns` columns fit ReadLimits
/// (check_result_size).
[[nodiscard]] std::expected<void, Error> check_rows_size(
    const nc::File& file, std::string_view variable,
    std::optional<std::size_t> samples, std::size_t columns);

// ---- attributes, positions, CRS, datums -----------------------------------

/// A signed integer attribute of any width (byte, short, int, int64) as
/// int64: nullopt when absent; one inquiry of the type, then the read in
/// exactly that type. Any other type is `type_mismatch` (an EPSG code stored
/// as text or as a float is not a code; unsigned types are refused, v4
/// writes `int`). `object` names the attribute in the error.
[[nodiscard]] std::expected<std::optional<std::vector<std::int64_t>>, Error>
int_att(const nc::File& file, nc::AttTarget on, nc::NcNameRef att,
        std::string_view object);

/// Whether `t` is a type int_att reads.
[[nodiscard]] constexpr bool is_signed_integer(nc::Type t) noexcept {
  return t == nc::Type::byte or t == nc::Type::short_ or t == nc::Type::int_ or
         t == nc::Type::int64;
}

/// The variable called `name`, or nullopt.
[[nodiscard]] std::optional<nc::VarInfo> named(const Vars& vars,
                                               std::string_view name);

/// The blank-separated words of an attribute; none when it is absent.
[[nodiscard]] std::vector<std::string> words(
    const std::optional<std::string>& text);

/// The bytes of a char row without its trailing NUL padding.
[[nodiscard]] std::string trimmed(std::string row);

/// A coordinate variable (station) as numbers; a masked or non-finite value
/// is `bad_coordinates` with the station.
[[nodiscard]] std::expected<std::vector<double>, Error> coordinate(
    const nc::File& file, const nc::VarInfo& var, const StopToken& stop);

/// Where a station is: its WGS 84 Location and, when the file's CRS is
/// another one, its point in that CRS.
// Not initialized here: each field is named where one is made.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct Position {
  core::Location location;
  std::optional<core::NativePoint> native;
};

/// The position of station `i` from (lon, lat) in `projector`'s CRS, or WGS 84
/// without one (`x` is longitude or easting, `y` latitude or northing).
[[nodiscard]] std::expected<Position, Error> place(
    double latitude, double longitude, std::optional<Projector>& projector,
    std::size_t i);

/// The stations of a file, in file order: station i has the id `ids[i]`
/// (distinct: from uniquify_ids), the name `names[i]` and the
/// position place() makes of (`lats[i]`, `lons[i]`), the first error ending
/// the walk. The four have one length (asserted).
[[nodiscard]] std::expected<std::vector<core::FileStation>, Error>
file_stations(std::span<const std::string> ids,
              std::vector<core::StationText> names,
              std::span<const double> lats, std::span<const double> lons,
              std::optional<Projector>& projector);

/// "EPSG:<digits>" (at most 9 digits), positive.
[[nodiscard]] std::optional<core::Epsg> parse_epsg(std::string_view text);

/// A one-value double attribute: nullopt when absent.
[[nodiscard]] std::expected<std::optional<double>, Error> double_att(
    const nc::File& file, nc::NcNameRef var, nc::NcNameRef att);

/// The CRS of a grid mapping variable: `epsg_code`, else its parameters
/// (latitude_longitude on the WGS 84 ellipsoid); `unsupported_crs` otherwise.
[[nodiscard]] std::expected<Read<core::Epsg>, Error> crs_of_mapping(
    const nc::File& file, const nc::VarInfo& var);

/// `meta` with the datum of the `vertical_datum` text, when it has one it can
/// carry; `datum_unknown` warnings otherwise.
[[nodiscard]] Read<core::SeriesMeta> with_datum(
    core::SeriesMeta meta, const std::optional<std::string>& text,
    std::string_view variable);

/// `text` as the token parse_vertical_datum reads: the long names of the datums
/// (`North American Vertical Datum of 1988`, `mean lower low water`) and their
/// abbreviations give the datum's token; any other text comes back trimmed, for
/// with_datum to refuse with `datum_unknown`.
[[nodiscard]] std::string datum_text(std::string_view text);

}  // namespace mov::io::detail::station_nc
