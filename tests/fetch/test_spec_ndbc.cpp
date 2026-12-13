// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The NDBC standard-met spec through the machine (docs/providers-design.md
// §5.2, §4.10): the named P7 items ndbc_two_eras_merge (L14) and
// ndbc_no_wrapper (L15), the latest month's clip, against the recorded files
// of tests/fixtures/io/ndbc/ (provenance.txt).

#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/provider/ndbc.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/plan/ndbc.hpp"
#include "mov/fetch/spec/ndbc.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/io/wire/ndbc.hpp"
#include "spec_driver.hpp"
#include "spec_test_support.hpp"

namespace {

namespace core = mov::core;
namespace fn = mov::fetch::ndbc;
using mov::fetch::OneStage;
using mov::fetch::WireRequest;
using mov::fetch::test::at;
using mov::fetch::test::Canned;
using mov::fetch::test::fixture_text;
using mov::fetch::test::span;
using mov::fetch::test::SpecDriver;
using mov::fetch::test::url_of;
using Plan = OneStage<fn::StdMetSpec>;

core::ndbc::StdMet stdmet(core::TimeRange range) {
  return {.station = mov::fetch::test::station<core::provider::Ndbc>("41002"),
          .range = range};
}

/// Answers the files named in `files` (URL path -> fixture), 404 otherwise.
auto files(std::vector<std::pair<std::string, std::string>> table) {
  return [table = std::move(table)](const WireRequest& w) {
    const std::string url = url_of(w.target);
    for (const auto& [path, name] : table) {
      if (url.ends_with(path)) {
        return std::optional<Canned>{
            Canned{.body = fixture_text("io/ndbc/" + name),
                   .content_type = "text/plain"}};
      }
    }
    return std::optional<Canned>{Canned{.status = 404, .body = "not found"}};
  };
}

/// The column of a quantity, keyed as the value keeps it.
const core::TimeSeries* column(const mov::io::Part& part, core::Quantity q) {
  const auto it = part.columns().find(mov::io::ColumnKey{.quantity = q});
  return it == part.columns().end() ? nullptr : &it->second;
}

}  // namespace

TEST_CASE("ndbc_two_eras_merge: two headers merge into one series a column",
          "[fetch][spec][ndbc][regression][L14]") {
  SpecDriver<Plan> driver{files({{"/41002h1999.txt.gz", "41002h1999.txt"},
                                 {"/41002h2019.txt.gz", "41002h2019.txt"}})};
  const auto r = driver.run(stdmet(span(at(1999, 1, 1), at(2020, 1, 1))), {},
                            at(2026, 10, 16));
  REQUIRE(r);
  const auto* vis = column(r->value, core::Quantity::visibility);
  REQUIRE(vis != nullptr);
  // 1999's VIS is nmi (no units row), 2019's says mi: converted to the first
  // part's unit.
  CHECK(vis->meta().unit() == core::parse_unit("nmi"));
  const auto* pressure = column(r->value, core::Quantity::air_pressure);
  REQUIRE(pressure != nullptr);
  CHECK(pressure->times().front() < at(2000, 1, 1));
  CHECK(pressure->times().back() > at(2019, 1, 1));
  // TIDE only in 2019.
  const auto* tide = column(r->value, core::Quantity::water_level);
  REQUIRE(tide != nullptr);
  CHECK(tide->times().front() >= at(2019, 1, 1));
  CHECK(mov::fetch::test::count_fetch<mov::fetch::FellBack>(
            r->trail.warnings) == 0);
}

TEST_CASE("ndbc_no_wrapper: every file asked for is a direct file under /data/",
          "[fetch][spec][ndbc][regression][L15]") {
  SpecDriver<Plan> driver{files({})};
  const auto r = driver.run(stdmet(span(at(2025, 6, 1), at(2026, 10, 16))), {},
                            at(2026, 10, 16));
  REQUIRE(not r);
  CHECK(std::holds_alternative<mov::fetch::NoData>(r.error().error));
  REQUIRE(driver.sent().size() > 10);
  for (const std::string& url : driver.sent()) {
    CHECK(url.starts_with("https://www.ndbc.noaa.gov/data/"));
    CHECK(url.find("view_text_file") == std::string::npos);
  }
}

TEST_CASE("the CGI wrapper's body is no standard-met file (L15)",
          "[fetch][spec][ndbc][regression]") {
  SpecDriver<Plan> driver{
      files({{"/41002h2019.txt.gz", "view_text_file_missing.txt"}})};
  const auto r = driver.run(stdmet(span(at(2019, 1, 1), at(2019, 2, 1))), {},
                            at(2026, 10, 16));
  REQUIRE(not r);
  CHECK(std::holds_alternative<mov::io::ParseError>(r.error().error));
}

TEST_CASE("the latest month's file is clipped to the month asked for",
          "[fetch][spec][ndbc]") {
  SECTION("this year's month: its rows") {
    SpecDriver<Plan> driver{files({{"/Sep/41002.txt", "Sep_41002.txt"}})};
    const auto r = driver.run(stdmet(span(at(2026, 9, 1), at(2026, 10, 1))), {},
                              at(2026, 10, 15));
    REQUIRE(r);
    const auto* wspd = column(r->value, core::Quantity::wind_speed);
    REQUIRE(wspd != nullptr);
    CHECK(wspd->size() == 12);
    CHECK(mov::fetch::test::count_fetch<mov::fetch::FellBack>(
              r->trail.warnings) == 1);
  }
  SECTION("a year later the same file holds nothing of the month") {
    SpecDriver<Plan> driver{files({{"/Sep/41002.txt", "Sep_41002.txt"}})};
    const auto r = driver.run(stdmet(span(at(2027, 9, 1), at(2027, 10, 1))), {},
                              at(2027, 10, 15));
    REQUIRE(not r);
    CHECK(std::holds_alternative<mov::fetch::NoData>(r.error().error));
  }
}

TEST_CASE("realtime2 is the station's upper-case file", "[fetch][spec][ndbc]") {
  SpecDriver<Plan> driver{
      files({{"/realtime2/41002.txt", "41002_realtime2.txt"}})};
  const auto r = driver.run(stdmet(span(at(2026, 10, 3), at(2026, 10, 4))), {},
                            at(2026, 10, 15));
  REQUIRE(r);
  CHECK(column(r->value, core::Quantity::air_temperature) != nullptr);
}

TEST_CASE("NDBC sources map to io's files", "[fetch][spec][ndbc]") {
  using std::chrono::year;
  namespace wn = mov::io::wire::ndbc;
  CHECK(fn::file_of(fn::HistoricalLastYear{.year = year{2025}}) ==
        wn::File{wn::Historical{.year = year{2025}}});
  CHECK(fn::file_of(fn::MonthlyDecimal{.year = year{2026},
                                       .month = fn::LateMonth::november}) ==
        wn::File{wn::Monthly{.month = year{2026} / std::chrono::November,
                             .spelling = wn::MonthSpelling::decimal}});
  // fetch's month token and io's month code spell the same (§4.10 sync).
  for (unsigned m = 1; m <= 12; ++m) {
    CHECK(fn::month_token(fn::Monthly{.year = year{2026},
                                      .month = std::chrono::month{m}}) ==
          wn::month_code(std::chrono::month{m}, wn::MonthSpelling::letter));
  }
  const auto far = stdmet(span(at(10'001, 6, 1), at(10'001, 7, 1)));
  const auto units = fn::StdMetSpec::initial(far, at(10'002, 6, 1));
  REQUIRE(not units);
  CHECK(std::holds_alternative<mov::fetch::UnsupportedRange>(units.error()));
}
