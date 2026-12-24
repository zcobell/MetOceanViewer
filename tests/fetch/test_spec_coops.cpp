// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The CO-OPS data spec through the machine (docs/providers-design.md §5.2,
// §6.1), answered with the recorded bodies of tests/fixtures/io/coops/ and
// synthetic ones in their shape.

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/plan.hpp"
#include "mov/io/part.hpp"
#include "mov/io/warning.hpp"
#include "spec_driver.hpp"
#include "spec_test_support.hpp"

namespace {

namespace cc = mov::core::coops;
namespace core = mov::core;
namespace fc = mov::fetch::coops;
using mov::fetch::OneStage;
using mov::fetch::WireRequest;
using mov::fetch::test::at;
using mov::fetch::test::Canned;
using mov::fetch::test::fixture_text;
using mov::fetch::test::query_value;
using mov::fetch::test::span;
using mov::fetch::test::SpecDriver;
using mov::fetch::test::url_of;
using Plan = OneStage<fc::DataSpec>;
using Coops = core::provider::Coops;

cc::Request request(cc::Product product, core::TimeRange range) {
  return {.station = mov::fetch::test::station<Coops>("8729840"),
          .range = range,
          .product = product};
}

cc::Product observed(cc::Observed o, cc::Datum d = cc::Datum::msl) {
  return cc::WaterLevel{.kind = cc::ObservedLevel{.series = o}, .datum = d};
}

std::optional<Canned> fixture(std::string_view name) {
  return Canned{.body = fixture_text("io/coops/" + std::string{name})};
}

/// A datagetter body with `n` records from `begin`, `step` apart.
std::string data_body(core::Time begin, int n, std::chrono::minutes step) {
  std::string body = R"({"metadata":{"id":"8729840"},"data":[)";
  for (int i = 0; i < n; ++i) {
    const auto t = std::chrono::floor<std::chrono::minutes>(begin) + (i * step);
    body += std::format(
        R"({}{{"t":"{:%Y-%m-%d %H:%M}","v":"{}.5","s":"0","f":"0,0,0,0","q":"v"}})",
        i == 0 ? "" : ",", t, i);
  }
  return body + "]}";
}

/// The predictions body, with `n` records from `begin`, `step` apart.
std::string prediction_body(core::Time begin, int n,
                            std::chrono::minutes step) {
  std::string body = R"({"predictions":[)";
  for (int i = 0; i < n; ++i) {
    const auto t = std::chrono::floor<std::chrono::minutes>(begin) + (i * step);
    body += std::format(R"({}{{"t":"{:%Y-%m-%d %H:%M}","v":"{}.5"}})",
                        i == 0 ? "" : ",", t, i);
  }
  return body + "]}";
}

}  // namespace

TEST_CASE("a CO-OPS water level is one exchange per window and one series",
          "[fetch][spec][coops]") {
  SpecDriver<Plan> driver{[](const WireRequest& w) {
    CHECK(query_value(url_of(w.target), "product") == "water_level");
    CHECK(query_value(url_of(w.target), "datum") == "MSL");
    return fixture("water_level.json");
  }};
  const auto r =
      driver.run(request(observed(cc::Observed::six_minute),
                         span(at(2026, 10, 1), at(2026, 10, 1, 0, 31))),
                 {}, at(2026, 10, 2));
  REQUIRE(r);
  REQUIRE(std::holds_alternative<core::TimeSeries>(r->value));
  const auto& series = std::get<core::TimeSeries>(r->value);
  CHECK(series.size() == 6);
  CHECK(series.meta().quantity() ==
        core::QuantityId{core::Quantity::water_level});
  CHECK(driver.sent().size() == 1);
  CHECK(r->trail.stats.exchanges == 1);
}

TEST_CASE("CO-OPS windows are disjoint and merge without duplicates (L1)",
          "[fetch][spec][coops][regression]") {
  // One-minute water level: 4-day windows, so 5 days are two exchanges.
  SpecDriver<Plan> driver{[](const WireRequest& w) -> std::optional<Canned> {
    const std::string begin = query_value(url_of(w.target), "begin_date");
    const core::Time t =
        begin == "20261001 00:00" ? at(2026, 10, 1) : at(2026, 10, 5);
    return Canned{.body = data_body(t, 3, std::chrono::minutes{1})};
  }};
  const auto r = driver.run(request(observed(cc::Observed::one_minute),
                                    span(at(2026, 10, 1), at(2026, 10, 6))),
                            {}, at(2026, 10, 7));
  REQUIRE(r);
  REQUIRE(driver.sent().size() == 2);
  CHECK(query_value(driver.sent()[0], "end_date") == "20261004 23:59");
  CHECK(query_value(driver.sent()[1], "begin_date") == "20261005 00:00");
  CHECK(std::get<core::TimeSeries>(r->value).size() == 6);
  CHECK(mov::fetch::test::count_io(
            r->trail.warnings, mov::io::WarningCode::duplicate_times_dropped) ==
        0);
}

TEST_CASE("observed versus predicted is two exchanges and one pair",
          "[fetch][spec][coops]") {
  const cc::Product pair = cc::WaterLevel{
      .kind = cc::ObservedVsPredicted{.grid = cc::PairedGrid::six_minute},
      .datum = cc::Datum::msl};
  SpecDriver<Plan> driver{[](const WireRequest& w) {
    return fixture(query_value(url_of(w.target), "product") == "predictions"
                       ? "predictions.json"
                       : "water_level.json");
  }};
  const auto r =
      driver.run(request(pair, span(at(2026, 10, 1), at(2026, 10, 1, 0, 31))),
                 {}, at(2026, 10, 2));
  REQUIRE(r);
  REQUIRE(std::holds_alternative<core::ObsVsPred>(r->value));
  const auto& p = std::get<core::ObsVsPred>(r->value);
  CHECK(p.observed.size() == 6);
  CHECK(p.predicted.size() == 3);
  // Each half carries the request's datum in its own exchange (L10).
  for (const std::string& url : driver.sent()) {
    CHECK(query_value(url, "datum") == "MSL");
  }
}

TEST_CASE("a pair whose predictions are absent keeps the observed half",
          "[fetch][spec][coops]") {
  const cc::Product pair = cc::WaterLevel{
      .kind = cc::ObservedVsPredicted{.grid = cc::PairedGrid::six_minute},
      .datum = cc::Datum::msl};
  SpecDriver<Plan> driver{[](const WireRequest& w) {
    return fixture(query_value(url_of(w.target), "product") == "predictions"
                       ? "error_no_predictions.json"
                       : "water_level.json");
  }};
  const auto r =
      driver.run(request(pair, span(at(2026, 10, 1), at(2026, 10, 1, 0, 31))),
                 {}, at(2026, 10, 2));
  REQUIRE(r);
  REQUIRE(std::holds_alternative<fc::PartialPair>(r->value));
  const auto& partial = std::get<fc::PartialPair>(r->value);
  CHECK(partial.missing == fc::PairHalf::predicted);
  CHECK(partial.present.meta().quantity() ==
        core::QuantityId{core::Quantity::water_level});
  CHECK(mov::fetch::test::count_fetch<mov::fetch::PartlyAbsent>(
            r->trail.warnings) == 1);
}

TEST_CASE("a pair past now: observations to now, predictions to the end",
          "[fetch][spec][coops]") {
  const cc::Product pair = cc::WaterLevel{
      .kind = cc::ObservedVsPredicted{.grid = cc::PairedGrid::six_minute},
      .datum = cc::Datum::msl};
  const core::Time now = at(2026, 10, 2);
  constexpr std::chrono::hours step{24};
  // As the API answers: predictions for the whole window; the observations
  // so far, or "no data" for a window with none (HTTP 200).
  SpecDriver<Plan> driver{[&](const WireRequest& w) -> std::optional<Canned> {
    const std::string url = url_of(w.target);
    const std::string day = query_value(url, "begin_date");
    const core::Time begin =
        at(std::stoi(day.substr(0, 4)),
           static_cast<unsigned>(std::stoi(day.substr(4, 2))),
           static_cast<unsigned>(std::stoi(day.substr(6, 2))));
    if (query_value(url, "product") == "predictions") {
      return Canned{.body = prediction_body(begin, 3, step)};
    }
    if (begin > now) {
      return fixture("error_no_data.json");
    }
    return Canned{.body = data_body(begin, 2, step)};
  }};

  SECTION("a range straddling now, in two windows") {
    const auto r = driver.run(
        request(pair, span(at(2026, 10, 1), at(2026, 11, 20))), {}, now);
    REQUIRE(r);
    REQUIRE(std::holds_alternative<core::ObsVsPred>(r->value));
    const auto& p = std::get<core::ObsVsPred>(r->value);
    CHECK(p.observed.size() == 2);
    CHECK(p.observed.times().back() == now);
    CHECK(p.predicted.size() == 6);
    CHECK(p.predicted.times().back() > at(2026, 11, 1));
    CHECK(driver.sent().size() == 4);
  }
  SECTION("a range wholly after now: the predictions alone, no failure") {
    const auto r = driver.run(
        request(pair, span(at(2026, 11, 1), at(2026, 11, 20))), {}, now);
    REQUIRE(r);
    REQUIRE(std::holds_alternative<fc::PartialPair>(r->value));
    const auto& partial = std::get<fc::PartialPair>(r->value);
    CHECK(partial.missing == fc::PairHalf::observed);
    CHECK(partial.present.size() == 3);
  }
}

TEST_CASE("CO-OPS wind is speed, direction and gust", "[fetch][spec][coops]") {
  SpecDriver<Plan> driver{
      [](const WireRequest&) { return fixture("wind.json"); }};
  const auto r = driver.run(
      request(cc::Meteorological{.product = cc::Met::wind,
                                 .interval = cc::MetInterval::six_minute},
              span(at(2026, 10, 1), at(2026, 10, 1, 0, 31))),
      {}, at(2026, 10, 2));
  REQUIRE(r);
  REQUIRE(std::holds_alternative<fc::WindSeries>(r->value));
  const auto& w = std::get<fc::WindSeries>(r->value);
  CHECK(w.speed.size() == 6);
  CHECK(w.direction.meta().quantity() ==
        core::QuantityId{core::Quantity::wind_direction});
  CHECK(w.gust.meta().quantity() ==
        core::QuantityId{core::Quantity::wind_gust});
}

TEST_CASE("CO-OPS refusals: no data, retried station, gateway, others",
          "[fetch][spec][coops]") {
  const auto range = span(at(2026, 10, 1), at(2026, 10, 1, 0, 31));
  const auto level = observed(cc::Observed::six_minute);

  SECTION("no data in every window is NoData") {
    SpecDriver<Plan> driver{
        [](const WireRequest&) { return fixture("error_no_data.json"); }};
    const auto r = driver.run(request(level, range), {}, at(2026, 10, 2));
    REQUIRE(not r);
    CHECK(std::holds_alternative<mov::fetch::NoData>(r.error().error));
  }
  SECTION("the station-or-system message is retried once, then fails") {
    SpecDriver<Plan> driver{
        [](const WireRequest&) { return fixture("error_station.json"); }};
    const auto r = driver.run(request(level, range), {}, at(2026, 10, 2));
    REQUIRE(not r);
    const auto* e = std::get_if<mov::io::wire::ServiceError>(&r.error().error);
    REQUIRE(e != nullptr);
    CHECK(e->code() == mov::io::wire::ServiceErrc::station_or_system);
    CHECK(driver.sent().size() == 2);
  }
  SECTION("a gateway failure is retried and the retry's data kept") {
    int calls = 0;
    SpecDriver<Plan> driver{[&calls](const WireRequest&) {
      return fixture(++calls == 1 ? "gateway_error.json" : "water_level.json");
    }};
    const auto r = driver.run(request(level, range), {}, at(2026, 10, 2));
    REQUIRE(r);
    CHECK(calls == 2);
    CHECK(mov::fetch::test::count_fetch<mov::fetch::Retried>(
              r->trail.warnings) == 1);
  }
  SECTION("a datum refusal fails at once") {
    SpecDriver<Plan> driver{[](const WireRequest&) {
      return fixture("error_datum_not_at_station.json");
    }};
    const auto r = driver.run(request(level, range), {}, at(2026, 10, 2));
    REQUIRE(not r);
    CHECK(driver.sent().size() == 1);
  }
  SECTION("a body that is not JSON is a parse error") {
    SpecDriver<Plan> driver{
        [](const WireRequest&) { return Canned{.body = "{\"data\": [}"}; }};
    const auto r = driver.run(request(level, range), {}, at(2026, 10, 2));
    REQUIRE(not r);
    CHECK(std::holds_alternative<mov::io::ParseError>(r.error().error));
  }
}

TEST_CASE("CO-OPS refusals with HTTP 400 decide as in a 200 (decision 40)",
          "[fetch][spec][coops][decision-40]") {
  const auto range = span(at(2026, 10, 1), at(2026, 10, 1, 0, 31));
  const auto level = observed(cc::Observed::six_minute);
  const auto with_400 = [](std::string_view name) {
    return Canned{.status = 400,
                  .body = fixture_text("io/coops/" + std::string{name})};
  };
  const auto service_error = [](const auto& r) {
    REQUIRE(not r);
    const auto* e = std::get_if<mov::io::wire::ServiceError>(&r.error().error);
    REQUIRE(e != nullptr);
    CHECK(e->origin() == mov::io::wire::Origin::coops_data);
    return *e;
  };
  using mov::io::wire::ServiceErrc;

  SECTION("station_or_system is retried once, then fails with its words") {
    SpecDriver<Plan> driver{
        [&](const WireRequest&) { return with_400("error_station.json"); }};
    const auto e =
        service_error(driver.run(request(level, range), {}, at(2026, 10, 2)));
    CHECK(e.code() == ServiceErrc::station_or_system);
    CHECK(e.text() ==
          "The station is not a valid station or there is system error.");
    CHECK(driver.sent().size() == 2);
  }
  SECTION("station_or_system, then data on the retry") {
    int calls = 0;
    SpecDriver<Plan> driver{[&](const WireRequest&) {
      return ++calls == 1 ? std::optional{with_400("error_station.json")}
                          : fixture("water_level.json");
    }};
    const auto r = driver.run(request(level, range), {}, at(2026, 10, 2));
    REQUIRE(r);
    CHECK(calls == 2);
  }
  SECTION("each other refusal fails at once with its code") {
    for (const auto& [name, code] :
         {std::pair{"error_range.json", ServiceErrc::range_exceeded},
          std::pair{"error_datum_missing.json", ServiceErrc::datum_unavailable},
          std::pair{"error_datum_invalid.json", ServiceErrc::datum_unavailable},
          std::pair{"error_datum_not_at_station.json",
                    ServiceErrc::datum_unavailable},
          std::pair{"error_wrong_date.json", ServiceErrc::invalid_parameter},
          std::pair{"error_bad_product.txt", ServiceErrc::invalid_parameter}}) {
      INFO(name);
      SpecDriver<Plan> driver{
          [&](const WireRequest&) { return with_400(name); }};
      const auto e =
          service_error(driver.run(request(level, range), {}, at(2026, 10, 2)));
      CHECK(e.code() == code);
      CHECK(driver.sent().size() == 1);
    }
  }
  SECTION("a 400 whose body states no refusal stays HttpError 400") {
    const mov::fetch::Error http400{mov::fetch::HttpError{
        .status = 400, .origin = mov::io::wire::Origin::coops_data}};
    for (const Canned& canned :
         {Canned{.status = 400, .body = "{\"data\": [}"},
          Canned{.status = 400,
                 .body = "Bad Request",
                 .content_type = "text/plain"},
          Canned{.status = 400,
                 .body = "<html>Bad Request</html>",
                 .content_type = "text/html"},
          Canned{.status = 400, .body = ""}, with_400("gateway_error.json"),
          with_400("error_no_data.json"), with_400("water_level.json")}) {
      INFO(canned.body.substr(0, 40));
      SpecDriver<Plan> driver{
          [&](const WireRequest&) { return std::optional{canned}; }};
      const auto r = driver.run(request(level, range), {}, at(2026, 10, 2));
      REQUIRE(not r);
      CHECK(r.error().error == http400);
      CHECK(driver.sent().size() == 1);
    }
  }
}

TEST_CASE("a CO-OPS range whose dates cannot be spelled fails at start",
          "[fetch][spec][coops]") {
  const core::Time far{std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::sys_days{std::chrono::year{10'001} / 1 / 1}
          .time_since_epoch())};
  const auto req = request(observed(cc::Observed::hourly),
                           span(far, far + std::chrono::hours{2}));
  const auto units = fc::DataSpec::initial(req, at(2026, 10, 1));
  REQUIRE(not units);
  CHECK(std::holds_alternative<mov::fetch::UnsupportedRange>(units.error()));
}

TEST_CASE("the CO-OPS merge refuses columns of no product's shape",
          "[fetch][spec][coops]") {
  const auto series = [](core::Quantity q) {
    return *core::TimeSeries::make(
        {at(2026, 1, 1)}, {core::Sample{}},
        core::SeriesMeta::make({.quantity = q, .unit = std::nullopt}));
  };
  mov::io::Part part;
  REQUIRE(part.insert(series(core::Quantity::air_temperature)));
  REQUIRE(part.insert(series(core::Quantity::water_temperature)));
  const auto merged = fc::DataSpec::merge(
      request(cc::Meteorological{.product = cc::Met::air_temperature,
                                 .interval = cc::MetInterval::six_minute},
              span(at(2026, 1, 1), at(2026, 1, 2))),
      {part}, {});
  REQUIRE(not merged);
  CHECK(std::holds_alternative<mov::io::FormatError>(merged.error()));
}
