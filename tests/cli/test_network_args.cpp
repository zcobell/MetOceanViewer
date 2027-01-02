// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// to_command for `fetch` and `stations` (docs/providers-design.md section
// 9.1, docs/cli.md): the typed commands, and the precise usage errors.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/cli/command.hpp"
#include "mov/cli/network_command.hpp"
#include "mov/cli/selection.hpp"
#include "mov/cli/to_command.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"

namespace {

namespace cli = mov::cli;
namespace cc = mov::core::coops;
namespace cu = mov::core::usgs;
using cli::UsageErrc;
using mov::core::provider::Coops;
using mov::core::provider::Ndbc;
using mov::core::provider::Usgs;

std::expected<cli::Command, cli::UsageError> parse(
    const std::vector<std::string_view>& args) {
  return cli::to_command(args);
}

cli::FetchCommand fetch_of(const std::vector<std::string_view>& args) {
  const auto command = parse(args);
  if (not command) {
    FAIL("usage error: " << command.error().subject << ": "
                         << command.error().expected);
  }
  const auto* fetch = std::get_if<cli::FetchCommand>(&command->action);
  REQUIRE(fetch != nullptr);
  return *fetch;
}

cli::StationsCommand stations_of(const std::vector<std::string_view>& args) {
  const auto command = parse(args);
  if (not command) {
    FAIL("usage error: " << command.error().subject << ": "
                         << command.error().expected);
  }
  const auto* stations = std::get_if<cli::StationsCommand>(&command->action);
  REQUIRE(stations != nullptr);
  return *stations;
}

cli::UsageError usage_of(const std::vector<std::string_view>& args) {
  const auto command = parse(args);
  REQUIRE(not command.has_value());
  return command.error();
}

mov::core::TimeRange range(std::string_view a, std::string_view b) {
  return mov::core::TimeRange::make(mov::core::parse_utc_datetime(a).value(),
                                    mov::core::parse_utc_datetime(b).value())
      .value();
}

template <class P>
mov::core::StationId<P> id(std::string_view text) {
  return mov::core::StationId<P>::make(text).value();
}

}  // namespace

TEST_CASE("fetch coops: a water level to CSV", "[cli][fetch]") {
  const auto f = fetch_of({"fetch", "coops", "--station", "8729840,8771972",
                           "--product", "water_level", "--datum", "MSL",
                           "--start", "2026-10-01T00:00:00Z", "--end",
                           "2026-10-01T01:00:00Z", "-o", "out.csv"});
  const auto& coops = std::get<cli::CoopsFetch>(f.target);
  CHECK(coops.selection ==
        cli::Selection<Coops>{cli::StationList<Coops>{
            .ids = {id<Coops>("8729840"), id<Coops>("8771972")}}});
  CHECK(coops.choice.product() ==
        cc::Product{cc::WaterLevel{
            .kind = cc::ObservedLevel{.series = cc::Observed::six_minute},
            .datum = mov::core::Required<cc::Datum>{cc::Datum::msl}}});
  // TimeRange has begin() and end(): Catch would print it as a range.
  CHECK((coops.range == range("2026-10-01T00:00:00Z", "2026-10-01T01:00:00Z")));
  CHECK(f.destination ==
        std::variant<cli::Output, cli::DryRun>{cli::Output{cli::FileOutput{
            .path = "out.csv", .format = cli::OutputFormat::csv}}});
  CHECK(f.network.strictness == mov::fetch::Strictness::strict);
  CHECK(f.network.timeout == std::nullopt);
  CHECK(f.max_samples == cli::default_max_samples);
}

TEST_CASE("fetch coops: wind components and intervals", "[cli][fetch]") {
  const auto f = fetch_of(
      {"fetch", "coops", "--station", "8729840", "--product", "wind_gust",
       "--interval", "1h", "--start", "2026-10-01T00:00:00Z", "--end",
       "2026-10-02T00:00:00Z", "-o", "-", "--format", "json"});
  const auto& choice = std::get<cli::CoopsFetch>(f.target).choice;
  CHECK(choice.wind_component() == cli::WindComponent::gust);
  CHECK(choice.product() ==
        cc::Product{
            cc::Meteorological{.product = cc::Met::wind,
                               .interval = mov::core::Required<cc::MetInterval>{
                                   cc::MetInterval::hourly}}});
}

TEST_CASE("fetch coops: the run options", "[cli][fetch]") {
  const auto f =
      fetch_of({"fetch", "coops", "--bbox", "-90,25,-80,31", "--product",
                "air_temperature", "--start", "2026-10-01T00:00:00Z", "--end",
                "2026-10-02T00:00:00Z", "--dry-run", "--partial", "--timeout",
                "30", "--max-samples", "1000", "--catalog", "c.json"});
  CHECK(std::holds_alternative<cli::DryRun>(f.destination));
  CHECK(f.network.strictness == mov::fetch::Strictness::lenient);
  CHECK(f.network.timeout == std::chrono::seconds{30});
  CHECK(f.network.catalog == std::filesystem::path{"c.json"});
  CHECK(f.max_samples == 1000);
  const auto& sel = std::get<cli::CoopsFetch>(f.target).selection;
  REQUIRE(std::holds_alternative<cli::BoundingBox>(sel));
}

TEST_CASE("fetch: the selections", "[cli][fetch]") {
  const auto near = fetch_of({"fetch", "ndbc", "--near", "-88.5,30.1,50",
                              "--start", "2026-10-01T00:00:00Z", "--end",
                              "2026-10-02T00:00:00Z", "-o", "x.nc"});
  const auto& n =
      std::get<cli::Near>(std::get<cli::NdbcFetch>(near.target).selection);
  CHECK(n.point.lon() == -88.5);
  CHECK(n.point.lat() == 30.1);
  CHECK(n.radius ==
        mov::core::Length::in(50.0, mov::core::LengthUnit::kilometer));
  const auto file = fetch_of({"fetch", "ndbc", "--stations-file", "ids.txt",
                              "--start", "2026-10-01T00:00:00Z", "--end",
                              "2026-10-02T00:00:00Z", "-o", "x.nc"});
  CHECK(std::get<cli::NdbcFetch>(file.target).selection ==
        cli::Selection<Ndbc>{cli::StationsFile{.path = "ids.txt"}});
}

TEST_CASE("fetch ndbc: columns by their NDBC names", "[cli][fetch]") {
  const auto f = fetch_of({"fetch", "ndbc", "--station", "41002", "--column",
                           "wspd,WVHT", "--start", "2026-10-01T00:00:00Z",
                           "--end", "2026-10-02T00:00:00Z", "-o", "x.csv"});
  const auto& columns = std::get<cli::NdbcFetch>(f.target).columns;
  REQUIRE(columns.size() == 2);
  CHECK(columns[0] == mov::core::QuantityId{mov::core::Quantity::wind_speed});
  CHECK(columns[1] == mov::core::QuantityId{mov::core::Quantity::wave_height});
}

TEST_CASE("fetch usgs: continuous and daily", "[cli][fetch]") {
  const auto c = fetch_of({"fetch", "usgs", "--station", "USGS-01646500",
                           "--parameter", "00060", "--sublocation", "Headwater",
                           "--start", "2026-10-01T00:00:00Z", "--end",
                           "2026-10-01T02:00:00Z", "-o", "x.csv"});
  const auto& cq = std::get<cli::UsgsContinuousQuery>(
      std::get<cli::UsgsFetch>(c.target).query);
  const auto& by = std::get<cu::ByParameter>(cq.series);
  CHECK(by.parameter == cu::ParameterCode::make("00060").value());
  const auto sublocation = by.sublocation;
  REQUIRE(sublocation.has_value());
  CHECK(sublocation.transform([](const auto& s) {
    return std::string{s.view()};
  }) == std::optional<std::string>{"Headwater"});

  const auto d =
      fetch_of({"fetch", "usgs", "--station", "USGS-01646500", "--parameter",
                "00060", "--daily", "--statistic", "max", "--start",
                "2026-09-01", "--end", "2026-10-01", "-o", "x.json"});
  const auto& dq =
      std::get<cli::UsgsDailyQuery>(std::get<cli::UsgsFetch>(d.target).query);
  const auto& dp = std::get<cu::DailyByParameter>(dq.series);
  CHECK(dp.statistic == cu::StatisticId::maximum());
  CHECK(dq.days.size() == std::chrono::days{30});

  const auto s = fetch_of({"fetch", "usgs", "--station", "USGS-01646500",
                           "--series", "66a4e3fb8abe42fcb0942b5c0fe98f68",
                           "--start", "2026-10-01T00:00:00Z", "--end",
                           "2026-10-01T02:00:00Z", "-o", "x.csv"});
  CHECK(std::holds_alternative<cu::ByTimeSeries>(
      std::get<cli::UsgsContinuousQuery>(
          std::get<cli::UsgsFetch>(s.target).query)
          .series));
}

TEST_CASE("fetch: usage errors", "[cli][fetch]") {
  struct Row {
    std::vector<std::string_view> args;
    UsageErrc code;
    std::string subject;
  };
  const std::vector<std::string_view> tail{"--start", "2026-10-01T00:00:00Z",
                                           "--end",   "2026-10-02T00:00:00Z",
                                           "-o",      "x.csv"};
  const auto with_tail = [&](std::vector<std::string_view> head) {
    head.insert(head.end(), tail.begin(), tail.end());
    return head;
  };
  const auto row = GENERATE_COPY(
      Row{{"fetch"}, UsageErrc::missing_argument, "PROVIDER"},
      Row{{"fetch", "xtide"}, UsageErrc::bad_value, "PROVIDER"},
      Row{with_tail(
              {"fetch", "coops", "--product", "water_level", "--datum", "MSL"}),
          UsageErrc::missing_argument, "SELECTION"},
      Row{with_tail({"fetch", "coops", "--station", "1,2", "--bbox",
                     "-90,25,-80,31", "--product", "air_gap"}),
          UsageErrc::not_applicable, "--station"},
      // B25: an index is not a product.
      Row{with_tail(
              {"fetch", "coops", "--station", "8729840", "--product", "0"}),
          UsageErrc::bad_value, "--product"},
      Row{with_tail(
              {"fetch", "coops", "--station", "8729840", "--product", "-1"}),
          UsageErrc::bad_value, "--product"},
      Row{with_tail(
              {"fetch", "coops", "--station", "8729840", "--product", "99"}),
          UsageErrc::bad_value, "--product"},
      Row{with_tail({"fetch", "coops", "--station", "8729840", "--product",
                     "water_level"}),
          UsageErrc::missing_argument, "--datum"},
      Row{with_tail({"fetch", "coops", "--station", "8729840", "--product",
                     "water_level", "--datum", "LWI"}),
          UsageErrc::bad_value, "--datum"},
      Row{with_tail({"fetch", "coops", "--station", "8729840", "--product",
                     "air_pressure", "--datum", "MSL"}),
          UsageErrc::not_applicable, "--datum"},
      Row{with_tail({"fetch", "coops", "--station", "8729840", "--product",
                     "observed_vs_predicted", "--interval", "1m", "--datum",
                     "MSL"}),
          UsageErrc::bad_value, "--interval"},
      Row{with_tail({"fetch", "coops", "--station", "8729840", "--product",
                     "air_gap", "--interval", "6m"}),
          UsageErrc::not_applicable, "--interval"},
      Row{with_tail({"fetch", "coops", "--station", "8729840", "--product",
                     "air_gap", "--parameter", "00060"}),
          UsageErrc::not_applicable, "--parameter"},
      Row{with_tail({"fetch", "coops", "--station", "8729840", "--product",
                     "air_gap", "--api-key-file", "k"}),
          UsageErrc::not_applicable, "--api-key-file"},
      Row{with_tail({"fetch", "coops", "--station", "8729840,8729840",
                     "--product", "air_gap"}),
          UsageErrc::bad_value, "--station"},
      Row{with_tail({"fetch", "ndbc", "--bbox", "-80,25,-90,31"}),
          UsageErrc::bad_value, "--bbox"},
      Row{with_tail({"fetch", "ndbc", "--near", "-88,30,0"}),
          UsageErrc::bad_value, "--near"},
      Row{with_tail({"fetch", "ndbc", "--near", "-88"}), UsageErrc::bad_value,
          "--near"},
      Row{with_tail({"fetch", "ndbc", "--station", "41002", "--column", "XYZ"}),
          UsageErrc::bad_value, "--column"},
      Row{with_tail({"fetch", "ndbc", "--station", "41002", "--timeout", "0"}),
          UsageErrc::bad_value, "--timeout"},
      Row{with_tail(
              {"fetch", "ndbc", "--station", "41002", "--max-samples", "0"}),
          UsageErrc::bad_value, "--max-samples"},
      Row{with_tail({"fetch", "usgs", "--station", "USGS-01646500"}),
          UsageErrc::missing_argument, "--parameter or --series"},
      Row{with_tail({"fetch", "usgs", "--station", "USGS-01646500",
                     "--parameter", "00060", "--series",
                     "66a4e3fb8abe42fcb0942b5c0fe98f68"}),
          UsageErrc::not_applicable, "--series"},
      Row{with_tail({"fetch", "usgs", "--station", "USGS-01646500",
                     "--parameter", "00060", "--statistic", "max"}),
          UsageErrc::not_applicable, "--statistic"},
      Row{with_tail({"fetch", "usgs", "--station", "USGS-01646500",
                     "--parameter", "00060", "--product", "water_level"}),
          UsageErrc::not_applicable, "--product"},
      Row{{"fetch", "usgs", "--station", "USGS-01646500", "--parameter",
           "00060", "--daily", "--start", "2026-09-01", "--end", "2026-10-01",
           "-o", "x.csv"},
          UsageErrc::missing_argument,
          "--statistic"},
      Row{{"fetch", "usgs", "--station", "USGS-01646500", "--parameter",
           "00060", "--daily", "--statistic", "mean", "--start",
           "2026-09-01T00:00:00Z", "--end", "2026-10-01", "-o", "x.csv"},
          UsageErrc::bad_value,
          "--start"},
      Row{{"fetch", "usgs", "--station", "USGS-01646500", "--parameter",
           "00060", "--daily", "--statistic", "mean", "--start", "2026-09-01",
           "--end", "2026-10-01", "-o", "x.imeds"},
          UsageErrc::format_mismatch,
          "x.imeds"},
      Row{{"fetch", "ndbc", "--station", "41002", "--start",
           "2026-10-02T00:00:00Z", "--end", "2026-10-01T00:00:00Z", "-o",
           "x.csv"},
          UsageErrc::bad_value,
          "--end"},
      Row{{"fetch", "ndbc", "--station", "41002", "--start",
           "2026-10-01T00:00:00Z", "--end", "2026-10-02T00:00:00Z"},
          UsageErrc::missing_argument,
          "-o/--output"},
      Row{{"fetch", "-s", "NOAA"}, UsageErrc::legacy_option, "-s"},
      Row{{"fetch", "coops", "--vdatum"},
          UsageErrc::legacy_option,
          "--vdatum"});
  CAPTURE(row.args);
  const std::vector<std::string_view> args = row.args;
  const auto command = cli::to_command(args);
  REQUIRE(not command.has_value());
  CHECK(command.error().code == row.code);
  CHECK(command.error().subject == row.subject);
}

TEST_CASE("fetch: the dry run checks -o but needs none", "[cli][fetch]") {
  const auto f = fetch_of({"fetch", "ndbc", "--station", "41002", "--start",
                           "2026-10-01T00:00:00Z", "--end",
                           "2026-10-02T00:00:00Z", "--dry-run"});
  CHECK(std::holds_alternative<cli::DryRun>(f.destination));
  CHECK(usage_of({"fetch", "ndbc", "--station", "41002", "--start",
                  "2026-10-01T00:00:00Z", "--end", "2026-10-02T00:00:00Z",
                  "--dry-run", "-o", "x.unknown"})
            .code == UsageErrc::format_mismatch);
  const auto recorded =
      usage_of({"fetch", "ndbc", "--station", "41002", "--start",
                "2026-10-01T00:00:00Z", "--end", "2026-10-02T00:00:00Z",
                "--dry-run", "--record-cassette", "rec"});
  CHECK(recorded.code == UsageErrc::not_applicable);
  CHECK(recorded.subject == "--record-cassette");
}

TEST_CASE("stations file: a BOM, and repeats by the id as made",
          "[cli][fetch]") {
  const auto with_bom = cli::parse_stations_file<Coops>(
      "\xEF\xBB\xBF"
      "8729840\n8771972\n");
  REQUIRE(with_bom);
  CHECK(with_bom->ids.size() == 2);
  const auto repeated = cli::parse_stations_file<Coops>("8729840\n 8729840 \n");
  REQUIRE(not repeated);
  CHECK(repeated.error().code == cli::StationsFileErrc::repeated_id);
  CHECK(repeated.error().line == 2);
}

TEST_CASE("stations: list, show and build", "[cli][stations]") {
  const auto list = stations_of({"stations", "list", "--provider", "usgs",
                                 "--bbox", "-80,35,-75,40", "--format", "csv"});
  const auto& l = std::get<cli::StationsList<Usgs>>(list.action);
  CHECK(l.format == cli::ListFormat::csv);
  const auto selection = l.selection;
  REQUIRE(selection.has_value());
  CHECK(selection.transform([](const auto& s) {
    return std::holds_alternative<cli::BoundingBox>(s);
  }) == std::optional<bool>{true});

  const auto all = stations_of({"stations", "list", "--provider", "ndbc"});
  CHECK(std::get<cli::StationsList<Ndbc>>(all.action).selection ==
        std::nullopt);

  const auto show = stations_of(
      {"stations", "show", "--provider", "coops", "--station", "8729840"});
  CHECK(std::get<cli::StationsShow<Coops>>(show.action).station ==
        id<Coops>("8729840"));

  const auto build =
      stations_of({"stations", "build", "--provider", "coops", "-o",
                   "noaa_coops.json", "--partial", "--timeout", "600"});
  const auto& b = std::get<cli::StationsBuild>(build.action);
  CHECK(b.network == mov::core::DataSource::noaa_coops);
  CHECK(b.output == std::variant<std::filesystem::path, cli::ToStdout>{
                        std::filesystem::path{"noaa_coops.json"}});
  CHECK(build.network.strictness == mov::fetch::Strictness::lenient);
  CHECK(build.network.timeout == std::chrono::seconds{600});

  const auto to_stdout =
      stations_of({"stations", "build", "--provider", "usgs", "-o", "-"});
  CHECK(std::holds_alternative<cli::ToStdout>(
      std::get<cli::StationsBuild>(to_stdout.action).output));
}

TEST_CASE("stations list --type: the provider's type tokens",
          "[cli][stations]") {
  using mov::core::StationType;
  using mov::core::TypeSet;
  // No --type: every type of the provider (decision 91).
  CHECK(std::get<cli::StationsList<Coops>>(
            stations_of({"stations", "list", "--provider", "coops"}).action)
            .types == mov::core::every_type_of<Coops>());
  CHECK(std::get<cli::StationsList<Coops>>(
            stations_of({"stations", "list", "--provider", "coops", "--type",
                         "predictions"})
                .action)
            .types == TypeSet{StationType::coops_predictions});
  CHECK(std::get<cli::StationsList<Coops>>(
            stations_of({"stations", "list", "--provider", "coops", "--type",
                         "met,water_level", "--bbox", "-90,25,-80,31"})
                .action)
            .types ==
        TypeSet{StationType::coops_water_level, StationType::coops_met});
  CHECK(std::get<cli::StationsList<Ndbc>>(
            stations_of(
                {"stations", "list", "--provider", "ndbc", "--type", "buoy"})
                .action)
            .types == TypeSet{StationType::ndbc_buoy});
  CHECK(std::get<cli::StationsList<Usgs>>(
            stations_of(
                {"stations", "list", "--provider", "usgs", "--type", "stream"})
                .action)
            .types == TypeSet{StationType::usgs_stream});
  // A type's whole token, network included (decision 116), as well as its
  // name.
  CHECK(std::get<cli::StationsList<Coops>>(
            stations_of({"stations", "list", "--provider", "coops", "--type",
                         "noaa_coops.met,water_level"})
                .action)
            .types ==
        TypeSet{StationType::coops_water_level, StationType::coops_met});
  CHECK(std::get<cli::StationsList<Ndbc>>(
            stations_of({"stations", "list", "--provider", "ndbc", "--type",
                         "ndbc.fixed"})
                .action)
            .types == TypeSet{StationType::ndbc_fixed});
}

TEST_CASE("stations list --type: usage errors name the provider's tokens",
          "[cli][stations]") {
  const auto unknown = usage_of({"stations", "list", "--provider", "coops",
                                 "--type", "water_level,tide"});
  CHECK(unknown.code == UsageErrc::bad_value);
  CHECK(unknown.subject == "--type");
  CHECK(unknown.value == "tide");
  const std::string coops_types =
      "coops types, separated by commas: water_level, met, air_gap, "
      "predictions";
  CHECK(unknown.expected == coops_types);
  // Case-sensitive.
  CHECK(usage_of({"stations", "list", "--provider", "coops", "--type", "MET"})
            .value == "MET");
  // Another provider's type: by its token; its bare name is only a name of
  // that provider's, so to coops it is unknown.
  const auto other = usage_of(
      {"stations", "list", "--provider", "coops", "--type", "ndbc.buoy"});
  CHECK(other.code == UsageErrc::bad_value);
  CHECK(other.value == "ndbc.buoy");
  CHECK(other.expected ==
        "an ndbc type; coops types: water_level, met, air_gap, predictions");
  CHECK(usage_of({"stations", "list", "--provider", "coops", "--type", "buoy"})
            .expected == coops_types);
  CHECK(usage_of(
            {"stations", "list", "--provider", "ndbc", "--type", "usgs.stream"})
            .expected == "a usgs type; ndbc types: buoy, fixed");
  CHECK(usage_of({"stations", "list", "--provider", "usgs", "--type",
                  "noaa_coops.predictions"})
            .expected == "a coops type; usgs types: stream");
  // A name is not qualified by another network.
  CHECK(usage_of({"stations", "list", "--provider", "usgs", "--type",
                  "noaa_coops.stream"})
            .expected == "usgs types, separated by commas: stream");
  // An empty value, and an empty token before or after a comma, name no
  // type.
  for (const std::string_view value : {"", ",met", "met,"}) {
    const auto empty =
        usage_of({"stations", "list", "--provider", "coops", "--type", value});
    CHECK(empty.code == UsageErrc::bad_value);
    CHECK(empty.subject == "--type");
    CHECK(empty.value.empty());
    CHECK(empty.expected == coops_types);
  }
  CHECK(
      usage_of({"stations", "list", "--provider", "coops", "--type", "met,met"})
          .expected == "each type once");
  CHECK(usage_of({"stations", "list", "--provider", "coops", "--type",
                  "met,noaa_coops.met"})
            .expected == "each type once");
  // list only.
  CHECK(usage_of({"stations", "show", "--provider", "coops", "--station",
                  "8729840", "--type", "met"})
            .code == UsageErrc::not_applicable);
  CHECK(usage_of({"stations", "build", "--provider", "coops", "-o", "x",
                  "--type", "met"})
            .code == UsageErrc::not_applicable);
}

TEST_CASE("fetch --type: an area's station types (decision 90)",
          "[cli][fetch]") {
  using mov::core::StationType;
  using mov::core::TypeSet;
  const auto coops_target = [](const cli::FetchCommand& f) {
    return std::get<cli::CoopsFetch>(f.target);
  };
  const std::initializer_list<std::string_view> rest{
      "--product", "water_level",
      "--datum",   "msl",
      "--start",   "2026-10-01T00:00:00Z",
      "--end",     "2026-10-02T00:00:00Z",
      "-o",        "x.csv"};
  const auto with = [&rest](std::initializer_list<std::string_view> head) {
    std::vector<std::string_view> args{head};
    args.insert(args.end(), rest.begin(), rest.end());
    return args;
  };
  // Not given: every type of the provider.
  CHECK(coops_target(
            fetch_of(with({"fetch", "coops", "--bbox", "-90,25,-80,31"})))
            .types == mov::core::every_type_of<Coops>());
  CHECK(coops_target(fetch_of(with({"fetch", "coops", "--bbox", "-90,25,-80,31",
                                    "--type", "water_level,met"})))
            .types ==
        TypeSet{StationType::coops_water_level, StationType::coops_met});
  CHECK(coops_target(fetch_of(with({"fetch", "coops", "--near", "-88,30",
                                    "--type", "predictions"})))
            .types == TypeSet{StationType::coops_predictions});
  CHECK(std::get<cli::NdbcFetch>(
            fetch_of({"fetch", "ndbc", "--near", "-88.5,30.1,50", "--type",
                      "buoy", "--start", "2026-10-01T00:00:00Z", "--end",
                      "2026-10-02T00:00:00Z", "-o", "x.csv"})
                .target)
            .types == TypeSet{StationType::ndbc_buoy});
  // The tokens, parser and errors of stations list.
  const auto other = usage_of(with(
      {"fetch", "coops", "--bbox", "-90,25,-80,31", "--type", "ndbc.buoy"}));
  CHECK(other.code == UsageErrc::bad_value);
  CHECK(other.subject == "--type");
  CHECK(other.expected ==
        "an ndbc type; coops types: water_level, met, air_gap, predictions");
  CHECK(usage_of(with({"fetch", "coops", "--bbox", "-90,25,-80,31", "--type",
                       "met,met"}))
            .expected == "each type once");
  CHECK(usage_of(
            with({"fetch", "coops", "--bbox", "-90,25,-80,31", "--type", ""}))
            .expected ==
        "coops types, separated by commas: water_level, met, air_gap, "
        "predictions");
  // Named stations are taken whatever their types.
  for (const std::string_view selection : {"--station", "--stations-file"}) {
    const auto named = usage_of(
        with({"fetch", "coops", selection, "8729840", "--type", "met"}));
    CHECK(named.code == UsageErrc::not_applicable);
    CHECK(named.subject == "--type");
  }
}

TEST_CASE("stations: usage errors", "[cli][stations]") {
  CHECK(usage_of({"stations"}).code == UsageErrc::missing_argument);
  CHECK(usage_of({"stations", "frob", "--provider", "usgs"}).code ==
        UsageErrc::bad_value);
  CHECK(usage_of({"stations", "list"}).subject == "--provider");
  CHECK(usage_of({"stations", "show", "--provider", "usgs"}).subject ==
        "--station");
  CHECK(usage_of({"stations", "build", "--provider", "usgs"}).subject ==
        "--output");
  CHECK(usage_of({"stations", "list", "--provider", "usgs", "-o", "x"}).code ==
        UsageErrc::not_applicable);
  CHECK(usage_of({"stations", "build", "--provider", "usgs", "-o", "x",
                  "--station", "USGS-01646500"})
            .code == UsageErrc::not_applicable);
  CHECK(usage_of({"stations", "build", "--provider", "coops", "-o", "x",
                  "--api-key-file", "k"})
            .code == UsageErrc::not_applicable);
  CHECK(usage_of({"stations", "show", "--provider", "coops", "--station",
                  "8729840", "--bbox", "-90,25,-80,31"})
            .code == UsageErrc::not_applicable);
}

TEST_CASE("fetch and stations: --help", "[cli][fetch]") {
  CHECK(parse({"fetch", "--help"}) ==
        cli::Command{.action = cli::ShowHelp{.topic = cli::HelpTopic::fetch}});
  CHECK(
      parse({"stations", "-h"}) ==
      cli::Command{.action = cli::ShowHelp{.topic = cli::HelpTopic::stations}});
}

TEST_CASE("fetch --units: metric, english, or the provider's",
          "[cli][fetch][units]") {
  const auto ndbc = [](std::initializer_list<std::string_view> tail) {
    std::vector<std::string_view> args{"fetch",     "ndbc",
                                       "--station", "41002",
                                       "--start",   "2026-10-01T00:00:00Z",
                                       "--end",     "2026-10-02T00:00:00Z"};
    args.insert(args.end(), tail);
    return args;
  };
  const auto fetch = [](const std::vector<std::string_view>& args) {
    const auto command = cli::to_command(args);
    REQUIRE(command.has_value());
    return std::get<cli::FetchCommand>(command->action);
  };
  const auto usage = [](const std::vector<std::string_view>& args) {
    const auto command = cli::to_command(args);
    REQUIRE(not command.has_value());
    return command.error();
  };

  CHECK(fetch(ndbc({"-o", "x.csv"})).units == std::nullopt);
  CHECK(fetch(ndbc({"-o", "x.csv", "--units", "metric"})).units ==
        mov::core::UnitSystem::metric);
  CHECK(fetch(ndbc({"-o", "-", "--format", "json", "--units=english"})).units ==
        mov::core::UnitSystem::english);
  CHECK(fetch(ndbc({"-o", "x.imeds", "--units", "english"})).units ==
        mov::core::UnitSystem::english);
  // Station netCDF stores the canonical units, which are metric.
  CHECK(fetch(ndbc({"-o", "x.nc", "--units", "metric"})).units ==
        mov::core::UnitSystem::metric);
  // A dry run is unaffected, and checks its -o all the same.
  CHECK(fetch(ndbc({"--dry-run", "--units", "english"})).units ==
        mov::core::UnitSystem::english);

  SECTION("an unknown system") {
    const std::string_view word =
        GENERATE("imperial", "English", "si", "ft", "");
    CAPTURE(word);
    const auto e = usage(ndbc({"-o", "x.csv", "--units", word}));
    CHECK(e.code == UsageErrc::bad_value);
    CHECK(e.subject == "--units");
  }
  SECTION("english into station netCDF") {
    const auto nc = usage(ndbc({"-o", "x.nc", "--units", "english"}));
    CHECK(nc.code == UsageErrc::not_applicable);
    CHECK(nc.subject == "--units");
    const auto dry =
        usage(ndbc({"--dry-run", "-o", "x.nc", "--units", "english"}));
    CHECK(dry.code == UsageErrc::not_applicable);
    CHECK(dry.subject == "--units");
    CHECK(
        usage(ndbc({"-o", "x.bin", "--format", "netcdf", "--units", "english"}))
            .subject == "--units");
  }
  SECTION("not an option of stations") {
    CHECK(usage_of(
              {"stations", "list", "--provider", "ndbc", "--units", "metric"})
              .code == UsageErrc::unknown_option);
  }
}

TEST_CASE("fetch --dry-run: its -o is checked as a real run's is",
          "[cli][fetch]") {
  // IMEDS has no daily form: refused with or without --dry-run.
  const auto daily = usage_of({"fetch", "usgs", "--station", "USGS-01646500",
                               "--parameter", "00060", "--daily", "--statistic",
                               "mean", "--start", "2026-09-01", "--end",
                               "2026-09-11", "--dry-run", "-o", "x.imeds"});
  CHECK(daily.code == UsageErrc::format_mismatch);
  CHECK(std::holds_alternative<cli::DryRun>(
      fetch_of({"fetch", "usgs", "--station", "USGS-01646500", "--parameter",
                "00060", "--daily", "--statistic", "mean", "--start",
                "2026-09-01", "--end", "2026-09-11", "--dry-run", "-o",
                "x.csv"})
          .destination));
}

TEST_CASE(
    "fetch --progress: bare is auto, =WHEN names it, never takes the next "
    "argument",
    "[cli][fetch][progress]") {
  const auto ndbc = [](std::initializer_list<std::string_view> tail) {
    std::vector<std::string_view> args{"fetch",     "ndbc",
                                       "--station", "41002",
                                       "--start",   "2026-10-01T00:00:00Z",
                                       "--end",     "2026-10-02T00:00:00Z"};
    args.insert(args.end(), tail);
    return args;
  };
  using cli::ProgressMode;
  CHECK(fetch_of(ndbc({"-o", "x.csv"})).progress == ProgressMode::never);
  CHECK(fetch_of(ndbc({"--progress", "-o", "x.csv"})).progress ==
        ProgressMode::automatic);
  CHECK(fetch_of(ndbc({"-o", "x.csv", "--progress"})).progress ==
        ProgressMode::automatic);
  CHECK(fetch_of(ndbc({"-o", "x.csv", "--progress=auto"})).progress ==
        ProgressMode::automatic);
  CHECK(fetch_of(ndbc({"-o", "x.csv", "--progress=always"})).progress ==
        ProgressMode::always);
  CHECK(fetch_of(ndbc({"-o", "x.csv", "--progress=never"})).progress ==
        ProgressMode::never);
  for (const std::string_view word : {"", "Always", "yes", "1"}) {
    CAPTURE(word);
    const std::string option = "--progress=" + std::string{word};
    const auto command = parse(ndbc({"-o", "x.csv", option}));
    REQUIRE(not command.has_value());
    CHECK(command.error().code == UsageErrc::bad_value);
    CHECK(command.error().subject == "--progress");
  }
  // A separate word is not its value: it is a stray argument.
  const auto stray = parse(ndbc({"-o", "x.csv", "--progress", "always"}));
  REQUIRE(not stray.has_value());
  CHECK(stray.error().code == UsageErrc::extra_argument);
  CHECK(stray.error().subject == "always");
  // --help still wins when it follows the bare option.
  CHECK(parse(ndbc({"--progress", "--help"})) ==
        cli::Command{.action = cli::ShowHelp{.topic = cli::HelpTopic::fetch}});
  // Only fetch has it.
  const auto stations =
      parse({"stations", "list", "--provider", "coops", "--progress"});
  REQUIRE(not stations.has_value());
  CHECK(stations.error().code == UsageErrc::unknown_option);
}
