// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the three station netCDF readers (v5, foreign CF, legacy v4) share: the
// error and text helpers, the CRS of a grid mapping, the positions of the
// stations, the datum spellings, and the rule for series whose times are not
// strictly increasing. Private to src/io/.

#include "station_netcdf_shared.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "model_netcdf.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/io/detail/table_error.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/projection.hpp"
#include "mov/io/read.hpp"
#include "mov/io/warning.hpp"
#include "station_netcdf_format.hpp"

namespace mov::io::detail::station_nc {

namespace sn = ::mov::io::detail::station_nc;

namespace {

// ---- row-wise reads ---------------------------------------------------------

/// How far into the sample dimension a group reads: its longest station's
/// samples and the first padding element (boundary), or all of it (whole).
std::size_t read_length(const RowSpec& rows, const StationGroup& group) {
  return read_extent(
      rows.sample_length, rows.counts,
      group.members | std::views::transform(&SelectedStation::station),
      rows.padding);
}

/// Calls sink(member, row) for each selected station with its row of `var`
/// (station, sample) as raw values of type T, read_length(group) long.
template <nc::Numeric T, class Sink>
std::expected<void, Error> raw_rows(const nc::File& file, nc::NcNameRef var,
                                    std::span<const StationGroup> groups,
                                    const RowSpec& rows, const Sink& sink) {
  for (const StationGroup& group : groups) {
    const std::size_t length = read_length(rows, group);
    const nc::Slab slab{{.start = group.first, .count = group.width()},
                        {.start = 0, .count = length}};
    auto done = file.read_blocks<T>(
        var, slab,
        [&](std::span<const T> block,
            nc::DimRange outer) -> std::expected<void, Error> {
          for (const SelectedStation& m :
               members_in(group, outer.start, outer.count)) {
            const std::size_t row = m.station - outer.start;
            if (auto r = sink(m, block.subspan(row * length, length)); not r) {
              return r;
            }
          }
          return {};
        },
        rows.stop);
    if (not done) {
      return done;
    }
  }
  return {};
}

/// padding_not_missing at the first element of `tail` (the padding after the
/// station's `count` samples) for which `present` holds.
template <class T, class Present>
std::expected<void, Error> check_padding(std::span<const T> tail,
                                         std::size_t count,
                                         std::string_view var,
                                         std::size_t station,
                                         const Present& present) {
  const auto it = std::ranges::find_if(tail, present);
  if (it != tail.end()) {
    return fail(
        format_error(FormatErrc::padding_not_missing, std::string{var}, station,
                     count + static_cast<std::size_t>(it - tail.begin())));
  }
  return {};
}

/// The kept samples of each selected station of `var` as a T, masked in T;
/// the padding read is checked for fill when `rows.padding` says so.
template <nc::Numeric T>
std::expected<void, Error> rows_as(const nc::File& file, const nc::VarInfo& var,
                                   std::span<const StationGroup> groups,
                                   const RowSpec& rows, const RowSink& sink) {
  auto mask = file.masking<T>(var.name);
  if (not mask) {
    return fail(std::move(mask).error());
  }
  std::vector<core::Sample> kept;
  return raw_rows<T>(
      file, var.name, groups, rows,
      [&](const SelectedStation& m,
          std::span<const T> raw) -> std::expected<void, Error> {
        const std::size_t n = rows.counts[m.station];
        if (rows.padding) {
          auto padding = check_padding(
              raw.subspan(n), n, var.name.view(), m.station,
              [&](T x) { return not mask->apply(x).is_missing(); });
          if (not padding) {
            return padding;
          }
        }
        kept.resize(n);
        std::ranges::transform(raw.first(n), kept.begin(),
                               [&](T x) { return mask->apply(x); });
        return sink(m, std::span<const core::Sample>{kept});
      });
}

// ---- CRS -------------------------------------------------------------------

/// The CRS of a grid mapping variable without `epsg_code`:
/// latitude_longitude on the WGS 84 ellipsoid; without ellipsoid parameters,
/// assumed to be WGS 84 (warning).
std::expected<Read<core::Epsg>, Error> crs_from_parameters(
    const nc::File& file, const nc::VarInfo& var) {
  auto parts = collect(
      [&] { return optional_text(file, var.name, "grid_mapping_name"); },
      [&] { return double_att(file, var.name, "semi_major_axis"); },
      [&] { return double_att(file, var.name, "inverse_flattening"); });
  if (not parts) {
    return std::unexpected{std::move(parts).error()};
  }
  const auto& [mapping, axis, flattening] = *parts;
  const std::string subject{var.name.view()};
  if (mapping.transform(core::ascii::trim) != "latitude_longitude" or
      axis.value_or(sn::wgs84_semi_major_axis) != sn::wgs84_semi_major_axis or
      flattening.value_or(sn::wgs84_inverse_flattening) !=
          sn::wgs84_inverse_flattening) {
    return fail(format_error(FormatErrc::unsupported_crs, subject));
  }
  Read<core::Epsg> out{.value = core::Epsg::wgs84(), .warnings = {}};
  if (not axis or not flattening) {
    out.warnings.push_back(
        {.code = WarningCode::crs_assumed, .subject = subject});
  }
  return out;
}

// ---- datum spellings --------------------------------------------------------

struct DatumSpelling {
  std::string_view words;  // lower case, single spaces
  std::string_view token;
};

// The names a CF file (geopotential_datum_name, a vertical_datum) gives the
// datums core knows, by the words of their long names. The tokens and the
// aliases NAVD, NGVD, IGLD are parse_vertical_datum's own. The German leveling
// networks, by which EPSG names NHN and NN, are not here: two that realize NHN
// differ by centimeters.
constexpr std::array<DatumSpelling, 37> datum_spellings{{
    {.words = "north american vertical datum of 1988", .token = "NAVD88"},
    {.words = "north american vertical datum 1988", .token = "NAVD88"},
    {.words = "navd 88", .token = "NAVD88"},
    {.words = "national geodetic vertical datum of 1929", .token = "NGVD29"},
    {.words = "national geodetic vertical datum 1929", .token = "NGVD29"},
    {.words = "sea level datum of 1929", .token = "NGVD29"},
    {.words = "ngvd 29", .token = "NGVD29"},
    {.words = "mean lower low water", .token = "MLLW"},
    {.words = "mean low water", .token = "MLW"},
    {.words = "mean higher high water", .token = "MHHW"},
    {.words = "mean high water", .token = "MHW"},
    {.words = "mean tide level", .token = "MTL"},
    {.words = "mean sea level", .token = "MSL"},
    {.words = "highest astronomical tide", .token = "HAT"},
    {.words = "lowest astronomical tide", .token = "LAT"},
    {.words = "diurnal tide level", .token = "DTL"},
    {.words = "international great lakes datum of 1985", .token = "IGLD85"},
    {.words = "international great lakes datum 1985", .token = "IGLD85"},
    {.words = "igld 85", .token = "IGLD85"},
    {.words = "station datum", .token = "STND"},
    {.words = "gage datum", .token = "STND"},
    {.words = "gauge datum", .token = "STND"},
    {.words = "navd88", .token = "NAVD88"},
    {.words = "ngvd29", .token = "NGVD29"},
    {.words = "igld85", .token = "IGLD85"},
    {.words = "ordnance datum newlyn", .token = "ODN"},
    // "Normalhöhennull": datum_words makes a space of a letter beyond ASCII.
    {.words = "normalh hennull", .token = "NHN"},
    {.words = "normalhoehennull", .token = "NHN"},
    {.words = "normalnull", .token = "NN"},
    {.words = "norway normal null 2000", .token = "NN2000"},
    {.words = "normal null 2000", .token = "NN2000"},
    {.words = "chart datum", .token = "CD"},
    {.words = "australian height datum", .token = "AHD"},
    {.words = "tokyo peil", .token = "TP"},
    {.words = "canadian geodetic vertical datum of 1928", .token = "CGVD28"},
    {.words = "canadian geodetic vertical datum of 2013", .token = "CGVD2013"},
    {.words = "canadian geodetic vertical datum of 2013 cgg2013",
     .token = "CGVD2013"},
}};

/// `text` in lower case with every run of characters that are not letters or
/// digits one space.
std::string datum_words(std::string_view text) {
  return to_lower_ascii(core::ascii::collapsed(
      text, [](char c) { return not core::ascii::is_alnum(c); }));
}

}  // namespace

// ---- row-wise reads ---------------------------------------------------------

std::expected<void, Error> sample_rows(const nc::File& file,
                                       const nc::VarInfo& var,
                                       const RowSpec& rows, RowRole role,
                                       const RowSink& sink) {
  auto groups =
      plan_groups(file, var, rows.station_dim, rows.selected, std::nullopt);
  if (not groups) {
    return std::unexpected{std::move(groups).error()};
  }
  if (role == RowRole::times and var.type == nc::Type::int64) {
    // A 64-bit time is read as integers (masked in its own type); checked_time
    // bounds it, so the widening to a Sample cannot hide an out-of-range time.
    return rows_as<std::int64_t>(file, var, *groups, rows, sink);
  }
  return dispatch_model_numeric(
      file, var, [&]<class T>() -> std::expected<void, Error> {
        return rows_as<T>(file, var, *groups, rows, sink);
      });
}

std::expected<std::vector<core::Sample>, Error> read_masked(
    const nc::File& file, const nc::VarInfo& var, const nc::Slab& slab,
    RowRole role, const StopToken& stop) {
  if (role == RowRole::times) {
    return read_time_samples(file, var, slab, stop);
  }
  return file.read_samples(var.name, slab, stop);
}

std::vector<std::size_t> catalog_counts(
    std::span<const CatalogStation> stations) {
  return core::to_vector(stations |
                         std::views::transform(&CatalogStation::samples));
}

std::vector<CatalogStation> catalog_stations(
    std::vector<core::FileStation> stations,
    std::span<const std::size_t> counts) {
  assert(stations.size() == counts.size());
  return core::to_vector(std::views::zip(stations, counts) |
                         std::views::transform([](auto row) {
                           auto& [station, samples] = row;
                           return CatalogStation{.station = std::move(station),
                                                 .samples = samples};
                         }));
}

std::vector<core::StationRow> station_rows(
    std::span<const CatalogStation> stations,
    std::span<const std::size_t> selected, bool shared_axis) {
  return core::to_vector(std::views::iota(std::size_t{0}, selected.size()) |
                         std::views::transform([&](std::size_t p) {
                           return core::StationRow{
                               .station = stations[selected[p]].station,
                               .axis = shared_axis ? 0 : p};
                         }));
}

std::optional<std::size_t> sum_selected(std::span<const std::size_t> counts,
                                        std::span<const std::size_t> selected) {
  std::size_t total = 0;
  for (const std::size_t i : selected) {
    if (counts[i] > std::numeric_limits<std::size_t>::max() - total) {
      return std::nullopt;
    }
    total += counts[i];
  }
  return total;
}

std::expected<void, Error> check_rows_size(const nc::File& file,
                                           std::string_view variable,
                                           std::optional<std::size_t> samples,
                                           std::size_t columns) {
  if (not samples) {
    return fail(
        nc_fault(file, WrapperFault::too_large, NcOp::get_var, variable));
  }
  return check_result_size(file, variable, 1, *samples, columns);
}

std::expected<void, Error> flag_rows(const nc::File& file,
                                     const nc::VarInfo& var,
                                     const RowSpec& rows,
                                     std::optional<std::int8_t> fill,
                                     const FlagSink& sink) {
  auto groups =
      plan_groups(file, var, rows.station_dim, rows.selected, std::nullopt);
  if (not groups) {
    return std::unexpected{std::move(groups).error()};
  }
  return raw_rows<std::int8_t>(
      file, var.name, *groups, rows,
      [&](const SelectedStation& m,
          std::span<const std::int8_t> raw) -> std::expected<void, Error> {
        const std::size_t n = rows.counts[m.station];
        auto padding =
            check_padding(raw.subspan(n), n, var.name.view(), m.station,
                          [&](std::int8_t f) { return f != fill; });
        if (not padding) {
          return padding;
        }
        return sink(m, raw.first(n));
      });
}

std::expected<std::optional<std::vector<std::int64_t>>, Error> int_att(
    const nc::File& file, nc::AttTarget on, nc::NcNameRef att,
    std::string_view object) {
  using Result = std::expected<std::optional<std::vector<std::int64_t>>, Error>;
  const auto type = file.att_type(on, att);
  if (not type) {
    return fail(type.error());
  }
  if (not *type) {
    return std::optional<std::vector<std::int64_t>>{};
  }
  const auto refuse = [&]() -> Result {
    return fail(
        nc_fault(file, WrapperFault::type_mismatch, NcOp::get_att, object));
  };
  if (not is_signed_integer(**type)) {
    return refuse();
  }
  return nc::dispatch_numeric(
      **type,
      [&]<class T>() -> Result {
        if constexpr (std::is_integral_v<T>) {
          auto values = file.numeric_att<T>(on, att);
          if (not values) {
            return fail(std::move(values).error());
          }
          return values->transform([](const std::vector<T>& v) {
            return std::vector<std::int64_t>(v.begin(), v.end());
          });
        } else {
          return refuse();
        }
      },
      refuse);
}

std::optional<nc::VarInfo> named(const Vars& vars, std::string_view name) {
  const auto it = std::ranges::find_if(
      vars, [name](const nc::VarInfo& v) { return v.name == name; });
  return it == vars.end() ? std::nullopt : std::optional{*it};
}

/// "EPSG:<digits>" (at most 9 digits), positive.
std::optional<core::Epsg> parse_epsg(std::string_view text) {
  constexpr std::string_view prefix = "EPSG:";
  if (not text.starts_with(prefix)) {
    return std::nullopt;
  }
  const std::string_view digits = text.substr(prefix.size());
  if (digits.empty() or digits.size() > core::ascii::max_decimal_digits or
      not std::ranges::all_of(digits, core::ascii::is_digit)) {
    return std::nullopt;
  }
  const auto epsg = core::Epsg::make(core::ascii::decode_decimal(digits));
  return epsg ? std::optional{*epsg} : std::nullopt;
}

/// A one-value double attribute: nullopt when absent.
std::expected<std::optional<double>, Error> double_att(const nc::File& file,
                                                       nc::NcNameRef var,
                                                       nc::NcNameRef att) {
  auto values = file.numeric_att<double>(var, att);
  if (not values) {
    return fail(std::move(values).error());
  }
  if (*values and (*values)->size() != 1) {
    return fail(nc_fault(file, WrapperFault::count_mismatch, NcOp::get_att,
                         att.view()));
  }
  return values->transform([](const std::vector<double>& v) { return v[0]; });
}

/// The grid mapping variable's CRS: `epsg_code`, else its parameters. A
/// prime meridian other than Greenwich is refused either way.
std::expected<Read<core::Epsg>, Error> crs_of_mapping(const nc::File& file,
                                                      const nc::VarInfo& var) {
  auto parts = collect(
      [&] { return optional_text(file, var.name, "epsg_code"); },
      [&] {
        return double_att(file, var.name, "longitude_of_prime_meridian");
      });
  if (not parts) {
    return std::unexpected{std::move(parts).error()};
  }
  const auto& [code, meridian] = *parts;
  if (meridian.value_or(0.0) != 0.0) {
    return fail(format_error(FormatErrc::unsupported_crs,
                             std::string{var.name.view()}));
  }
  if (not code) {
    return crs_from_parameters(file, var);
  }
  const auto epsg = parse_epsg(core::ascii::trim(*code));
  if (not epsg) {
    return fail(format_error(FormatErrc::unsupported_crs,
                             std::string{var.name.view()}));
  }
  return Read<core::Epsg>{.value = *epsg, .warnings = {}};
}

std::vector<std::string> words(const std::optional<std::string>& text) {
  if (not text) {
    return {};
  }
  return core::to_vector(
      split_ws(*text) |
      std::views::transform([](std::string_view w) { return std::string{w}; }));
}

/// The bytes of a char row without its trailing NUL padding.
std::string trimmed(std::string row) {
  const std::size_t last = row.find_last_not_of('\0');
  row.resize(last == std::string::npos ? 0 : last + 1);
  return row;
}

std::expected<std::vector<double>, Error> coordinate(const nc::File& file,
                                                     const nc::VarInfo& var,
                                                     const StopToken& stop) {
  auto samples = file.read_samples(var.name, nc::whole(var), stop);
  if (not samples) {
    return std::unexpected{std::move(samples).error()};
  }
  return core::traverse(
      std::views::iota(std::size_t{0}, samples->size()),
      [&](std::size_t i) -> std::expected<double, Error> {
        const std::optional<double> x = (*samples)[i].value();
        if (not x) {
          return fail(format_error(FormatErrc::bad_coordinates,
                                   std::string{var.name.view()}, i));
        }
        return *x;
      });
}

/// The position of station i from lon/lat in `projector`'s CRS, or WGS 84.
std::expected<Position, Error> place(double latitude, double longitude,
                                     std::optional<Projector>& projector,
                                     std::size_t i) {
  if (not projector) {
    const auto where =
        core::Location::make({.lat = latitude, .lon = longitude});
    if (not where) {
      return fail(format_error(
          FormatErrc::bad_coordinates,
          where.error() == core::LocationError::longitude_out_of_range ? "lon"
                                                                       : "lat",
          i));
    }
    return Position{.location = *where, .native = std::nullopt};
  }
  const auto native = core::NativePoint::make({.x = longitude, .y = latitude},
                                              projector->crs());
  const auto where = projector->to_location({.x = longitude, .y = latitude});
  if (not native or not where) {
    return fail(format_error(FormatErrc::bad_coordinates, "lon, lat", i));
  }
  return Position{.location = *where, .native = *native};
}

std::expected<std::vector<core::FileStation>, Error> file_stations(
    std::span<const std::string> ids, std::vector<core::StationText> names,
    std::span<const double> lats, std::span<const double> lons,
    std::optional<Projector>& projector) {
  assert(names.size() == ids.size() and lats.size() == ids.size() and
         lons.size() == ids.size());
  return core::traverse(
      std::views::iota(std::size_t{0}, ids.size()),
      [&](std::size_t i) -> std::expected<core::FileStation, Error> {
        auto position = place(lats[i], lons[i], projector, i);
        if (not position) {
          return std::unexpected{std::move(position).error()};
        }
        auto key = core::StationKey::make(ids[i]);
        if (not key) {
          return fail(to_format_error(key.error(), i));
        }
        return core::FileStation{.id = *std::move(key),
                                 .name = std::move(names[i]),
                                 .location = position->location,
                                 .native = position->native,
                                 .source = std::nullopt};
      });
}

/// `meta` with the datum of `vertical_datum`, when it has one it can carry.
Read<core::SeriesMeta> with_datum(core::SeriesMeta meta,
                                  const std::optional<std::string>& text,
                                  std::string_view variable) {
  Read<core::SeriesMeta> out{.value = std::move(meta), .warnings = {}};
  if (not text) {
    return out;
  }
  const auto datum = core::parse_vertical_datum(*text);
  if (not datum) {
    out.warnings.push_back({.code = WarningCode::datum_unknown,
                            .subject = subject_of(datum.error().text)});
    return out;
  }
  if (not *datum) {
    return out;  // "none"
  }
  auto assumed = out.value.assume_datum(**datum);
  if (not assumed) {
    out.warnings.push_back(
        {.code = WarningCode::datum_unknown,
         .subject = std::string{variable} + ":vertical_datum"});
    return out;
  }
  out.value = *std::move(assumed);
  return out;
}

std::string datum_text(std::string_view text) {
  const std::string words = datum_words(text);
  const auto known =
      std::ranges::find(datum_spellings, words, &DatumSpelling::words);
  if (known != datum_spellings.end()) {
    return std::string{known->token};
  }
  return std::string{core::ascii::trim(text)};
}

}  // namespace mov::io::detail::station_nc
