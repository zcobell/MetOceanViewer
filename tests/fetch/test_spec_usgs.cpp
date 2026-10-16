// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The USGS specs through Then (docs/providers-design.md §5.2, §4.9): the
// site's series resolved, then the epochs' values page by page, answered
// with the recorded bodies of tests/fixtures/io/usgs/ (provenance.txt).

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "mov/core/daily_series.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/fetch/spec/usgs.hpp"
#include "mov/io/warning.hpp"
#include "spec_driver.hpp"
#include "spec_test_support.hpp"

namespace {

namespace core = mov::core;
namespace cu = mov::core::usgs;
namespace fu = mov::fetch::usgs;
using mov::fetch::OneStage;
using mov::fetch::TwoStages;
using mov::fetch::WireRequest;
using mov::fetch::test::at;
using mov::fetch::test::Canned;
using mov::fetch::test::fixture_text;
using mov::fetch::test::span;
using mov::fetch::test::SpecDriver;
using mov::fetch::test::url_of;
using Usgs = core::provider::Usgs;
using ContinuousPlan =
    TwoStages<fu::SeriesSpec<cu::Continuous>, fu::Resolve, fu::ContinuousSpec>;
using DailyPlan =
    TwoStages<fu::SeriesSpec<cu::Daily>, fu::Resolve, fu::DailySpec>;

Canned usgs(std::string_view name) {
  return Canned{.body = fixture_text("io/usgs/" + std::string{name}),
                .content_type = "application/geo+json"};
}

cu::Continuous discharge(core::TimeRange range) {
  return {
      .station = mov::fetch::test::station<Usgs>("USGS-01646500"),
      .series = cu::ByParameter{.parameter = *cu::ParameterCode::make("00060")},
      .range = range};
}

/// Answers combined-metadata with `series` and the n-th values request with
/// the n-th of `pages`.
class Pages {
 public:
  Pages(std::string series, std::vector<std::string> pages)
      : series_{std::move(series)}, pages_{std::move(pages)} {}

  std::optional<Canned> operator()(const WireRequest& w) {
    const std::string url = url_of(w.target);
    if (url.find("/combined-metadata/") != std::string::npos) {
      return usgs(series_);
    }
    if (next_ >= pages_.size()) {
      return std::nullopt;
    }
    return usgs(pages_[next_++]);
  }

 private:
  std::string series_;
  std::vector<std::string> pages_;
  std::size_t next_ = 0;
};

}  // namespace

TEST_CASE("a USGS fetch resolves the series, then follows the cursor chain",
          "[fetch][spec][usgs]") {
  SpecDriver<ContinuousPlan> driver{Pages{
      "series_by_parameter.json",
      {"continuous_chain_page1.json", "continuous_chain_page2.json",
       "continuous_chain_page3.json", "continuous_chain_page4_echo.json"}}};
  const auto r =
      driver.run(discharge(span(at(2026, 10, 1), at(2026, 10, 1, 0, 30))), {},
                 at(2026, 10, 2));
  REQUIRE(r);
  CHECK(r->value.size() == 6);
  // One resolution, three pages: page 3's offset link is the echo of a
  // full last page, which a later page never follows (§4.9).
  REQUIRE(driver.sent().size() == 4);
  CHECK(driver.sent()[1].find("datetime=2026-10-01T00:00:00Z/"
                              "2026-10-01T00:29:59Z") != std::string::npos);
  CHECK(driver.sent()[2].find("cursor=") != std::string::npos);
  CHECK(driver.sent()[3].find("cursor=") != std::string::npos);
}

TEST_CASE("an offset echo is followed from a chain's first page only",
          "[fetch][spec][usgs]") {
  SpecDriver<ContinuousPlan> driver{Pages{
      "series_by_parameter.json",
      {"continuous_full_last_page.json", "continuous_after_offset_link.json"}}};
  const auto r =
      driver.run(discharge(span(at(2026, 10, 1), at(2026, 10, 1, 0, 15))), {},
                 at(2026, 10, 2));
  REQUIRE(r);
  CHECK(r->value.size() == 3);
  REQUIRE(driver.sent().size() == 3);
  CHECK(driver.sent()[2].find("offset=3") != std::string::npos);
  CHECK(fu::link_to_follow(mov::io::wire::usgs::NoNext{}, true) ==
        std::nullopt);
}

TEST_CASE("a page whose rows leave its window fails the unit",
          "[fetch][spec][usgs]") {
  SpecDriver<ContinuousPlan> driver{
      Pages{"series_by_parameter.json", {"continuous_chain_page1.json"}}};
  const auto r =
      driver.run(discharge(span(at(2026, 10, 1), at(2026, 10, 1, 0, 4))), {},
                 at(2026, 10, 2));
  REQUIRE(not r);
  const auto* paging = std::get_if<mov::fetch::PagingError>(&r.error().error);
  REQUIRE(paging != nullptr);
  CHECK(paging->rule == mov::fetch::PagingRule::outside_window);
}

TEST_CASE("a request without a sublocation at a site of several is ambiguous",
          "[fetch][spec][usgs]") {
  SpecDriver<ContinuousPlan> driver{Pages{"series_sublocations.json", {}}};
  cu::Continuous req = discharge(span(at(2026, 10, 1), at(2026, 10, 2)));
  req.station = mov::fetch::test::station<Usgs>("USGS-02431011");
  req.series = cu::ByParameter{.parameter = *cu::ParameterCode::make("00065")};
  const auto r = driver.run(req, {}, at(2026, 10, 3));
  REQUIRE(not r);
  const auto* ambiguous =
      std::get_if<mov::fetch::AmbiguousSeries>(&r.error().error);
  REQUIRE(ambiguous != nullptr);
  CHECK(ambiguous->candidates.size() == 3);
  CHECK(r.error().unit ==
        mov::fetch::UnitLabel{mov::fetch::Resolution{.page = 0}});
  CHECK(driver.sent().size() == 1);
}

TEST_CASE("a refused USGS request is the service's error",
          "[fetch][spec][usgs]") {
  SpecDriver<ContinuousPlan> driver{[](const WireRequest&) {
    Canned c = usgs("error_time_envelope.json");
    c.content_type = "application/json";
    return std::optional<Canned>{c};
  }};
  const auto r = driver.run(discharge(span(at(2026, 10, 1), at(2026, 10, 2))),
                            {}, at(2026, 10, 3));
  REQUIRE(not r);
  CHECK(std::holds_alternative<mov::io::wire::ServiceError>(r.error().error));
}

TEST_CASE("daily values are resolved by id, paged and merged by day",
          "[fetch][spec][usgs]") {
  const cu::Daily req{
      .station = mov::fetch::test::station<Usgs>("USGS-01646500"),
      .series = cu::ByTimeSeries{.id = *cu::TimeSeriesId::make(
                                     "2cf409b0d9694c01828f5d4ff14586a5")},
      .days = *core::DayRange::make(
          std::chrono::local_days{std::chrono::year{2026} / 9 / 20},
          std::chrono::local_days{std::chrono::year{2026} / 10 / 1})};
  SpecDriver<DailyPlan> driver{
      Pages{"series_site.json",
            {"daily_chain_page1.json", "daily_chain_page2.json",
             "daily_chain_page3.json"}}};
  const auto r = driver.run(req, {}, at(2026, 10, 2));
  REQUIRE(r);
  CHECK(r->value.size() == 11);
  CHECK(r->value.days().front() ==
        std::chrono::local_days{std::chrono::year{2026} / 9 / 20});
  CHECK(r->value.statistic() == cu::StatisticId::mean());
  CHECK(driver.sent()[1].find("datetime=2026-09-20/2026-09-30") !=
        std::string::npos);
}

TEST_CASE("a site's series are every row of its combined metadata",
          "[fetch][spec][usgs]") {
  using Plan = OneStage<fu::SeriesSpec<core::StationId<Usgs>>>;
  SpecDriver<Plan> driver{[](const WireRequest& w) {
    CHECK(url_of(w.target).find("data_type=Continuous values,Daily values") !=
          std::string::npos);
    return std::optional<Canned>{usgs("series_site.json")};
  }};
  const auto r = driver.run(mov::fetch::test::station<Usgs>("USGS-01646500"),
                            {}, at(2026, 10, 2));
  REQUIRE(r);
  CHECK(r->value.size() == 68);
}

TEST_CASE("daily parts merge by day, the earlier part winning",
          "[fetch][spec][usgs]") {
  const auto day = [](unsigned d) {
    return std::chrono::local_days{std::chrono::year{2026} / 9 /
                                   std::chrono::day{d}};
  };
  const auto meta = [](std::string_view unit) {
    return core::SeriesMeta::make({.quantity = core::Quantity::discharge,
                                   .label = "Discharge",
                                   .unit = core::parse_unit(unit)});
  };
  const auto series = [&](std::string_view unit,
                          std::vector<std::chrono::local_days> days, double v) {
    std::vector<core::Sample> samples(days.size(), *core::Sample::of(v));
    return *core::DailySeries::make(meta(unit), std::move(days),
                                    std::move(samples),
                                    cu::StatisticId::mean());
  };

  SECTION("an overlap keeps the first part's day") {
    const auto r = fu::merge_daily({series("ft3/s", {day(1), day(2)}, 1.0),
                                    series("ft3/s", {day(2), day(3)}, 2.0)});
    REQUIRE(r);
    CHECK(r->value.size() == 3);
    CHECK(r->value.samples()[1].value() == 1.0);
    CHECK(r->warnings.size() == 1);
  }
  SECTION("another unit of the family is converted to the first's") {
    const auto r = fu::merge_daily(
        {series("m3/s", {day(1)}, 1.0), series("ft3/s", {day(2)}, 1.0)});
    REQUIRE(r);
    CHECK(r->value.meta().unit() == core::parse_unit("m3/s"));
    const auto converted = r->value.samples()[1].value();
    REQUIRE(converted.has_value());
    CHECK(converted.value_or(1.0) < 0.03);
  }
  SECTION("an incompatible unit or another quantity does not merge") {
    const auto unit = fu::merge_daily(
        {series("ft3/s", {day(1)}, 1.0), series("ft", {day(2)}, 1.0)});
    REQUIRE(not unit);
    CHECK(std::holds_alternative<mov::io::UnitMismatch>(unit.error()));
    auto other = *core::DailySeries::make(
        core::SeriesMeta::make({.quantity = core::Quantity::water_level}),
        {day(5)}, {core::Sample{}}, cu::StatisticId::mean());
    const auto meta_mismatch =
        fu::merge_daily({series("ft3/s", {day(1)}, 1.0), other});
    REQUIRE(not meta_mismatch);
    CHECK(std::holds_alternative<mov::io::MetaMismatch>(meta_mismatch.error()));
  }
  SECTION("no parts is no data") {
    const auto r = fu::merge_daily({});
    REQUIRE(not r);
    CHECK(std::holds_alternative<mov::fetch::NoData>(r.error()));
  }
}
