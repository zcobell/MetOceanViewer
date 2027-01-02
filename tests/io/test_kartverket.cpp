// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// Kartverket's water level API as io spells and reads it.

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/io/error.hpp"
#include "mov/io/warning.hpp"
#include "mov/io/wire/kartverket.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/test/time_range_strings.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace wk = mov::io::wire::kartverket;
using Catch::Approx;
using core::VerticalDatum;
using io::wire::ServiceErrc;
using mov::test::must;
using namespace std::chrono_literals;

constexpr std::string_view xml_type = "text/xml; charset=utf-8";

std::string answer(std::string_view name) {
  return mov::test::read_bytes(
      mov::test::fixture("io/kartverket/" + std::string{name}));
}

wk::Station gauge(std::string_view code) {
  return must(wk::Station::make(std::string{code}));
}

/// Of 2026-12-01.
core::Time at(std::chrono::minutes since_midnight) {
  using namespace std::chrono;
  return core::Time{sys_days{2026y / December / 1}} + since_midnight;
}

core::TimeRange window(core::Time from, core::Time to) {
  return must(core::TimeRange::make(from, to));
}

template <class T>
io::Read<T> read(wk::Reply<T> reply) {
  auto value = must(std::move(reply));
  REQUIRE(std::holds_alternative<io::Read<T>>(value));
  return std::get<io::Read<T>>(std::move(value));
}

template <class T>
ServiceErrc refusal(wk::Reply<T> reply) {
  const auto value = must(std::move(reply));
  REQUIRE(std::holds_alternative<io::wire::ServiceError>(value));
  return std::get<io::wire::ServiceError>(value).code();
}

io::Read<core::gauge::Answer> values_in(std::string_view body) {
  return read(wk::read_data(gauge("OSL"), body, xml_type, {}));
}

io::Read<core::DatumTable> levels_in(std::string_view code,
                                     std::string_view body) {
  return read(wk::read_levels(gauge(code), body, xml_type, {}));
}

/// Whether `reply` is an answer that contradicts itself or the request.
template <class T>
bool is_inconsistent(const wk::Reply<T>& reply) {
  const auto* const error =
      reply ? nullptr : std::get_if<io::FormatError>(&reply.error());
  return error != nullptr and
         error->code == io::FormatErrc::inconsistent_metadata;
}

std::string replaced(std::string text, std::string_view from,
                     std::string_view to) {
  const std::size_t found = text.find(from);
  REQUIRE(found != std::string::npos);
  return text.replace(found, from.size(), to);
}

/// As one string, unencoded.
std::string query_of(const io::wire::Composed& request) {
  std::string out{request.path};
  char separator = '?';
  for (const io::wire::QueryParam& p : request.query) {
    out += separator + std::string{p.name} + "=" + std::string{p.value};
    separator = '&';
  }
  return out;
}

double height(const core::DatumTable& table, VerticalDatum datum) {
  return must(table.offset(datum, VerticalDatum::cd))
      .as(core::LengthUnit::meter);
}

}  // namespace

TEST_CASE("kartverket: requests ask for English, UTC and chart datum",
          "[io][wire][kartverket]") {
  CHECK(query_of(wk::station_list_target()) ==
        "/tideapi.php?tide_request=stationlist&type=perm");
  CHECK(query_of(wk::levels_target(gauge("osl"))) ==
        "/tideapi.php?tide_request=stationlevels&stationcode=OSL&refcode=cd"
        "&lang=en");
  const auto request = [](wk::Values values, core::Time to) {
    return query_of(wk::data_target(
        gauge("OSL"), values,
        must(wk::DataWindow::over(window(at(0min), to))).front()));
  };
  CHECK(request(wk::Values::observed, at(60min)) ==
        "/tideapi.php?tide_request=stationdata&stationcode=OSL&refcode=cd"
        "&fromtime=2026-12-01T00:00&totime=2026-12-01T00:59&datatype=obs"
        "&interval=10&tzone=0&lang=en");
  CHECK(request(wk::Values::predicted, at(1min))
            .contains("&totime=2026-12-01T00:09&datatype=pre&"));
  CHECK(request(wk::Values::both, at(1min)).contains("&datatype=all&"));
}

TEST_CASE("kartverket: a range is asked for in whole steps of the service",
          "[io][wire][kartverket]") {
  const auto windows = [](core::Time begin, core::Time end) {
    return core::to_vector(must(wk::DataWindow::over(window(begin, end))) |
                           std::views::transform(&wk::DataWindow::range));
  };
  // Seconds between two values of the service hold none.
  CHECK(windows(at(3min) + 1s, at(3min) + 2s) ==
        std::vector{window(at(0min), at(10min))});
  CHECK(windows(at(0min), at(10min)) ==
        std::vector{window(at(0min), at(10min))});
  // A year and a minute: no window of a minute is left over at its end.
  const core::Time year_later = at(0min) + 365 * 24h;
  CHECK(windows(at(0min), year_later + 1min) ==
        std::vector{window(at(0min), year_later),
                    window(year_later, year_later + 10min)});
  // The service reads four digits of a year.
  CHECK_FALSE(wk::DataWindow::over(
      window(at(0min), at(0min) + std::chrono::years{8000})));
}

TEST_CASE("kartverket: the list gives each gauge's name and position",
          "[io][wire][kartverket]") {
  const auto list =
      read(wk::read_station_list(answer("stations.xml"), xml_type, {}));
  CHECK(list.warnings.empty());
  REQUIRE(list.value.size() == 4);
  CHECK(std::ranges::equal(list.value, std::array{"ANX", "BOO", "NYA", "OSL"},
                           {}, [](const auto& g) { return g.id.value(); }));
  CHECK(list.value[2].name.view() == "Ny-Ålesund");
  CHECK(list.value[3].location.lat() == Approx(59.908559));
  CHECK(list.value[3].location.lon() == Approx(10.734510));
}

TEST_CASE("kartverket: a gauge that cannot be used is left out and counted",
          "[io][wire][kartverket]") {
  // As the protocol's page names the element; one good, one of each kind bad.
  const auto list = read(wk::read_station_list(
      R"(<tide><stationinfo>
<station name="A" code="AAA" latitude="60" longitude="5"/>
<station name="A" code="aaa" latitude="61" longitude="5"/>
<station name="B" code="" latitude="60" longitude="5"/>
<station name="C" code="CCC" latitude="95" longitude="5"/>
<station name="C" code="CCD" longitude="5"/>
<station name=" " code="DDD" latitude="60" longitude="5"/>
</stationinfo></tide>)",
      xml_type, {}));
  REQUIRE(list.value.size() == 1);
  const auto skipped = [&](std::string_view why) {
    const auto found =
        std::ranges::find(list.warnings, why, &io::Warning::subject);
    return found == list.warnings.end() ? 0U : found->count;
  };
  CHECK(skipped("duplicate") == 1);
  CHECK(skipped("id") == 1);
  CHECK(skipped("position") == 2);
  CHECK(skipped("name") == 1);
}

TEST_CASE("kartverket: a gauge's levels are a table above chart datum",
          "[io][wire][kartverket]") {
  const auto oslo = levels_in("OSL", answer("levels_OSL.xml")).value;
  CHECK(height(oslo, VerticalDatum::nn2000) == Approx(0.747));
  CHECK(height(oslo, VerticalDatum::msl) == Approx(0.719));
  CHECK(height(oslo, VerticalDatum::lat) == Approx(0.300));
  CHECK(height(oslo, VerticalDatum::hat) == Approx(1.069));
  CHECK(height(oslo, VerticalDatum::mhw) == Approx(0.867));
  CHECK(height(oslo, VerticalDatum::mlw) == Approx(0.570));
  // Svalbard has no NN2000.
  const auto ny_alesund = levels_in("NYA", answer("levels_NYA.xml")).value;
  CHECK_FALSE(ny_alesund.knows(VerticalDatum::nn2000));
  CHECK(height(ny_alesund, VerticalDatum::msl) == Approx(0.952));
  // Heights above another level would be read wrong by its height.
  CHECK_FALSE(wk::read_levels(gauge("OSL"),
                              replaced(answer("levels_OSL.xml"),
                                       R"(reflevel="CD")", R"(reflevel="MSL")"),
                              xml_type, {}));
  CHECK_FALSE(wk::read_levels(
      gauge("OSL"),
      replaced(answer("levels_OSL.xml"), R"(unit="cm")", R"(unit="m")"),
      xml_type, {}));
}

TEST_CASE("kartverket: levels that cannot be used are an error",
          "[io][wire][kartverket]") {
  const std::string oslo = answer("levels_OSL.xml");
  const auto levels = [](std::string_view body) {
    return wk::read_levels(gauge("OSL"), body, xml_type, {});
  };
  // Another gauge's, or nobody's.
  CHECK(is_inconsistent(levels(answer("levels_NYA.xml"))));
  CHECK(is_inconsistent(levels(replaced(oslo, R"(code="OSL")", ""))));
  CHECK(is_inconsistent(levels(
      replaced(oslo, "<location ", R"(<station code="BGO"/><location )"))));
  // A level that is a datum, and has no height: the others alone would look
  // like a gauge that is not surveyed.
  CHECK(is_inconsistent(levels(replaced(oslo, R"(value="74.7")", ""))));
  CHECK(is_inconsistent(levels(replaced(oslo, R"("74.7")", R"("n/a")"))));
  // One that is no datum here is passed over, whatever it says.
  CHECK(levels(replaced(oslo, R"("331.2")", R"("n/a")")).has_value());
}

TEST_CASE("kartverket: observed values are meters above chart datum",
          "[io][wire][kartverket]") {
  const auto got = values_in(answer("observed.xml"));
  CHECK(got.warnings.empty());
  REQUIRE(got.value.size() == 1);
  const core::TimeSeries& level = got.value.at(wk::observed_key()).series;
  CHECK(level.meta().quantity() ==
        core::QuantityId{core::Quantity::water_level});
  CHECK(level.meta().unit() == core::Unit{core::LengthUnit::meter});
  CHECK(level.meta().datum() == VerticalDatum::cd);
  REQUIRE(level.size() == 13);
  CHECK(level.times().front() == at(0min));
  CHECK(level.times().back() == at(120min));
  CHECK(must(level.samples().front().value()) == Approx(0.992));
}

TEST_CASE("kartverket: one answer holds both series",
          "[io][wire][kartverket]") {
  const auto got = values_in(answer("both.xml"));
  REQUIRE(got.value.size() == 2);
  const core::TimeSeries& tide = got.value.at(wk::predicted_key()).series;
  CHECK(got.value.at(wk::observed_key()).series.size() == 49);
  CHECK(tide.size() == 49);
  CHECK(tide.meta().quantity() ==
        core::QuantityId{core::Quantity::water_level_prediction});
  CHECK(must(tide.samples().front().value()) == Approx(0.943));
}

TEST_CASE("kartverket: what is not a value of the series is not taken for one",
          "[io][wire][kartverket]") {
  const std::string observed = answer("observed.xml");
  SECTION("a forecast") {
    CHECK(values_in(
              replaced(observed, R"(type="observation")", R"(type="forecast")"))
              .value.empty());
  }
  SECTION("another gauge's, which was not asked for") {
    for (const std::string_view code : {R"(code="BGO")", ""}) {
      CHECK(is_inconsistent(
          wk::read_data(gauge("OSL"), replaced(observed, R"(code="OSL")", code),
                        xml_type, {})));
    }
  }
  SECTION("an estimate, and a value that is none") {
    const auto got = values_in(replaced(
        replaced(observed, R"(flag="obs")", R"(flag="est")"), "96.9", "n/a"));
    const auto& samples = got.value.at(wk::observed_key()).series.samples();
    REQUIRE(samples.size() == 13);
    CHECK(samples[0].is_missing());
    CHECK(samples[1].is_missing());
    CHECK_FALSE(samples[2].is_missing());
  }
  SECTION("heights above another level, or in another unit") {
    CHECK_FALSE(wk::read_data(
        gauge("OSL"),
        replaced(observed, R"(reflevelcode="CD")", R"(reflevelcode="MSL")"),
        xml_type, {}));
    CHECK_FALSE(wk::read_data(gauge("OSL"),
                              replaced(observed, R"(unit="cm")", R"(unit="m")"),
                              xml_type, {}));
  }
  SECTION("a time that is not UTC") {
    CHECK_FALSE(wk::read_data(
        gauge("OSL"), replaced(observed, "+00:00", "+01:00"), xml_type, {}));
  }
}

TEST_CASE("kartverket: errors come with HTTP 200", "[io][wire][kartverket]") {
  CHECK(values_in(answer("no_data.xml")).value.empty());
  CHECK(refusal(wk::read_data(gauge("QQQ"), answer("unknown_station.xml"),
                              xml_type, {})) == ServiceErrc::invalid_parameter);
  CHECK(refusal(wk::read_levels(gauge("OSL"), answer("bad_levels.xml"),
                                xml_type, {})) ==
        ServiceErrc::invalid_parameter);
  CHECK(
      refusal(wk::read_levels(
          gauge("OSL"),
          "<tide><error>Invalid reference level codenumber (X)</error></tide>",
          xml_type, {})) == ServiceErrc::datum_unavailable);
  CHECK(refusal(wk::read_levels(gauge("OSL"), "<html/>", "text/html", {})) ==
        ServiceErrc::unexpected_content);
  CHECK(refusal(wk::read_levels(gauge("OSL"), "<other/>", xml_type, {})) ==
        ServiceErrc::unexpected_content);
  CHECK_FALSE(wk::read_levels(gauge("OSL"), "<tide>", xml_type, {}));
  // The words may stand below the error, and after another element of it.
  CHECK(refusal(wk::read_levels(
            gauge("OSL"),
            "<tide><error><code/><text>Unknown station</text></error></tide>",
            xml_type, {})) == ServiceErrc::invalid_parameter);
  CHECK(refusal(wk::read_levels(gauge("OSL"), "<tide><error/></tide>", xml_type,
                                {})) == ServiceErrc::unknown);
}
