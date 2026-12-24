// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The v5 station netCDF writer (docs/station-netcdf.md, SN). Everything that
// can be refused is decided first, without touching the disk (plan_write);
// the body of the atomic write then only defines and puts what the plan says.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/meta.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/station.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/units.hpp"
#include "mov/core/utf8.hpp"
#include "mov/core/version.hpp"
#include "mov/io/detail/civil_time.hpp"
#include "mov/io/error.hpp"
#include "mov/io/netcdf/file.hpp"
#include "mov/io/read.hpp"
#include "mov/io/station_netcdf.hpp"
#include "mov/io/warning.hpp"
#include "station_netcdf_daily.hpp"
#include "station_netcdf_format.hpp"

namespace mov::io {

namespace {

namespace sn = detail::station_nc;
using core::ColumnIndex;
using core::StationIndex;
using sn::DailyColumn;
using MaybeDaily = std::optional<DailyColumn>;

std::unexpected<FormatError> refused(FormatErrc code, std::string subject) {
  return std::unexpected{
      FormatError{.code = code, .subject = std::move(subject)}};
}

std::unexpected<Error> refuse(FormatErrc code, std::string subject) {
  return std::unexpected<Error>{refused(code, std::move(subject)).error()};
}

// ---- the plan
// ------------------------------------------------------------------

/// How one schema column is written.
struct ColumnPlan {
  ColumnIndex column;
  nc::NcName name;
  std::optional<nc::NcName> status;  // engaged iff a sample is Dry
  std::optional<core::Affine> map;   // to the canonical unit, if not identity
  std::optional<std::string> standard_name;
  std::string long_name;
  std::optional<std::string> units;
  std::optional<std::string_view> units_metadata;
  std::optional<std::string_view> datum;
  std::size_t reads_as_fill;  // values written as the _FillValue
};

/// What a daily file writes besides a table (SN 16).
struct DailyPlan {
  std::string cell_methods;  // "time: <method>"
  std::string statistic;     // the USGS code
  /// One row per station (empty: none), engaged iff a station has one.
  std::optional<std::vector<std::string>> sublocations;
};

/// Everything the body writes, decided before the file exists, and what the
/// warnings are made of.
struct Plan {
  StationNcLayout layout;
  std::size_t samples;  // the length of `time` (orthogonal) or `obs`
  std::vector<std::string> ids;
  std::vector<std::string> names;
  std::optional<std::vector<std::string>> providers;
  std::vector<ColumnPlan> columns;
  std::size_t names_substituted;
  std::size_t natives_dropped;
  std::optional<DailyPlan> daily;
};

/// The writer's warnings, in their documented order, from what the plan says.
std::vector<Warning> warnings_of(const Plan& plan) {
  std::vector<Warning> warnings = core::to_vector(
      plan.columns | std::views::filter([](const ColumnPlan& c) {
        return c.map.has_value();
      }) |
      std::views::transform([](const ColumnPlan& c) {
        return Warning{.code = WarningCode::unit_converted,
                       .subject = std::string{c.name.view()}};
      }));
  append_if_counted(warnings, {.code = WarningCode::station_name_substituted,
                               .count = plan.names_substituted});
  append_if_counted(warnings, {.code = WarningCode::native_position_dropped,
                               .count = plan.natives_dropped});
  for (const ColumnPlan& c : plan.columns) {
    append_if_counted(warnings, {.code = WarningCode::value_reads_as_missing,
                                 .subject = std::string{c.name.view()},
                                 .count = c.reads_as_fill});
  }
  return warnings;
}

/// A Unit and how values convert to it.
struct Target {
  std::optional<core::Unit> unit;
  std::optional<core::Affine> map;
};

/// The unit a column is stored in: the canonical unit of a registry quantity
/// (other than `difference`), converted to; anything else as it is. A daily
/// sum or standard deviation is no point on the unit's scale, so only a
/// conversion without an offset applies to it.
std::expected<Target, FormatError> target_unit(const core::SeriesMeta& meta,
                                               const MaybeDaily& daily) {
  const auto* registry = std::get_if<core::Quantity>(&meta.quantity());
  const std::optional<core::Unit> canonical =
      registry != nullptr ? core::canonical_unit(*registry) : std::nullopt;
  if (not canonical) {
    return Target{.unit = meta.unit(), .map = std::nullopt};
  }
  const std::string token{core::token(meta.quantity())};
  if (not meta.unit()) {
    return refused(FormatErrc::noncanonical_unit, token);
  }
  const auto conversion = core::conversion(*meta.unit(), *canonical);
  if (not conversion or (daily and not on_unit_scale(daily->method) and
                         conversion->offset != 0.0)) {
    return refused(FormatErrc::noncanonical_unit, token);
  }
  return Target{.unit = canonical,
                .map = *conversion == core::Affine{}
                           ? std::nullopt
                           : std::optional{*conversion}};
}

/// The names of a column: its token and `<token>_status`, both reserved for
/// it whether or not it has Dry samples, so whether a table can be written
/// depends on its schema only. A generic token may not be a name the format
/// uses itself.
struct ColumnNames {
  nc::NcName name;
  nc::NcName status;
};

std::expected<ColumnNames, FormatError> column_names(
    const core::QuantityId& q) {
  const std::string_view token = core::token(q);
  auto name = nc::NcName::make(token);
  auto status =
      nc::NcName::make(std::string{token} + std::string{sn::status_suffix});
  if (not sn::writable_token(token, {}) or not name or not status) {
    return refused(FormatErrc::invalid_variable_name, std::string{token});
  }
  return ColumnNames{.name = *std::move(name), .status = *std::move(status)};
}

/// The number written for a sample: the value in the stored unit, or the
/// _FillValue for Missing and Dry (and, as core::convert makes it Missing, for
/// a value whose conversion is not finite).
double stored(const core::Sample& s, const std::optional<core::Affine>& map) {
  const std::optional<double> x = s.value();
  if (not x) {
    return sn::fill_double;
  }
  if (not map) {
    return *x;
  }
  return core::finite_or_missing((*map)(*x)).value().value_or(sn::fill_double);
}

/// What a pass over a column's samples finds.
struct ColumnFacts {
  bool any_dry{false};
  std::size_t reads_as_fill{0};
};

ColumnFacts facts_of(const core::StationTable& table, ColumnIndex k,
                     const std::optional<core::Affine>& map) {
  ColumnFacts facts;
  for (const StationIndex i : table.stations()) {
    for (const core::Sample& s : table.column(i, k)) {
      facts.any_dry = facts.any_dry or s.is_dry();
      if (s.is_value() and stored(s, map) == sn::fill_double) {
        ++facts.reads_as_fill;
      }
    }
  }
  return facts;
}

/// CF 1.11 3.1.2: a temperature says whether it is on the scale, a
/// difference, or (a generic quantity, which the format knows nothing about)
/// unknown. A daily file's statistic decides first: a standard deviation is a
/// difference whatever the quantity (CF Appendix E).
std::optional<std::string_view> units_metadata(const Target& target,
                                               const core::QuantityId& q,
                                               const MaybeDaily& daily) {
  if (not target.unit or not core::is_temperature(*target.unit)) {
    return std::nullopt;
  }
  if (daily and daily->method == CellMethod::standard_deviation) {
    return "temperature: difference";
  }
  if (std::holds_alternative<core::GenericQuantity>(q)) {
    return "temperature: unknown";
  }
  return q == core::QuantityId{core::Quantity::difference}
             ? "temperature: difference"
             : "temperature: on_scale";
}

std::string long_name_of(const core::SeriesMeta& meta) {
  if (not meta.label().empty()) {
    return std::string{meta.label()};
  }
  const auto* registry = std::get_if<core::Quantity>(&meta.quantity());
  return std::string{registry != nullptr ? core::info(*registry).long_name
                                         : core::token(meta.quantity())};
}

std::optional<std::string> standard_name_of(const core::QuantityId& q) {
  const auto* registry = std::get_if<core::Quantity>(&q);
  const auto* generic = std::get_if<core::GenericQuantity>(&q);
  const std::string_view name = registry != nullptr
                                    ? core::info(*registry).standard_name
                                : generic != nullptr ? generic->standard_name()
                                                     : std::string_view{};
  return name.empty() ? std::nullopt : std::optional{std::string{name}};
}

std::optional<std::string> units_text(const std::optional<core::Unit>& unit) {
  if (not unit or core::udunits(*unit).empty()) {
    return std::nullopt;  // an OtherUnit with no symbol says nothing
  }
  return std::string{core::udunits(*unit)};
}

std::expected<ColumnPlan, FormatError> plan_column(
    const core::StationTable& table, ColumnIndex k, const MaybeDaily& daily) {
  const core::SeriesMeta& meta = table.schema()[k.value()];
  auto parts = collect([&] { return column_names(meta.quantity()); },
                       [&] { return target_unit(meta, daily); });
  if (not parts) {
    return std::unexpected{std::move(parts).error()};
  }
  auto& [names, target] = *parts;
  const ColumnFacts facts = facts_of(table, k, target.map);
  return ColumnPlan{
      .column = k,
      .name = std::move(names.name),
      .status =
          facts.any_dry ? std::optional{std::move(names.status)} : std::nullopt,
      .map = target.map,
      .standard_name = standard_name_of(meta.quantity()),
      .long_name = long_name_of(meta),
      .units = units_text(target.unit),
      .units_metadata = units_metadata(target, meta.quantity(), daily),
      .datum = meta.datum() ? std::optional{core::to_string(*meta.datum())}
                            : std::nullopt,
      .reads_as_fill = facts.reads_as_fill};
}

/// Every column must be writable next to the others (writable_token): not a
/// name the format uses, and no column named like another column's status
/// variable, which every column reserves (whether or not it is written).
std::expected<void, FormatError> check_tokens(
    std::span<const core::SeriesMeta> schema, const MaybeDaily& daily) {
  sn::TokenSet taken;
  for (const core::SeriesMeta& meta : schema) {
    const std::string token{core::token(meta.quantity())};
    if (not sn::writable_token(token, taken) or
        (daily and sn::is_daily_name(token))) {
      return refused(FormatErrc::invalid_variable_name, token);
    }
    taken.insert(token);
  }
  return {};
}

/// The station texts; an empty name becomes "Station <id>".
void plan_stations(const core::StationTable& table, Plan& plan) {
  bool any_source = false;
  std::vector<std::string> providers;
  for (const StationIndex i : table.stations()) {
    const core::FileStation& s = table.station(i);
    plan.ids.emplace_back(s.id.view());
    if (s.name.empty()) {
      plan.names.push_back(std::format("Station {}", s.id.view()));
      ++plan.names_substituted;
    } else {
      plan.names.emplace_back(s.name.view());
    }
    plan.natives_dropped += s.native ? std::size_t{1} : std::size_t{0};
    any_source = any_source or s.source.has_value();
    providers.emplace_back(s.source ? core::to_token(*s.source) : "");
  }
  if (any_source) {
    plan.providers = std::move(providers);
  }
}

/// The length of the sample dimension; every station within the limit.
std::expected<std::size_t, Error> sample_length(
    const core::StationTable& table, StationNcLayout layout,
    const detail::StationNcWriteLimits& limits) {
  const auto samples_of = [&table](StationIndex i) {
    return table.times(i).size();
  };
  const auto stations = table.stations();
  const std::size_t longest =
      std::ranges::fold_left(stations | std::views::transform(samples_of),
                             std::size_t{0}, std::ranges::max);
  if (longest > limits.max_station_samples) {
    // The first station over the limit is the one named.
    const auto too_long = std::ranges::find_if(stations, [&](StationIndex i) {
      return samples_of(i) > limits.max_station_samples;
    });
    return refuse(FormatErrc::too_many_samples,
                  std::string{table.station(*too_long).id.view()});
  }
  return layout == StationNcLayout::orthogonal ? samples_of(StationIndex{0})
                                               : longest;
}

/// An option text the format can store: UTF-8 without NUL, bounded.
std::expected<void, Error> check_option(std::string_view attribute,
                                        std::string_view text) {
  if (text.size() > StationNcWriteOptions::max_option_bytes or
      text.find('\0') != std::string_view::npos or
      not core::is_valid_utf8(text)) {
    return refuse(FormatErrc::bad_option, ":" + std::string{attribute});
  }
  return {};
}

std::expected<void, Error> check_options(const StationNcWriteOptions& o) {
  if (o.title.empty()) {
    return refuse(FormatErrc::bad_option, ":title");
  }
  using Optional =
      std::pair<std::string_view, const std::optional<std::string>*>;
  const std::array<Optional, 4> optional{{{"institution", &o.institution},
                                          {"source", &o.source},
                                          {"references", &o.references},
                                          {"comment", &o.comment}}};
  auto done = check_option("title", o.title);
  for (const auto& [attribute, text] : optional) {
    if (done and *text) {
      done = check_option(attribute, text->value_or(""));
    }
  }
  return done;
}

std::expected<void, Error> check_collection(const core::StationTable& table) {
  if (table.size() == 0) {
    return refuse(FormatErrc::empty_collection, "station");
  }
  if (table.schema().empty()) {
    return refuse(FormatErrc::no_data_variables, "");
  }
  if (table.total_samples() == 0) {
    return refuse(FormatErrc::no_samples, "");
  }
  return {};
}

/// The table-wide checks, in order; the length of the sample dimension.
std::expected<std::size_t, Error> check_table(
    const core::StationTable& table, const StationNcWriteOptions& options,
    StationNcLayout layout, const detail::StationNcWriteLimits& limits,
    const MaybeDaily& daily) {
  return check_collection(table)
      .and_then([&] { return check_options(options); })
      .and_then([&]() -> std::expected<void, Error> {
        return check_tokens(table.schema(), daily);
      })
      .and_then([&] { return sample_length(table, layout, limits); });
}

/// What a daily file adds: its cell method and statistic code, and the
/// sublocation rows.
std::optional<DailyPlan> plan_daily(const MaybeDaily& daily) {
  if (not daily) {
    return std::nullopt;
  }
  DailyPlan plan{
      .cell_methods = "time: " + std::string{to_string(daily->method)},
      .statistic = std::string{daily->statistic.view()},
      .sublocations = std::nullopt};
  if (std::ranges::any_of(daily->sublocations,
                          [](const auto& s) { return s.has_value(); })) {
    plan.sublocations = core::to_vector(
        daily->sublocations |
        std::views::transform(
            [](const std::optional<core::usgs::Sublocation>& s) {
              return std::string{s ? s->view() : std::string_view{}};
            }));
  }
  return plan;
}

std::expected<Plan, Error> plan_write(
    const core::StationTable& table, const StationNcWriteOptions& options,
    const detail::StationNcWriteLimits& limits, const MaybeDaily& daily) {
  const StationNcLayout layout = choose_layout(table);
  auto samples = check_table(table, options, layout, limits, daily);
  if (not samples) {
    return std::unexpected{std::move(samples).error()};
  }
  auto columns = core::traverse(
      std::views::iota(std::size_t{0}, table.schema().size()),
      [&](std::size_t k) { return plan_column(table, ColumnIndex{k}, daily); });
  if (not columns) {
    return std::unexpected{std::move(columns).error()};
  }
  Plan plan{.layout = layout,
            .samples = *samples,
            .ids = {},
            .names = {},
            .providers = std::nullopt,
            .columns = *std::move(columns),
            .names_substituted = 0,
            .natives_dropped = 0,
            .daily = plan_daily(daily)};
  plan_stations(table, plan);
  return plan;
}

// ---- the body
// -------------------------------------------------------------------

struct TextAtt {
  nc::NcNameRef name;
  std::string_view value;
};

std::expected<void, Error> put_texts(nc::NewFile& file, nc::AttTarget on,
                                     std::span<const TextAtt> atts) {
  for (const TextAtt& att : atts) {
    if (auto done = file.put_att(on, att.name, att.value); not done) {
      return std::unexpected{std::move(done.error())};
    }
  }
  return {};
}

/// Calls each step in order and stops at the first error.
template <class Step, class... Rest>
std::expected<void, Error> in_order(Step&& step, Rest&&... rest) {
  std::expected<void, Error> done = std::forward<Step>(step)();
  if constexpr (sizeof...(Rest) > 0) {
    if (done) {
      return in_order(std::forward<Rest>(rest)...);
    }
  }
  return done;
}

template <class T>
std::expected<void, Error> as_io_error(std::expected<T, NcError> r) {
  if (not r) {
    return std::unexpected{Error{std::move(r.error())}};
  }
  return {};
}

std::size_t longest(std::span<const std::string> texts) {
  // Starts at 1: a dimension cannot be 0 long.
  return std::ranges::fold_left(
      texts |
          std::views::transform([](const std::string& t) { return t.size(); }),
      std::size_t{1}, std::ranges::max);
}

/// The dimensions of the file, in SN 9's order.
struct Dims {
  nc::DimInfo station;
  nc::DimInfo id_len;
  nc::DimInfo name_len;
  std::optional<nc::DimInfo> provider_len;
  std::optional<nc::DimInfo> sublocation_len;  // daily, with a sublocation
  nc::DimInfo sample;                          // `time` or `obs`
  std::optional<nc::DimInfo> nv;               // daily: the bounds' vertices
};

/// The dimension of `name`, when `length` is engaged.
std::expected<std::optional<nc::DimInfo>, Error> optional_dim(
    nc::NewFile& file, nc::NcNameRef name, std::optional<std::size_t> length) {
  if (not length) {
    return std::nullopt;
  }
  return file.define_dim(name, *length).transform_error(lift<Error>);
}

std::expected<Dims, Error> define_dims(nc::NewFile& file, const Plan& plan) {
  const auto dim = [&file](nc::NcNameRef name, std::size_t length) {
    return file.define_dim(name, length).transform_error(lift<Error>);
  };
  const auto longest_of =
      [](const std::optional<std::vector<std::string>>& texts) {
        return texts ? std::optional{longest(*texts)} : std::nullopt;
      };
  const std::optional<std::vector<std::string>> no_texts;
  const auto& sublocations = plan.daily ? plan.daily->sublocations : no_texts;
  // netCDF numbers the dimensions in definition order, so the order is SN 9's.
  auto dims = collect(
      [&] { return dim(sn::station_dim, plan.ids.size()); },
      [&] { return dim(sn::id_len_dim, longest(plan.ids)); },
      [&] { return dim(sn::name_len_dim, longest(plan.names)); },
      [&] {
        return optional_dim(file, sn::provider_len_dim,
                            longest_of(plan.providers));
      },
      [&] {
        return optional_dim(file, sn::sublocation_len_dim,
                            longest_of(sublocations));
      },
      [&] {
        return dim(plan.layout == StationNcLayout::orthogonal ? sn::time_dim
                                                              : sn::obs_dim,
                   plan.samples);
      },
      [&] {
        return optional_dim(
            file, sn::nv_dim,
            plan.daily ? std::optional{sn::bounds_vertices} : std::nullopt);
      });
  if (not dims) {
    return std::unexpected{std::move(dims).error()};
  }
  auto& [station, id_len, name_len, provider_len, sublocation_len, sample, nv] =
      *dims;
  return Dims{.station = std::move(station),
              .id_len = std::move(id_len),
              .name_len = std::move(name_len),
              .provider_len = std::move(provider_len),
              .sublocation_len = std::move(sublocation_len),
              .sample = std::move(sample),
              .nv = std::move(nv)};
}

std::expected<void, Error> define_text_var(nc::NewFile& file,
                                           nc::NcNameRef name,
                                           const nc::DimInfo& station,
                                           const nc::DimInfo& length,
                                           std::span<const TextAtt> atts) {
  const std::array<nc::DimInfo, 2> dims{station, length};
  return as_io_error(file.define_char_var(name, dims)).and_then([&] {
    return put_texts(file, name, atts);
  });
}

std::expected<void, Error> define_station_vars(nc::NewFile& file,
                                               const Dims& d) {
  const std::array<TextAtt, 4> id{
      {{.name = nc::literal("long_name"), .value = "station identifier"},
       {.name = nc::literal("standard_name"), .value = "platform_id"},
       {.name = nc::literal("cf_role"), .value = "timeseries_id"},
       {.name = nc::literal("_Encoding"), .value = "utf-8"}}};
  const std::array<TextAtt, 3> name{
      {{.name = nc::literal("long_name"), .value = "station name"},
       {.name = nc::literal("standard_name"), .value = "platform_name"},
       {.name = nc::literal("_Encoding"), .value = "utf-8"}}};
  const std::array<TextAtt, 2> provider{
      {{.name = nc::literal("long_name"), .value = "data provider"},
       {.name = nc::literal("_Encoding"), .value = "utf-8"}}};
  const std::array<TextAtt, 2> sensor{
      {{.name = nc::literal("long_name"),
        .value = "sensor at the station (USGS sublocation)"},
       {.name = nc::literal("_Encoding"), .value = "utf-8"}}};
  return in_order(
      [&] {
        return define_text_var(file, sn::station_id, d.station, d.id_len, id);
      },
      [&] {
        return define_text_var(file, sn::station_name, d.station, d.name_len,
                               name);
      },
      [&]() -> std::expected<void, Error> {
        if (not d.provider_len) {
          return {};
        }
        return define_text_var(file, sn::station_provider, d.station,
                               *d.provider_len, provider);
      },
      [&]() -> std::expected<void, Error> {
        if (not d.sublocation_len) {
          return {};
        }
        return define_text_var(file, sn::sublocation, d.station,
                               *d.sublocation_len, sensor);
      });
}

std::expected<void, Error> define_coordinate(nc::NewFile& file,
                                             nc::NcNameRef name,
                                             const nc::DimInfo& station,
                                             std::span<const TextAtt> atts) {
  const std::array<nc::DimInfo, 1> dims{station};
  return as_io_error(file.define_var<double>(name, dims, {})).and_then([&] {
    return put_texts(file, name, atts);
  });
}

std::expected<void, Error> define_crs(nc::NewFile& file) {
  const auto number = [&file](nc::NcNameRef att, double value) {
    return [&file, att, value] {
      return as_io_error(
          file.put_att(sn::crs, att, std::array<double, 1>{value}));
    };
  };
  const std::array<TextAtt, 1> mapping{
      {{.name = nc::literal("grid_mapping_name"),
        .value = "latitude_longitude"}}};
  const std::array<TextAtt, 2> wkt{
      {{.name = nc::literal("crs_wkt"), .value = sn::wgs84_wkt},
       {.name = nc::literal("epsg_code"), .value = sn::epsg_4326}}};
  return in_order(
      [&] {
        return as_io_error(file.define_var<std::int32_t>(sn::crs, {}, {}));
      },
      [&] { return put_texts(file, sn::crs, mapping); },
      number("longitude_of_prime_meridian", 0.0),
      number("semi_major_axis", sn::wgs84_semi_major_axis),
      number("inverse_flattening", sn::wgs84_inverse_flattening),
      [&] { return put_texts(file, sn::crs, wkt); });
}

/// (r, c): c = min(n_cols, 65536), r = clamp(65536 / c, 1, n_station).
std::vector<std::size_t> sample_chunks(const Dims& d) {
  const std::size_t c = std::min(d.sample.length, sn::chunk_elements);
  const std::size_t r =
      std::clamp<std::size_t>(sn::chunk_elements / c, 1, d.station.length);
  return {r, c};
}

/// The attributes of `time` (SN 7); a daily file adds its bounds and its
/// basis (SN 16).
std::vector<TextAtt> time_atts(const Plan& plan) {
  std::vector<TextAtt> atts{
      {.name = nc::literal("standard_name"), .value = "time"},
      {.name = nc::literal("long_name"), .value = "time"},
      {.name = nc::literal("units"), .value = sn::time_units},
      {.name = nc::literal("calendar"), .value = sn::calendar},
      {.name = nc::literal("axis"), .value = "T"}};
  if (plan.daily) {
    atts.push_back(
        {.name = nc::literal("bounds"), .value = sn::time_bnds.view()});
    atts.push_back(
        {.name = nc::literal("time_basis"), .value = sn::local_calendar_day});
    atts.push_back(
        {.name = nc::literal("comment"), .value = sn::daily_time_comment});
  }
  return atts;
}

/// `time_bnds` of a daily file: over (time, nv), contiguous like `time`, or
/// over (station, obs, nv), chunked, deflated and padded with fill like it.
/// Its attributes are `time`'s (CF 7.1: a boundary variable inherits them).
std::expected<void, Error> define_bounds(nc::NewFile& file, const Plan& plan,
                                         const Dims& d) {
  if (not d.nv) {
    return {};
  }
  if (plan.layout == StationNcLayout::orthogonal) {
    const std::array<nc::DimInfo, 2> dims{d.sample, *d.nv};
    return as_io_error(file.define_var<double>(sn::time_bnds, dims, {}));
  }
  const std::array<nc::DimInfo, 3> dims{d.station, d.sample, *d.nv};
  std::vector<std::size_t> chunks = sample_chunks(d);
  chunks.push_back(sn::bounds_vertices);
  return as_io_error(
      file.define_var<double>(sn::time_bnds, dims,
                              {.fill = sn::fill_double,
                               .deflate_level = sn::deflate_level,
                               .chunks = std::move(chunks)}));
}

std::expected<void, Error> define_time(nc::NewFile& file, const Plan& plan,
                                       const Dims& d) {
  const std::vector<TextAtt> atts = time_atts(plan);
  if (plan.layout == StationNcLayout::orthogonal) {
    const std::array<nc::DimInfo, 1> dims{d.sample};
    return as_io_error(file.define_var<double>(sn::time, dims, {}))
        .and_then([&] { return put_texts(file, sn::time, atts); })
        .and_then([&] { return define_bounds(file, plan, d); });
  }
  const std::array<nc::DimInfo, 2> dims{d.station, d.sample};
  const std::array<TextAtt, 1> count{
      {{.name = nc::literal("long_name"),
        .value = "number of valid samples in this station time series"}}};
  const std::array<nc::DimInfo, 1> station{d.station};
  return in_order(
      [&] {
        return as_io_error(
            file.define_var<double>(sn::time, dims,
                                    {.fill = sn::fill_double,
                                     .deflate_level = sn::deflate_level,
                                     .chunks = sample_chunks(d)}));
      },
      [&] { return put_texts(file, sn::time, atts); },
      [&] { return define_bounds(file, plan, d); },
      [&] {
        return as_io_error(
            file.define_var<std::int32_t>(sn::obs_count, station, {}));
      },
      [&] { return put_texts(file, sn::obs_count, count); });
}

std::expected<void, Error> define_status(nc::NewFile& file, const ColumnPlan& c,
                                         const nc::NcName& name,
                                         const Dims& d) {
  const std::array<nc::DimInfo, 2> dims{d.station, d.sample};
  const std::string long_name = c.long_name + " wet/dry status";
  const std::array<TextAtt, 2> names{
      {{.name = nc::literal("standard_name"), .value = "status_flag"},
       {.name = nc::literal("long_name"), .value = long_name}}};
  const std::array<TextAtt, 1> meanings{
      {{.name = nc::literal("flag_meanings"), .value = sn::flag_meanings}}};
  const std::array<std::int8_t, 2> flags{sn::status_dry, sn::status_wet};
  return in_order(
      [&] {
        return as_io_error(
            file.define_var<std::int8_t>(name, dims,
                                         {.fill = sn::fill_status,
                                          .deflate_level = sn::deflate_level,
                                          .chunks = sample_chunks(d)}));
      },
      [&] { return put_texts(file, name, names); },
      [&] { return as_io_error(file.put_att(name, "flag_values", flags)); },
      [&] { return put_texts(file, name, meanings); },
      [&] { return as_io_error(file.put_att(name, "valid_range", flags)); });
}

std::expected<void, Error> define_column(nc::NewFile& file, const Plan& plan,
                                         const ColumnPlan& c, const Dims& d) {
  const std::array<nc::DimInfo, 2> dims{d.station, d.sample};
  const bool sensors = plan.daily and plan.daily->sublocations;
  const std::string coordinates =
      std::string{sn::coordinates} +
      (sensors ? " " + std::string{sn::sublocation.view()} : std::string{});
  std::vector<TextAtt> atts{
      {.name = nc::literal("coordinates"), .value = coordinates},
      {.name = nc::literal("grid_mapping"), .value = "crs"}};
  if (c.standard_name) {
    atts.push_back(
        {.name = nc::literal("standard_name"), .value = *c.standard_name});
  }
  atts.push_back({.name = nc::literal("long_name"), .value = c.long_name});
  if (c.units) {
    atts.push_back({.name = nc::literal("units"), .value = *c.units});
  }
  if (c.units_metadata) {
    atts.push_back(
        {.name = nc::literal("units_metadata"), .value = *c.units_metadata});
  }
  if (plan.daily) {
    atts.push_back({.name = nc::literal("cell_methods"),
                    .value = plan.daily->cell_methods});
    atts.push_back({.name = nc::literal("usgs_statistic_id"),
                    .value = plan.daily->statistic});
  }
  if (c.datum) {
    atts.push_back({.name = nc::literal("vertical_datum"), .value = *c.datum});
  }
  if (c.status) {
    atts.push_back({.name = nc::literal("ancillary_variables"),
                    .value = c.status->view()});
  }
  return in_order(
      [&] {
        return as_io_error(
            file.define_var<double>(c.name, dims,
                                    {.fill = sn::fill_double,
                                     .deflate_level = sn::deflate_level,
                                     .chunks = sample_chunks(d)}));
      },
      [&] { return put_texts(file, c.name, atts); },
      [&]() -> std::expected<void, Error> {
        if (not c.status) {
          return {};
        }
        return define_status(file, c, *c.status, d);
      });
}

std::expected<void, Error> define_globals(nc::NewFile& file,
                                          const StationNcWriteOptions& options,
                                          std::chrono::sys_seconds now) {
  const std::string created = std::format("{:%FT%TZ}", now);
  const std::string version =
      std::format("{}.{}", station_nc_version.major, station_nc_version.minor);
  const std::string history =
      std::format("{}: created by MetOceanViewer {} ({} {})", created,
                  core::version(), station_nc_format, version);
  std::vector<TextAtt> atts{
      {.name = nc::literal("Conventions"), .value = sn::conventions},
      {.name = nc::literal("featureType"), .value = sn::feature_type},
      {.name = nc::literal("title"), .value = options.title}};
  const auto optional = [&atts](nc::NcNameRef name,
                                const std::optional<std::string>& value) {
    if (value and not value->empty()) {  // empty is absent
      atts.push_back({.name = name, .value = *value});
    }
  };
  optional("institution", options.institution);
  optional("source", options.source);
  optional("references", options.references);
  optional("comment", options.comment);
  atts.push_back({.name = nc::literal("history"), .value = history});
  atts.push_back({.name = nc::literal("date_created"), .value = created});
  atts.push_back({.name = nc::literal("metoceanviewer_format"),
                  .value = station_nc_format});
  atts.push_back(
      {.name = nc::literal("metoceanviewer_format_version"), .value = version});
  return put_texts(file, nc::global, atts);
}

std::expected<void, Error> define_all(nc::NewFile& file, const Plan& plan,
                                      const Dims& d,
                                      const StationNcWriteOptions& options,
                                      std::chrono::sys_seconds now) {
  const std::array<TextAtt, 4> lat{
      {{.name = nc::literal("standard_name"), .value = "latitude"},
       {.name = nc::literal("long_name"), .value = "station latitude"},
       {.name = nc::literal("units"), .value = "degrees_north"},
       {.name = nc::literal("axis"), .value = "Y"}}};
  const std::array<TextAtt, 4> lon{
      {{.name = nc::literal("standard_name"), .value = "longitude"},
       {.name = nc::literal("long_name"), .value = "station longitude"},
       {.name = nc::literal("units"), .value = "degrees_east"},
       {.name = nc::literal("axis"), .value = "X"}}};
  auto done =
      in_order([&] { return define_station_vars(file, d); },
               [&] { return define_coordinate(file, sn::lat, d.station, lat); },
               [&] { return define_coordinate(file, sn::lon, d.station, lon); },
               [&] { return define_crs(file); },
               [&] { return define_time(file, plan, d); });
  for (const ColumnPlan& c : plan.columns) {
    done = done.and_then([&] { return define_column(file, plan, c, d); });
  }
  return done.and_then([&] { return define_globals(file, options, now); })
      .and_then([&] { return as_io_error(file.end_define()); });
}

// ---- the data
// -----------------------------------------------------------------------

nc::Slab row_slab(std::size_t station, std::size_t n) {
  return {{.start = station, .count = 1}, {.start = 0, .count = n}};
}

std::vector<double> time_values(std::span<const core::Time> times) {
  std::vector<double> out(times.size());
  std::ranges::transform(times, out.begin(), [](core::Time t) {
    return static_cast<double>(t.time_since_epoch().count());
  });
  return out;
}

std::expected<void, Error> put_stations(nc::NewFile& file, const Plan& plan,
                                        const core::StationTable& table) {
  const auto lats = core::to_vector(
      table.stations() | std::views::transform([&table](StationIndex i) {
        return table.station(i).location.lat();
      }));
  const auto lons = core::to_vector(
      table.stations() | std::views::transform([&table](StationIndex i) {
        return table.station(i).location.lon();
      }));
  const nc::Slab all{{.start = 0, .count = table.size()}};
  return in_order(
      [&] { return as_io_error(file.put_char_rows(sn::station_id, plan.ids)); },
      [&] {
        return as_io_error(file.put_char_rows(sn::station_name, plan.names));
      },
      [&]() -> std::expected<void, Error> {
        if (not plan.providers) {
          return {};
        }
        return as_io_error(
            file.put_char_rows(sn::station_provider, *plan.providers));
      },
      [&]() -> std::expected<void, Error> {
        if (not plan.daily or not plan.daily->sublocations) {
          return {};
        }
        return as_io_error(
            file.put_char_rows(sn::sublocation, *plan.daily->sublocations));
      },
      [&] { return as_io_error(file.put(sn::lat, lats, all)); },
      [&] { return as_io_error(file.put(sn::lon, lons, all)); });
}

/// The cells of the days at `times` (each a day's 00:00): [t, t + 1 day),
/// interleaved as `time_bnds` stores them. Exact: both are even numbers of
/// milliseconds below 2^54, where every even integer is a double.
std::vector<double> day_bounds(std::span<const core::Time> times) {
  std::vector<double> out;
  out.reserve(times.size() * sn::bounds_vertices);
  for (const core::Time t : times) {
    const std::int64_t start = t.time_since_epoch().count();
    out.push_back(static_cast<double>(start));
    out.push_back(static_cast<double>(start + detail::ms_per_day));
  }
  return out;
}

/// The times of one row (station `i` of the incomplete layout, or the
/// orthogonal axis) and, in a daily file, their bounds.
std::expected<void, Error> put_time_row(nc::NewFile& file, const Plan& plan,
                                        std::span<const core::Time> times,
                                        std::optional<std::size_t> station) {
  const nc::Slab slab = station ? row_slab(*station, times.size())
                                : nc::Slab{{.start = 0, .count = times.size()}};
  auto done = as_io_error(file.put(sn::time, time_values(times), slab));
  if (not done or not plan.daily) {
    return done;
  }
  nc::Slab cells = slab;
  cells.push_back({.start = 0, .count = sn::bounds_vertices});
  return as_io_error(file.put(sn::time_bnds, day_bounds(times), cells));
}

std::expected<void, Error> put_times(nc::NewFile& file, const Plan& plan,
                                     const core::StationTable& table) {
  if (plan.layout == StationNcLayout::orthogonal) {
    return put_time_row(file, plan, table.times(StationIndex{0}), std::nullopt);
  }
  for (const StationIndex i : table.stations()) {
    const std::span<const core::Time> times = table.times(i);
    if (times.empty()) {
      continue;  // the padding is left unwritten: it reads as fill
    }
    if (auto done = put_time_row(file, plan, times, i.value()); not done) {
      return done;
    }
  }
  const auto counts = core::to_vector(
      table.stations() | std::views::transform([&table](StationIndex i) {
        return static_cast<std::int32_t>(table.times(i).size());
      }));
  return as_io_error(
      file.put(sn::obs_count, counts, {{.start = 0, .count = counts.size()}}));
}

std::int8_t status_of(const core::Sample& s) {
  if (s.is_dry()) {
    return sn::status_dry;
  }
  return s.is_value() ? sn::status_wet : sn::fill_status;
}

std::expected<void, Error> put_column(nc::NewFile& file, const ColumnPlan& c,
                                      const core::StationTable& table) {
  for (const StationIndex i : table.stations()) {
    const std::span<const core::Sample> samples = table.column(i, c.column);
    if (samples.empty()) {
      continue;
    }
    std::vector<double> values(samples.size());
    std::ranges::transform(
        samples, values.begin(),
        [&c](const core::Sample& s) { return stored(s, c.map); });
    const nc::Slab slab = row_slab(i.value(), samples.size());
    if (auto done = as_io_error(file.put(c.name, values, slab)); not done) {
      return done;
    }
    if (not c.status) {
      continue;
    }
    std::vector<std::int8_t> flags(samples.size());
    std::ranges::transform(samples, flags.begin(), status_of);
    if (auto done = as_io_error(file.put(*c.status, flags, slab)); not done) {
      return done;
    }
  }
  return {};
}

std::expected<void, Error> write_body(nc::NewFile& file, const Plan& plan,
                                      const core::StationTable& table,
                                      const StationNcWriteOptions& options,
                                      std::chrono::sys_seconds now,
                                      const StopToken& stop) {
  auto done = define_dims(file, plan)
                  .and_then([&](const Dims& d) {
                    return define_all(file, plan, d, options, now);
                  })
                  .and_then([&] { return put_stations(file, plan, table); })
                  .and_then([&] { return put_times(file, plan, table); });
  // Between the columns, the large writes: a stop abandons the file.
  for (const ColumnPlan& c : plan.columns) {
    done = done.and_then([&]() -> std::expected<void, Error> {
      if (stop.stop_requested()) {
        return std::unexpected{Error{Cancelled{}}};
      }
      return put_column(file, c, table);
    });
  }
  return done;
}

}  // namespace

StationNcLayout choose_layout(const core::StationTable& table) noexcept {
  return table.single_axis() ? StationNcLayout::orthogonal
                             : StationNcLayout::incomplete;
}

namespace detail {

namespace station_nc {

std::expected<std::vector<Warning>, Error> validate_table(
    const core::StationTable& table, const StationNcWriteOptions& options,
    const StationNcWriteLimits& limits, const MaybeDaily& daily) {
  return plan_write(table, options, limits, daily).transform(warnings_of);
}

std::expected<std::vector<Warning>, Error> write_table(
    const std::filesystem::path& path, const core::StationTable& table,
    const StationNcWriteOptions& options, std::chrono::sys_seconds now,
    const MaybeDaily& daily, const WriteControl& control) {
  auto plan = plan_write(table, options, {}, daily);
  if (not plan) {
    return std::unexpected{std::move(plan).error()};
  }
  auto written = nc::detail::write_netcdf_atomic_impl(
      path, ReadLimits{},
      [&](nc::NewFile& file) {
        return write_body(file, *plan, table, options, now, control.stop);
      },
      control.fault, control.stop);
  if (not written) {
    return std::unexpected{std::move(written).error()};
  }
  return warnings_of(*plan);
}

}  // namespace station_nc

std::expected<std::vector<Warning>, Error> validate_station_netcdf(
    const core::StationTable& table, const StationNcWriteOptions& options,
    const StationNcWriteLimits& limits) {
  return station_nc::validate_table(table, options, limits, std::nullopt);
}

std::expected<std::vector<Warning>, Error> write_station_netcdf(
    const std::filesystem::path& path, const core::StationTable& table,
    const StationNcWriteOptions& options, std::chrono::sys_seconds now,
    const FaultInjector& fault) {
  return station_nc::write_table(path, table, options, now, std::nullopt,
                                 {.fault = fault, .stop = {}});
}

}  // namespace detail

std::expected<void, FormatError> check_station_netcdf_schema(
    std::span<const core::SeriesMeta> schema) {
  auto checked = check_tokens(schema, std::nullopt);
  for (const core::SeriesMeta& meta : schema) {
    if (not checked) {
      break;
    }
    checked = target_unit(meta, std::nullopt).transform([](const Target&) {});
  }
  return checked;
}

std::expected<std::vector<Warning>, Error> validate_station_netcdf(
    const core::StationTable& table, const StationNcWriteOptions& options) {
  return detail::validate_station_netcdf(table, options, {});
}

std::expected<std::vector<Warning>, Error> write_station_netcdf(
    const std::filesystem::path& path, const core::StationTable& table,
    const StationNcWriteOptions& options, std::chrono::sys_seconds now,
    const StopToken& stop) {
  return detail::station_nc::write_table(
      path, table, options, now, std::nullopt, {.fault = {}, .stop = stop});
}

}  // namespace mov::io
