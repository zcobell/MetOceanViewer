// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// `fetch` and `stations` as typed commands (docs/providers-design.md
// section 9.1, docs/cli.md).

#include "network_args.hpp"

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
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "args.hpp"
#include "mov/cli/command.hpp"
#include "mov/cli/coops_products.hpp"
#include "mov/cli/describe.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/ascii.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/joined.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/network.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/traverse.hpp"
#include "mov/core/type_list.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/steps.hpp"
#include "mov/io/detail/text.hpp"
#include "mov/io/wire/ndbc.hpp"

namespace mov::cli::args {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;
namespace cu = core::usgs;

using Options = std::span<const OptionSpec>;

/// The first option of `options` that was given, as a usage error saying
/// why it does not apply; nothing when none was given.
std::expected<void, UsageError> refuse(const CommandSpec& command,
                                       const Scanned& scanned, Options options,
                                       std::string_view why) {
  const auto given = std::ranges::find_if(
      options, [&scanned](const OptionSpec& o) { return scanned.has(o); });
  if (given == options.end()) {
    return {};
  }
  return Usage{usage(UsageErrc::not_applicable, command, given->name, why)};
}

std::expected<std::string_view, UsageError> required(const CommandSpec& command,
                                                     const Scanned& scanned,
                                                     const OptionSpec& option,
                                                     std::string_view what) {
  const auto value = scanned.value(option);
  if (not value) {
    return Usage{
        usage(UsageErrc::missing_argument, command, option.name, what)};
  }
  return *value;
}

/// No positional beyond the first `allowed`.
std::expected<void, UsageError> no_extra(const CommandSpec& command,
                                         const Scanned& scanned,
                                         std::size_t allowed) {
  if (scanned.positionals.size() > allowed) {
    return Usage{usage(UsageErrc::extra_argument, command,
                       scanned.positionals[allowed])};
  }
  return {};
}

std::expected<std::vector<double>, io::detail::NumberError> numbers(
    std::string_view text) {
  return core::traverse(split_commas(text), &io::detail::parse_double);
}

// ---- providers and station types ------------------------------------------

/// A network's word with its article, for a message.
std::string a_network(core::DataSource network) {
  constexpr std::array with_an{core::DataSource::ndbc, core::DataSource::eccc,
                               core::DataSource::ioos};
  return std::format("{} {}",
                     std::ranges::contains(with_an, network) ? "an" : "a",
                     network_word(network));
}

/// The network that `word` names, of those the program serves.
std::expected<core::DataSource, UsageError> network_of(
    const CommandSpec& command, std::string_view word,
    std::string_view option) {
  std::optional<core::DataSource> network;
  std::ignore = core::any_of_types(core::Networks{}, [&]<class P>() {
    if (network_word(P::source) != word) {
      return false;
    }
    network = P::source;
    return true;
  });
  if (not network) {
    return Usage{bad_value(command, option, word, network_choices())};
  }
  return *network;
}

/// `f.template operator()<P>()` of the network P whose source is `network`
/// (of network_of, so there is one).
template <class F>
auto for_network(core::DataSource network, F f) {
  std::optional<decltype(f.template operator()<Coops>())> out;
  std::ignore = core::any_of_types(core::Networks{}, [&]<class P>() {
    if (P::source != network) {
      return false;
    }
    out.emplace(f.template operator()<P>());
    return true;
  });
  if (not out) {
    std::unreachable();
  }
  return *std::move(out);
}

/// P's station-type names, for a message: "water_level, met, air_gap,
/// predictions". `--type` takes a name or the whole token
/// ("noaa_coops.water_level"); the command already names the provider.
template <core::Provider P>
std::string type_token_list() {
  return core::joined(core::station_types_of<P>() |
                          std::views::transform([](core::StationType t) {
                            return core::name_of(t);
                          }),
                      ", ");
}

/// What `--type` takes for P, said for a token that is not one of P's types.
template <core::Provider P>
std::string type_expected(const core::StationTypeTokenError& error) {
  const std::string_view word = network_word(P::source);
  return std::visit(
      core::Overloaded{[&](core::UnknownTypeToken) {
                         return std::format("{} types, separated by commas: {}",
                                            word, type_token_list<P>());
                       },
                       [&](core::OtherProviderTypeToken other) {
                         return std::format("{} type; {} types: {}",
                                            a_network(other.owner), word,
                                            type_token_list<P>());
                       }},
      error);
}

/// `--type T[,T...]`: each a type of P's stations, once; all of P's types
/// when not given (decision 91).
template <core::Provider P>
std::expected<core::TypeSet, UsageError> parse_types(const CommandSpec& command,
                                                     const Scanned& scanned) {
  const auto value = scanned.value(type_option);
  if (not value) {
    return core::every_type_of<P>();
  }
  // split_commas("") has no part, which would filter by no type and so
  // select nothing: refused as a token no type has.
  if (value->empty()) {
    return Usage{bad_value(command, type_option.name, *value,
                           type_expected<P>(core::UnknownTypeToken{}))};
  }
  core::TypeSet out;
  for (const std::string_view part : split_commas(*value)) {
    const auto type = core::parse_station_type<P>(part);
    if (not type) {
      return Usage{bad_value(command, type_option.name, part,
                             type_expected<P>(type.error()))};
    }
    if (out.contains(*type)) {
      return Usage{
          bad_value(command, type_option.name, part, "each type once")};
    }
    out.insert(*type);
  }
  return out;
}

// ---- selections -------------------------------------------------------------

template <core::Provider P>
std::expected<StationList<P>, UsageError> parse_ids(const CommandSpec& command,
                                                    std::string_view value) {
  constexpr std::string_view expected =
      "station ids of the provider, separated by commas";
  StationList<P> out;
  for (const std::string_view part : split_commas(value)) {
    auto id = core::StationId<P>::make(part);
    if (not id) {
      return Usage{bad_value(command, station_option.name, part, expected)};
    }
    if (std::ranges::contains(out.ids, *id)) {
      return Usage{
          bad_value(command, station_option.name, part, "each station once")};
    }
    out.ids.push_back(*std::move(id));
  }
  return out;
}

std::expected<BoundingBox, UsageError> parse_bbox(const CommandSpec& command,
                                                  std::string_view value) {
  constexpr std::string_view expected =
      "W,S,E,N in degrees, west < east within [-180, 180] and south < "
      "north within [-90, 90]";
  const auto n = numbers(value);
  if (not n or n->size() != 4) {
    return Usage{bad_value(command, bbox_option.name, value, expected)};
  }
  const auto box = BoundingBox::make((*n)[0], (*n)[1], (*n)[2], (*n)[3]);
  if (not box) {
    return Usage{bad_value(command, bbox_option.name, value, expected)};
  }
  return *box;
}

std::expected<Near, UsageError> parse_near(const CommandSpec& command,
                                           std::string_view value) {
  constexpr std::string_view expected =
      "LON,LAT[,KM] in degrees, and a positive radius in kilometers";
  const auto n = numbers(value);
  if (not n or n->size() < 2 or n->size() > 3) {
    return Usage{bad_value(command, near_option.name, value, expected)};
  }
  const auto point = core::Location::make({.lat = (*n)[1], .lon = (*n)[0]});
  const bool radius_ok = n->size() == 2 or (*n)[2] > 0.0;
  if (not point or not radius_ok) {
    return Usage{bad_value(command, near_option.name, value, expected)};
  }
  const std::optional<core::Length> radius =
      n->size() == 3 ? std::optional{core::Length::in(
                           (*n)[2], core::LengthUnit::kilometer)}
                     : std::nullopt;
  return Near{.point = *point, .radius = radius};
}

/// One selection: nullopt when none is given; two are a usage error.
template <core::Provider P>
std::expected<std::optional<Selection<P>>, UsageError> parse_selection(
    const CommandSpec& command, const Scanned& scanned) {
  constexpr std::array choices{station_option, stations_file_option,
                               bbox_option, near_option};
  const auto given = std::ranges::count_if(
      choices, [&](const OptionSpec& o) { return scanned.has(o); });
  if (given > 1) {
    return Usage{
        usage(UsageErrc::not_applicable, command,
              std::ranges::find_if(
                  choices, [&](const OptionSpec& o) { return scanned.has(o); })
                  ->name,
              "give one of --station, --stations-file, --bbox and "
              "--near")};
  }
  using Out = std::optional<Selection<P>>;
  if (const auto v = scanned.value(station_option)) {
    return parse_ids<P>(command, *v).transform([](StationList<P> s) {
      return Out{std::move(s)};
    });
  }
  if (const auto v = scanned.value(stations_file_option)) {
    return non_empty(command, stations_file_option.name, *v)
        .transform([](std::string_view f) {
          return Out{StationsFile{.path = to_path(f)}};
        });
  }
  if (const auto v = scanned.value(bbox_option)) {
    return parse_bbox(command, *v).transform([](BoundingBox b) {
      return Out{b};
    });
  }
  if (const auto v = scanned.value(near_option)) {
    return parse_near(command, *v).transform([](Near n) { return Out{n}; });
  }
  return Out{};
}

template <core::Provider P>
std::expected<Selection<P>, UsageError> required_selection(
    const CommandSpec& command, const Scanned& scanned) {
  auto selection = parse_selection<P>(command, scanned);
  if (not selection) {
    return Usage{std::move(selection).error()};
  }
  if (not *selection) {
    return Usage{usage(UsageErrc::missing_argument, command, "SELECTION",
                       "--station, --stations-file, --bbox or --near")};
  }
  return **std::move(selection);
}

/// A fetch's `--type T[,T...]` (decision 90): an area's candidates. Named
/// stations are taken whatever their types, so with them it is refused.
template <core::Provider P>
std::expected<core::TypeSet, UsageError> area_types(
    const CommandSpec& command, const Scanned& scanned,
    const Selection<P>& selection) {
  const bool area = std::holds_alternative<BoundingBox>(selection) or
                    std::holds_alternative<Near>(selection);
  if (scanned.has(type_option) and not area) {
    return Usage{usage(UsageErrc::not_applicable, command, type_option.name,
                       "with --bbox or --near only")};
  }
  return parse_types<P>(command, scanned);
}

// ---- times ------------------------------------------------------------------

std::expected<core::TimeRange, UsageError> parse_range(
    const CommandSpec& command, const Scanned& scanned) {
  const auto start =
      required(command, scanned, start_option, "the first time, ISO 8601 UTC")
          .and_then([&](std::string_view v) {
            return parse_time(command, start_option.name, v);
          });
  if (not start) {
    return Usage{start.error()};
  }
  const auto end = required(command, scanned, end_option,
                            "the end time (exclusive), ISO 8601 UTC")
                       .and_then([&](std::string_view v) {
                         return parse_time(command, end_option.name, v);
                       });
  if (not end) {
    return Usage{end.error()};
  }
  const auto range = core::TimeRange::make(*start, *end);
  if (not range) {
    return Usage{bad_value(command, end_option.name,
                           scanned.value(end_option).value_or(""),
                           "a time after --start")};
  }
  return *range;
}

/// `YYYY-MM-DD`, a real date, straight to a local day (D34: no time of
/// day, no zone).
std::optional<std::chrono::local_days> parse_day(std::string_view text) {
  const bool shape = text.size() == 10 and text[4] == '-' and text[7] == '-';
  if (not shape) {
    return std::nullopt;
  }
  const auto y = io::detail::parse_int<int>(text.substr(0, 4));
  const auto m = io::detail::parse_int<unsigned>(text.substr(5, 2));
  const auto d = io::detail::parse_int<unsigned>(text.substr(8, 2));
  if (not y or not m or not d) {
    return std::nullopt;
  }
  const std::chrono::year_month_day ymd{
      std::chrono::year{*y}, std::chrono::month{*m}, std::chrono::day{*d}};
  if (not ymd.ok()) {
    return std::nullopt;
  }
  return std::chrono::local_days{ymd};
}

std::expected<core::DayRange, UsageError> parse_days(const CommandSpec& command,
                                                     const Scanned& scanned) {
  constexpr std::string_view expected =
      "a date YYYY-MM-DD (daily values are calendar days, not times)";
  std::array<std::chrono::local_days, 2> days{};
  const std::array options{start_option, end_option};
  for (std::size_t i = 0; i < options.size(); ++i) {
    const auto text = required(command, scanned, options[i], expected);
    if (not text) {
      return Usage{text.error()};
    }
    const auto day = parse_day(*text);
    if (not day) {
      return Usage{bad_value(command, options[i].name, *text, expected)};
    }
    days[i] = *day;
  }
  const auto range = core::DayRange::make(days[0], days[1]);
  if (not range) {
    return Usage{bad_value(command, end_option.name,
                           scanned.value(end_option).value_or(""),
                           "a date after --start (the end is exclusive)")};
  }
  return *range;
}

// ---- how it runs ------------------------------------------------------------

std::expected<std::chrono::seconds, UsageError> parse_timeout(
    const CommandSpec& command, std::string_view value) {
  constexpr std::size_t max_seconds = 7 * 24 * 3600;
  const auto seconds = parse_index(value);
  if (not seconds or *seconds == 0 or *seconds > max_seconds) {
    return Usage{bad_value(command, timeout_option.name, value,
                           "whole seconds, 1 to 604800")};
  }
  return std::chrono::seconds{static_cast<std::int64_t>(*seconds)};
}

std::expected<std::filesystem::path, UsageError> path_of(
    const CommandSpec& command, std::string_view option,
    std::string_view value) {
  return non_empty(command, option, value).transform(to_path);
}

std::expected<NetworkRunOptions, UsageError> parse_network(
    const CommandSpec& command, const Scanned& scanned) {
  NetworkRunOptions out;
  out.strictness = scanned.has(partial_option) ? fetch::Strictness::lenient
                                               : fetch::Strictness::strict;
  const auto path = [&](const OptionSpec& option) {
    return [&](std::string_view v) { return path_of(command, option.name, v); };
  };
  if (auto r =
          assign(out.catalog, scanned, catalog_option, path(catalog_option));
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.timeout, scanned, timeout_option,
                      [&](auto v) { return parse_timeout(command, v); });
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.api_key_file, scanned, api_key_file_option,
                      path(api_key_file_option));
      not r) {
    return Usage{r.error()};
  }
  if (auto r = assign(out.record_cassette, scanned, record_cassette_option,
                      path(record_cassette_option));
      not r) {
    return Usage{r.error()};
  }
  return out;
}

std::expected<std::uint64_t, UsageError> parse_max_samples(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value(max_samples_option);
  if (not value) {
    return default_max_samples;
  }
  const auto n = parse_index(*value);
  if (not n or *n == 0) {
    return Usage{bad_value(command, max_samples_option.name, *value,
                           "a positive number of samples")};
  }
  return std::uint64_t{*n};
}

// ---- --units ----------------------------------------------------------------

constexpr std::array unit_system_words{
    unit_system_word(core::UnitSystem::metric),
    unit_system_word(core::UnitSystem::english)};

std::expected<std::optional<core::UnitSystem>, UsageError> parse_unit_system(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value(units_option);
  if (not value) {
    return std::optional<core::UnitSystem>{};
  }
  return one_of<core::UnitSystem>(command, units_option.name, *value,
                                  unit_system_words, "metric or english")
      .transform([](core::UnitSystem system) {
        return std::optional<core::UnitSystem>{system};
      });
}

constexpr std::array<std::string_view, 3> progress_words{"never", "auto",
                                                         "always"};
static_assert(static_cast<std::size_t>(ProgressMode::always) + 1 ==
              progress_words.size());
// A bare --progress is a word of the option.
static_assert(std::ranges::contains(progress_words, progress_option.bare));

std::expected<ProgressMode, UsageError> parse_progress(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value(progress_option);
  if (not value) {
    return ProgressMode::never;
  }
  return one_of<ProgressMode>(command, progress_option.name, *value,
                              progress_words, "always, auto or never");
}

/// Station netCDF stores the registry's canonical units, which are metric
/// (docs/station-netcdf.md section 6): English units cannot go there.
/// `output` is the checked -o, of a dry run too (nullopt: none given).
std::expected<void, UsageError> units_fit(const CommandSpec& command,
                                          std::optional<core::UnitSystem> units,
                                          const std::optional<Output>& output) {
  const auto* file = output ? std::get_if<FileOutput>(&*output) : nullptr;
  if (units != core::UnitSystem::english or file == nullptr or
      file->format != OutputFormat::netcdf) {
    return {};
  }
  return Usage{usage(UsageErrc::not_applicable, command, units_option.name,
                     "station netCDF stores the canonical metric units; "
                     "write CSV, JSON or IMEDS for English units")};
}

// ---- fetch coops ------------------------------------------------------------

constexpr std::array coops_refused{
    parameter_option, series_option, sublocation_option, daily_option,
    statistic_option, column_option, api_key_file_option};

std::string product_list() { return core::joined(coops_product_names(), ", "); }

std::string datum_list() { return core::joined(coops_datum_names(), ", "); }

UsageError product_error(const CommandSpec& command, const Scanned& scanned,
                         std::string_view product, CoopsProductErrc code) {
  switch (code) {
    case CoopsProductErrc::unknown_product:
      return bad_value(command, product_option.name, product,
                       std::format("one of {}", product_list()));
    case CoopsProductErrc::interval_not_allowed:
      return bad_value(
          command, interval_option.name,
          scanned.value(interval_option).value_or(""),
          std::format("{} takes {}", product, allowed_intervals(product)));
    case CoopsProductErrc::interval_refused:
      return usage(UsageErrc::not_applicable, command, interval_option.name,
                   std::format("{} has no interval", product));
    case CoopsProductErrc::datum_required:
      return usage(UsageErrc::missing_argument, command, datum_option.name,
                   std::format("{} needs a datum, one the station serves: {}",
                               product, datum_list()));
    case CoopsProductErrc::datum_refused:
      break;
  }
  return usage(UsageErrc::not_applicable, command, datum_option.name,
               std::format("{} has no datum", product));
}

std::expected<CoopsChoice, UsageError> parse_coops_choice(
    const CommandSpec& command, const Scanned& scanned) {
  const auto product = required(command, scanned, product_option,
                                std::format("one of {}", product_list()));
  if (not product) {
    return Usage{product.error()};
  }
  std::optional<core::coops::Datum> datum;
  if (const auto text = scanned.value(datum_option)) {
    datum = parse_coops_datum(*text);
    if (not datum) {
      return Usage{bad_value(command, datum_option.name, *text,
                             std::format("one of {}", datum_list()))};
    }
  }
  auto choice = coops_product(*product, scanned.value(interval_option), datum);
  if (not choice) {
    return Usage{product_error(command, scanned, *product, choice.error())};
  }
  return *std::move(choice);
}

std::expected<FetchTarget, UsageError> to_coops(const CommandSpec& command,
                                                const Scanned& scanned) {
  if (auto r = refuse(command, scanned, coops_refused, "not a CO-OPS option");
      not r) {
    return Usage{r.error()};
  }
  auto selection = required_selection<Coops>(command, scanned);
  if (not selection) {
    return Usage{std::move(selection).error()};
  }
  const auto types = area_types<Coops>(command, scanned, *selection);
  if (not types) {
    return Usage{types.error()};
  }
  auto choice = parse_coops_choice(command, scanned);
  if (not choice) {
    return Usage{std::move(choice).error()};
  }
  const auto range = parse_range(command, scanned);
  if (not range) {
    return Usage{range.error()};
  }
  return FetchTarget{CoopsFetch{.selection = *std::move(selection),
                                .types = *types,
                                .choice = *std::move(choice),
                                .range = *range}};
}

// ---- fetch usgs -------------------------------------------------------------

constexpr std::array usgs_refused{product_option, interval_option, datum_option,
                                  column_option};

std::expected<cu::StatisticId, UsageError> parse_statistic(
    const CommandSpec& command, std::string_view value) {
  if (value == "mean") {
    return cu::StatisticId::mean();
  }
  if (value == "min") {
    return cu::StatisticId::minimum();
  }
  if (value == "max") {
    return cu::StatisticId::maximum();
  }
  const auto code = cu::StatisticId::make(value);
  if (not code) {
    return Usage{bad_value(command, statistic_option.name, value,
                           "mean, min, max or a 5-digit statistic code")};
  }
  return *code;
}

std::expected<std::optional<cu::Sublocation>, UsageError> parse_sublocation(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value(sublocation_option);
  if (not value) {
    return std::optional<cu::Sublocation>{};
  }
  auto sub = cu::Sublocation::make(std::string{*value});
  if (not sub) {
    return Usage{bad_value(command, sublocation_option.name, *value,
                           "USGS's sublocation name, such as Headwater")};
  }
  return std::optional<cu::Sublocation>{*std::move(sub)};
}

std::expected<cu::ParameterCode, UsageError> parse_parameter(
    const CommandSpec& command, std::string_view value) {
  const auto code = cu::ParameterCode::make(value);
  if (not code) {
    return Usage{bad_value(command, parameter_option.name, value,
                           "a 5-digit USGS parameter code, such as 00060")};
  }
  return *code;
}

std::expected<cu::ByTimeSeries, UsageError> parse_series_id(
    const CommandSpec& command, std::string_view value) {
  const auto id = cu::TimeSeriesId::make(value);
  if (not id) {
    return Usage{bad_value(command, series_option.name, value,
                           "a USGS time series id: 32 lower-case hex digits")};
  }
  return cu::ByTimeSeries{.id = *id};
}

/// --parameter or --series, one of them.
std::expected<void, UsageError> one_series(const CommandSpec& command,
                                           const Scanned& scanned) {
  if (scanned.has(parameter_option) and scanned.has(series_option)) {
    return Usage{usage(UsageErrc::not_applicable, command, series_option.name,
                       "give --parameter or --series, not both")};
  }
  if (not scanned.has(parameter_option) and not scanned.has(series_option)) {
    return Usage{usage(UsageErrc::missing_argument, command,
                       "--parameter or --series",
                       "which series of the site to fetch")};
  }
  if (scanned.has(series_option)) {
    return refuse(command, scanned,
                  std::array{sublocation_option, statistic_option},
                  "a series names its sublocation and statistic");
  }
  return {};
}

std::expected<UsgsQuery, UsageError> continuous_query(
    const CommandSpec& command, const Scanned& scanned) {
  if (auto r = refuse(command, scanned, std::array{statistic_option},
                      "instantaneous values have no statistic (use --daily)");
      not r) {
    return Usage{r.error()};
  }
  const auto range = parse_range(command, scanned);
  if (not range) {
    return Usage{range.error()};
  }
  if (const auto v = scanned.value(series_option)) {
    return parse_series_id(command, *v).transform([&](cu::ByTimeSeries s) {
      return UsgsQuery{UsgsContinuousQuery{.series = s, .range = *range}};
    });
  }
  auto sub = parse_sublocation(command, scanned);
  if (not sub) {
    return Usage{std::move(sub).error()};
  }
  return parse_parameter(command, scanned.value(parameter_option).value_or(""))
      .transform([&](cu::ParameterCode p) {
        return UsgsQuery{UsgsContinuousQuery{
            .series =
                cu::ByParameter{.parameter = p, .sublocation = *std::move(sub)},
            .range = *range}};
      });
}

std::expected<UsgsQuery, UsageError> daily_by_parameter(
    const CommandSpec& command, const Scanned& scanned, core::DayRange days) {
  const auto parameter =
      parse_parameter(command, scanned.value(parameter_option).value_or(""));
  if (not parameter) {
    return Usage{parameter.error()};
  }
  const auto statistic =
      required(command, scanned, statistic_option,
               "the daily statistic: mean, min, max or a code")
          .and_then(
              [&](std::string_view v) { return parse_statistic(command, v); });
  if (not statistic) {
    return Usage{statistic.error()};
  }
  auto sub = parse_sublocation(command, scanned);
  if (not sub) {
    return Usage{std::move(sub).error()};
  }
  return UsgsQuery{UsgsDailyQuery{
      .series = cu::DailyByParameter{.parameter = *parameter,
                                     .statistic = *statistic,
                                     .sublocation = *std::move(sub)},
      .days = days}};
}

std::expected<UsgsQuery, UsageError> daily_query(const CommandSpec& command,
                                                 const Scanned& scanned) {
  const auto days = parse_days(command, scanned);
  if (not days) {
    return Usage{days.error()};
  }
  if (const auto v = scanned.value(series_option)) {
    return parse_series_id(command, *v).transform([&](cu::ByTimeSeries s) {
      return UsgsQuery{UsgsDailyQuery{.series = s, .days = *days}};
    });
  }
  return daily_by_parameter(command, scanned, *days);
}

std::expected<FetchTarget, UsageError> to_usgs(const CommandSpec& command,
                                               const Scanned& scanned) {
  if (auto r = refuse(command, scanned, usgs_refused, "not a USGS option");
      not r) {
    return Usage{r.error()};
  }
  auto selection = required_selection<Usgs>(command, scanned);
  if (not selection) {
    return Usage{std::move(selection).error()};
  }
  const auto types = area_types<Usgs>(command, scanned, *selection);
  if (not types) {
    return Usage{types.error()};
  }
  if (auto r = one_series(command, scanned); not r) {
    return Usage{r.error()};
  }
  auto query = scanned.has(daily_option) ? daily_query(command, scanned)
                                         : continuous_query(command, scanned);
  if (not query) {
    return Usage{std::move(query).error()};
  }
  return FetchTarget{UsgsFetch{.selection = *std::move(selection),
                               .types = *types,
                               .query = *std::move(query)}};
}

// ---- fetch ndbc -------------------------------------------------------------

constexpr std::array ndbc_refused{
    product_option,   interval_option,  datum_option,
    parameter_option, series_option,    sublocation_option,
    daily_option,     statistic_option, api_key_file_option};

std::string token_list() {
  return core::joined(io::wire::ndbc::stdmet_tokens(), ", ");
}

std::expected<std::vector<core::QuantityId>, UsageError> parse_columns(
    const CommandSpec& command, const Scanned& scanned) {
  std::vector<core::QuantityId> out;
  const auto value = scanned.value(column_option);
  if (not value) {
    return out;
  }
  for (const std::string_view part : split_commas(*value)) {
    std::string upper{part};
    std::ranges::transform(upper, upper.begin(), core::ascii::to_upper);
    auto quantity = io::wire::ndbc::stdmet_quantity(upper);
    if (not quantity) {
      return Usage{
          bad_value(command, column_option.name, part,
                    std::format("standard-met columns: {}", token_list()))};
    }
    if (std::ranges::contains(out, *quantity)) {
      return Usage{
          bad_value(command, column_option.name, part, "each column once")};
    }
    out.push_back(*std::move(quantity));
  }
  return out;
}

std::expected<FetchTarget, UsageError> to_ndbc(const CommandSpec& command,
                                               const Scanned& scanned) {
  if (auto r = refuse(command, scanned, ndbc_refused, "not an NDBC option");
      not r) {
    return Usage{r.error()};
  }
  auto selection = required_selection<Ndbc>(command, scanned);
  if (not selection) {
    return Usage{std::move(selection).error()};
  }
  const auto types = area_types<Ndbc>(command, scanned, *selection);
  if (not types) {
    return Usage{types.error()};
  }
  const auto range = parse_range(command, scanned);
  if (not range) {
    return Usage{range.error()};
  }
  auto columns = parse_columns(command, scanned);
  if (not columns) {
    return Usage{std::move(columns).error()};
  }
  return FetchTarget{NdbcFetch{.selection = *std::move(selection),
                               .types = *types,
                               .range = *range,
                               .columns = *std::move(columns)}};
}

// ---- fetch of a plain gauge network -----------------------------------------

constexpr std::array gauge_refused{
    product_option, interval_option,  parameter_option, sublocation_option,
    daily_option,   statistic_option, column_option,    api_key_file_option};

std::expected<std::optional<core::gauge::SeriesKeys>, UsageError> parse_keys(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value(series_option);
  if (not value) {
    return std::optional<core::gauge::SeriesKeys>{};
  }
  auto keys = core::traverse(
      split_commas(*value),
      [&](std::string_view part)
          -> std::expected<core::gauge::SeriesKey, UsageError> {
        auto key = core::gauge::SeriesKey::make(std::string{part});
        if (not key) {
          return Usage{bad_value(command, series_option.name, part,
                                 "keys that 'stations show' lists, separated "
                                 "by commas")};
        }
        return *std::move(key);
      });
  if (not keys) {
    return Usage{std::move(keys).error()};
  }
  auto made = core::gauge::SeriesKeys::make(*std::move(keys));
  if (not made) {
    return Usage{bad_value(command, series_option.name, *value,
                           "keys that 'stations show' lists, separated by "
                           "commas")};
  }
  return made;
}

std::expected<std::optional<core::VerticalDatum>, UsageError> parse_datum(
    const CommandSpec& command, const Scanned& scanned) {
  const auto value = scanned.value(datum_option);
  if (not value) {
    return std::optional<core::VerticalDatum>{};
  }
  const auto datum = core::parse_vertical_datum(*value);
  if (not datum or not *datum) {
    return Usage{bad_value(command, datum_option.name, *value,
                           "a datum that 'stations show' lists")};
  }
  return *datum;
}

template <core::PlainGauge P>
std::expected<FetchTarget, UsageError> to_gauge(const CommandSpec& command,
                                                const Scanned& scanned) {
  if (auto r =
          refuse(command, scanned, gauge_refused,
                 std::format("not an option of {}", network_word(P::source)));
      not r) {
    return Usage{r.error()};
  }
  auto selection = required_selection<P>(command, scanned);
  if (not selection) {
    return Usage{std::move(selection).error()};
  }
  const auto types = area_types<P>(command, scanned, *selection);
  if (not types) {
    return Usage{types.error()};
  }
  auto keys = parse_keys(command, scanned);
  if (not keys) {
    return Usage{std::move(keys).error()};
  }
  const auto datum = parse_datum(command, scanned);
  if (not datum) {
    return Usage{datum.error()};
  }
  const auto range = parse_range(command, scanned);
  if (not range) {
    return Usage{range.error()};
  }
  return FetchTarget{GaugeFetch<P>{.selection = *std::move(selection),
                                   .types = *types,
                                   .series = *std::move(keys),
                                   .datum = *datum,
                                   .range = *range}};
}

// ---- fetch ------------------------------------------------------------------

/// How each network's fetch is read.
template <class P>
constexpr auto to_target = &to_gauge<P>;
template <>
constexpr auto to_target<Coops> = &to_coops;
template <>
constexpr auto to_target<Usgs> = &to_usgs;
template <>
constexpr auto to_target<Ndbc> = &to_ndbc;

/// A fetch's -o, checked (nullopt: none given, which only a dry run may
/// omit), and whether it is a dry run, which writes nothing.
struct Planned {
  std::optional<Output> output;
  bool dry_run;

  /// destination_of gives an output to every run that is not dry.
  [[nodiscard]] std::variant<Output, DryRun> destination() && {
    if (output and not dry_run) {
      return *std::move(output);
    }
    return DryRun{};
  }
};

std::expected<Planned, UsageError> destination_of(const CommandSpec& command,
                                                  const Scanned& scanned) {
  const bool dry_run = scanned.has(dry_run_option);
  if (dry_run and scanned.has(record_cassette_option)) {
    return Usage{usage(UsageErrc::not_applicable, command,
                       record_cassette_option.name,
                       "a dry run sends no request, so there is nothing to "
                       "record")};
  }
  if (dry_run and not scanned.has(output_option) and
      not scanned.has(format_option)) {
    return Planned{.output = std::nullopt, .dry_run = true};
  }
  return parse_output(command, scanned).transform([&](Output o) {
    return Planned{.output = std::move(o), .dry_run = dry_run};
  });
}

/// IMEDS rows are instants: daily values cannot go there (decision 34),
/// refused before the network.
std::expected<void, UsageError> daily_fits(
    const CommandSpec& command, const FetchTarget& target,
    const std::optional<Output>& planned) {
  const auto* usgs = std::get_if<UsgsFetch>(&target);
  const Output* output = planned ? &*planned : nullptr;
  if (usgs == nullptr or output == nullptr or
      not std::holds_alternative<UsgsDailyQuery>(usgs->query)) {
    return {};
  }
  const bool imeds = std::visit(
      core::Overloaded{
          [](const FileOutput& f) { return f.format == OutputFormat::imeds; },
          [](const StdoutOutput& o) { return o.format == TextFormat::imeds; }},
      *output);
  if (not imeds) {
    return {};
  }
  const auto* file = std::get_if<FileOutput>(output);
  return Usage{usage(UsageErrc::format_mismatch, command,
                     file != nullptr ? printable_path(file->path) : "-",
                     "IMEDS rows are instants and --daily gives daily values "
                     "(local calendar days); write station netCDF, CSV or "
                     "JSON")};
}

}  // namespace

std::expected<Action, UsageError> to_fetch(const CommandSpec& command,
                                           const Scanned& scanned) {
  if (scanned.positionals.empty()) {
    return Usage{usage(UsageErrc::missing_argument, command, "PROVIDER",
                       network_choices())};
  }
  if (auto r = no_extra(command, scanned, 1); not r) {
    return Usage{r.error()};
  }
  const auto network_named =
      network_of(command, scanned.positionals.front(), "PROVIDER");
  if (not network_named) {
    return Usage{network_named.error()};
  }
  auto target = for_network(*network_named, [&]<class P>() {
    return to_target<P>(command, scanned);
  });
  if (not target) {
    return Usage{std::move(target).error()};
  }
  auto destination = destination_of(command, scanned);
  if (not destination) {
    return Usage{std::move(destination).error()};
  }
  if (auto fits = daily_fits(command, *target, destination->output); not fits) {
    return Usage{fits.error()};
  }
  const auto units = parse_unit_system(command, scanned);
  if (not units) {
    return Usage{units.error()};
  }
  if (auto fits = units_fit(command, *units, destination->output); not fits) {
    return Usage{fits.error()};
  }
  auto network = parse_network(command, scanned);
  if (not network) {
    return Usage{std::move(network).error()};
  }
  const auto progress = parse_progress(command, scanned);
  if (not progress) {
    return Usage{progress.error()};
  }
  const auto max_samples = parse_max_samples(command, scanned);
  if (not max_samples) {
    return Usage{max_samples.error()};
  }
  return Action{
      FetchCommand{.target = *std::move(target),
                   .destination = std::move(*destination).destination(),
                   .network = *std::move(network),
                   .max_samples = *max_samples,
                   .units = *units,
                   .progress = *progress}};
}

// ---- stations ---------------------------------------------------------------

namespace {

enum class StationsVerb : std::uint8_t { list, show, build, networks };
constexpr std::array<std::string_view, 4> verb_words{"list", "show", "build",
                                                     "networks"};

/// Each option of `stations` and the verbs it applies to; `networks` has none.
struct Verbs {
  bool list{false};
  bool show{false};
  bool build{false};
  [[nodiscard]] constexpr bool has(StationsVerb verb) const noexcept {
    switch (verb) {
      case StationsVerb::list:
        return list;
      case StationsVerb::show:
        return show;
      case StationsVerb::build:
        return build;
      case StationsVerb::networks:
        return false;
    }
    std::unreachable();  // the switch is total
  }
};
struct VerbRule {
  OptionSpec option;
  Verbs applies;
};
constexpr std::array verb_rules{
    VerbRule{.option = provider_option,
             .applies = {.list = true, .show = true, .build = true}},
    VerbRule{.option = station_option,
             .applies = {.list = true, .show = true, .build = false}},
    VerbRule{.option = stations_file_option,
             .applies = {.list = true, .show = false, .build = false}},
    VerbRule{.option = bbox_option,
             .applies = {.list = true, .show = false, .build = false}},
    VerbRule{.option = near_option,
             .applies = {.list = true, .show = false, .build = false}},
    VerbRule{.option = type_option,
             .applies = {.list = true, .show = false, .build = false}},
    VerbRule{.option = format_option,
             .applies = {.list = true, .show = true, .build = false}},
    VerbRule{.option = catalog_option,
             .applies = {.list = true, .show = true, .build = false}},
    VerbRule{.option = output_option,
             .applies = {.list = false, .show = false, .build = true}},
    VerbRule{.option = partial_option,
             .applies = {.list = false, .show = false, .build = true}},
    VerbRule{.option = timeout_option,
             .applies = {.list = false, .show = false, .build = true}},
    VerbRule{.option = api_key_file_option,
             .applies = {.list = false, .show = false, .build = true}},
    VerbRule{.option = record_cassette_option,
             .applies = {.list = false, .show = false, .build = true}},
};

std::expected<void, UsageError> refuse_for_verb(const CommandSpec& command,
                                                const Scanned& scanned,
                                                StationsVerb verb) {
  const auto refused =
      std::ranges::find_if(verb_rules, [&](const VerbRule& rule) {
        return scanned.has(rule.option) and not rule.applies.has(verb);
      });
  if (refused == verb_rules.end()) {
    return {};
  }
  return Usage{usage(UsageErrc::not_applicable, command, refused->option.name,
                     std::format("not an option of 'stations {}'",
                                 verb_words[static_cast<std::size_t>(verb)]))};
}

std::expected<ListFormat, UsageError> parse_list_format(
    const CommandSpec& command, const Scanned& scanned) {
  constexpr std::array<std::string_view, 3> names{"text", "csv", "json"};
  return one_of<ListFormat>(command, format_option.name,
                            scanned.value(format_option).value_or("text"),
                            names, "text, csv or json");
}

template <core::Provider P>
std::expected<StationsAction, UsageError> to_list(const CommandSpec& command,
                                                  const Scanned& scanned) {
  auto selection = parse_selection<P>(command, scanned);
  if (not selection) {
    return Usage{std::move(selection).error()};
  }
  const auto types = parse_types<P>(command, scanned);
  if (not types) {
    return Usage{types.error()};
  }
  return parse_list_format(command, scanned).transform([&](ListFormat f) {
    return StationsAction{StationsList<P>{
        .selection = *std::move(selection), .types = *types, .format = f}};
  });
}

template <core::Provider P>
std::expected<StationsAction, UsageError> to_show(const CommandSpec& command,
                                                  const Scanned& scanned) {
  const auto value =
      required(command, scanned, station_option, "the station to show");
  if (not value) {
    return Usage{value.error()};
  }
  auto id = core::StationId<P>::make(*value);
  if (not id) {
    return Usage{bad_value(command, station_option.name, *value,
                           "one station id of the provider")};
  }
  return parse_list_format(command, scanned).transform([&](ListFormat f) {
    return StationsAction{StationsShow<P>{.station = *id, .format = f}};
  });
}

std::expected<StationsAction, UsageError> to_build(const CommandSpec& command,
                                                   const Scanned& scanned,
                                                   core::DataSource network) {
  const auto value =
      required(command, scanned, output_option,
               "where to write the catalog: a file, or - for standard output");
  if (not value) {
    return Usage{value.error()};
  }
  if (network != core::DataSource::usgs and scanned.has(api_key_file_option)) {
    return Usage{usage(UsageErrc::not_applicable, command,
                       api_key_file_option.name, "the key is USGS's")};
  }
  if (*value == "-") {
    return StationsAction{
        StationsBuild{.network = network, .output = ToStdout{}}};
  }
  return path_of(command, output_option.name, *value)
      .transform([&](std::filesystem::path p) {
        return StationsAction{
            StationsBuild{.network = network, .output = std::move(p)}};
      });
}

/// The action of a verb that has a network.
std::expected<StationsAction, UsageError> stations_action(
    const CommandSpec& command, const Scanned& scanned, StationsVerb verb) {
  const auto network =
      required(command, scanned, provider_option, network_choices())
          .and_then([&](std::string_view word) {
            return network_of(command, word, provider_option.name);
          });
  if (not network) {
    return Usage{network.error()};
  }
  if (verb == StationsVerb::build) {
    return to_build(command, scanned, *network);
  }
  return for_network(*network, [&]<class P>() {
    return verb == StationsVerb::list ? to_list<P>(command, scanned)
                                      : to_show<P>(command, scanned);
  });
}

}  // namespace

std::expected<Action, UsageError> to_stations(const CommandSpec& command,
                                              const Scanned& scanned) {
  if (scanned.positionals.empty()) {
    return Usage{usage(UsageErrc::missing_argument, command, "VERB",
                       "list, show, build or networks")};
  }
  if (auto r = no_extra(command, scanned, 1); not r) {
    return Usage{r.error()};
  }
  const auto verb =
      one_of<StationsVerb>(command, "VERB", scanned.positionals.front(),
                           verb_words, "list, show, build or networks");
  if (not verb) {
    return Usage{verb.error()};
  }
  if (auto r = refuse_for_verb(command, scanned, *verb); not r) {
    return Usage{r.error()};
  }
  auto action =
      *verb == StationsVerb::networks
          ? std::expected<StationsAction, UsageError>{StationsNetworks{}}
          : stations_action(command, scanned, *verb);
  if (not action) {
    return Usage{std::move(action).error()};
  }
  auto network = parse_network(command, scanned);
  if (not network) {
    return Usage{std::move(network).error()};
  }
  return Action{StationsCommand{.action = *std::move(action),
                                .network = *std::move(network)}};
}

}  // namespace mov::cli::args
