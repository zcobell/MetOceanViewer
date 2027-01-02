// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The providers over the FakeTransport replaying recorded exchanges
// (docs/providers-design.md §10.2): one happy path per provider and flow,
// against the cassettes in tests/fixtures/providers/cassettes/
// (provenance.txt there).

#include <QByteArray>
#include <QFuture>
#include <QString>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <variant>
#include <vector>

#include "mov/core/ascii.hpp"
#include "mov/core/daily_series.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/version.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/spec/coops.hpp"
#include "mov/fetch/spec/github.hpp"
#include "mov/fetch/spec/wire.hpp"
#include "mov/io/wire/service.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/gauge_provider.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/cassette.hpp"
#include "mov/test/providers/provider_test_support.hpp"

namespace {

namespace cc = mov::core::coops;
namespace cu = mov::core::usgs;
namespace core = mov::core;
using namespace mov::providers;
using namespace mov::test::providers;

cc::Request water_level(cc::LevelKind kind, core::TimeRange range) {
  return {.station = station<core::provider::Coops>("8729840"),
          .range = range,
          .product = cc::WaterLevel{.kind = kind, .datum = cc::Datum::msl}};
}

/// Whether a data provider serves requests of type R.
template <class R>
concept has_provider = requires { typename ProviderFor<R>; };

}  // namespace

TEST_CASE("each request has one data provider, in the networks' order",
          "[providers]") {
  STATIC_REQUIRE(
      std::is_same_v<ProviderFor<mov::core::coops::Request>, CoopsProvider>);
  STATIC_REQUIRE(
      std::is_same_v<ProviderFor<mov::core::usgs::Request>, UsgsProvider>);
  STATIC_REQUIRE(
      std::is_same_v<ProviderFor<mov::core::ndbc::StdMet>, NdbcProvider>);
  using Kartverket = mov::core::provider::Kartverket;
  STATIC_REQUIRE(
      std::is_same_v<ProviderFor<mov::core::gauge::Request<Kartverket>>,
                     GaugeProvider<Kartverket>>);
  STATIC_REQUIRE(
      std::is_same_v<AppProviderRefs,
                     std::tuple<std::reference_wrapper<CoopsProvider>,
                                std::reference_wrapper<UsgsProvider>,
                                std::reference_wrapper<NdbcProvider>>>);
  // Only a request of a data provider has one.
  STATIC_REQUIRE_FALSE(has_provider<int>);
  STATIC_REQUIRE_FALSE(has_provider<mov::core::ProviderRequest>);
  STATIC_REQUIRE(has_provider<mov::core::ndbc::StdMet>);

  // Nothing is fetched: the network is never asked.
  auto fake = fake_network({});
  CoopsProvider coops{*fake.network};
  UsgsProvider usgs{*fake.network};
  NdbcProvider ndbc{*fake.network};
  const AppProviderRefs refs{coops, usgs, ndbc};
  const mov::core::AppRequest request = core::ndbc::StdMet{
      .station = station<core::provider::Ndbc>("41002"),
      .range = span(at(2026y / 9 / 30, 22h), at(2026y / 10 / 1, 2h))};
  const bool to_ndbc = std::visit(
      [&](const auto& r) {
        return static_cast<const void*>(&provider_for(refs, r)) == &ndbc;
      },
      request);
  CHECK(to_ndbc);

  // Assigning the references rebinds them: the providers are untouched.
  CoopsProvider other_coops{*fake.network};
  UsgsProvider other_usgs{*fake.network};
  NdbcProvider other_ndbc{*fake.network};
  AppProviderRefs rebound = refs;
  rebound = AppProviderRefs{other_coops, other_usgs, other_ndbc};
  CHECK(&provider<CoopsProvider>(rebound) == &other_coops);
  CHECK(&provider<NdbcProvider>(refs) == &ndbc);
}

TEST_CASE("CO-OPS: a water level from a recorded exchange",
          "[providers][coops][cassette]") {
  const auto cassette = Cassette::load("coops_water_level");
  auto fake = fake_network(cassette.script());
  CoopsProvider provider{*fake.network};
  const auto r = finish(provider.fetch(
      water_level(cc::ObservedLevel{.series = cc::Observed::six_minute},
                  span(at(2026y / 10 / 1), at(2026y / 10 / 1, 1h)))));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  const auto& value = (*r)->value;
  CHECK(value.station.value() == "8729840");
  REQUIRE(std::holds_alternative<core::TimeSeries>(value.data));
  CHECK(std::get<core::TimeSeries>(value.data).size() == 10);
}

TEST_CASE("CO-OPS: observed versus predicted, two exchanges a window",
          "[providers][coops][cassette]") {
  const auto cassette = Cassette::load("coops_pair");
  auto fake = fake_network(cassette.script());
  CoopsProvider provider{*fake.network};
  const auto r = finish(provider.fetch(
      water_level(cc::ObservedVsPredicted{.grid = cc::PairedGrid::six_minute},
                  span(at(2026y / 10 / 1), at(2026y / 10 / 1, 1h)))));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  REQUIRE(std::holds_alternative<core::ObsVsPred>((*r)->value.data));
  const auto& pair = std::get<core::ObsVsPred>((*r)->value.data);
  CHECK(pair.observed.size() == 10);
  CHECK(pair.predicted.size() == 10);
  CHECK(fake.log->requests.size() == 2);
}

TEST_CASE("CO-OPS: one-minute water level over two windows, in plan order",
          "[providers][coops][cassette]") {
  const auto cassette = Cassette::load("coops_one_minute_windows");
  auto fake = fake_network(cassette.script());
  CoopsProvider provider{*fake.network};
  const auto r = finish(provider.fetch(
      water_level(cc::ObservedLevel{.series = cc::Observed::one_minute},
                  span(at(2026y / 10 / 1), at(2026y / 10 / 5, 10min)))));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  const auto& series = std::get<core::TimeSeries>((*r)->value.data);
  CHECK(series.times().front() == at(2026y / 10 / 1));
  CHECK(series.times().back() == at(2026y / 10 / 5, 9min));
  CHECK((*r)->trail.stats.exchanges == 2);
}

TEST_CASE("CO-OPS: a refusal answered with HTTP 400 is the refusal it states",
          "[providers][coops][cassette][decision-40]") {
  // Recorded 2026-12-13: CO-OPS now refuses with HTTP 400 and the error
  // envelope it used to send with 200 (providers-design section 1.1). A
  // CO-OPS 400 is read for its refusal (decision 40), so the user gets the
  // classified refusal and its words, not the status.
  const auto cassette = Cassette::load("coops_refusal_400");
  auto fake = fake_network(cassette.script());
  CoopsProvider provider{*fake.network};
  const cc::Request request{
      .station = station<core::provider::Coops>("8729840"),
      .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 1h)),
      .product = cc::WaterLevel{
          .kind = cc::ObservedLevel{.series = cc::Observed::six_minute},
          .datum = cc::Datum::igld85}};
  const auto r = finish(provider.fetch(request));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(not *r);
  const auto* refused =
      std::get_if<mov::io::wire::ServiceError>(&r->error().error);
  REQUIRE(refused != nullptr);
  CHECK(refused->code() == mov::io::wire::ServiceErrc::datum_unavailable);
  CHECK(refused->origin() == mov::fetch::Origin::coops_data);
  CHECK(refused->text() == "There is no IGLD for the station: 8729840");
  CHECK(fake.log->requests.size() == 1);  // a datum refusal is not retried
}

TEST_CASE("CO-OPS: a 400 whose body states no refusal fails as that status",
          "[providers][coops][decision-40]") {
  // The gateway's own message: read as a 200's it would be retried as a
  // transient failure; at 400 it is no refusal of the service's. This pins
  // that the job hands the parse the status.
  const QByteArray gateway =
      R"({"message": "Network error communicating with endpoint"})";
  auto fake = fake_network([&gateway](const mov::providers::HttpRequest&) {
    return mov::test::providers::FakeResponse{
        .what = FakeAnswer{.status = 400, .body = gateway}};
  });
  CoopsProvider provider{*fake.network};
  const auto r = finish(provider.fetch(cc::Request{
      .station = station<core::provider::Coops>("8729840"),
      .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 1h)),
      .product = cc::WaterLevel{
          .kind = cc::ObservedLevel{.series = cc::Observed::six_minute},
          .datum = cc::Datum::mllw}}));
  REQUIRE(r);
  REQUIRE(not *r);
  CHECK(r->error().error ==
        mov::fetch::Error{mov::fetch::HttpError{
            .status = 400, .origin = mov::fetch::Origin::coops_data}});
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("USGS: instantaneous values, resolved then fetched",
          "[providers][usgs][cassette]") {
  const auto cassette = Cassette::load("usgs_continuous");
  auto fake = fake_network(cassette.script());
  UsgsProvider provider{*fake.network};
  const cu::Continuous request{
      .station = station<core::provider::Usgs>("USGS-01646500"),
      .series = cu::ByParameter{.parameter = *cu::ParameterCode::make("00060")},
      .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 2h))};
  const auto r = finish(provider.fetch(request));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  REQUIRE(std::holds_alternative<core::TimeSeries>((*r)->value.data));
  const auto& series = std::get<core::TimeSeries>((*r)->value.data);
  CHECK(series.size() == 24);
  CHECK(series.meta().quantity() ==
        core::QuantityId{core::Quantity::discharge});
}

TEST_CASE("USGS: daily values are local days, never instants (D34)",
          "[providers][usgs][cassette]") {
  const auto cassette = Cassette::load("usgs_daily");
  auto fake = fake_network(cassette.script());
  UsgsProvider provider{*fake.network};
  const cu::Daily request{
      .station = station<core::provider::Usgs>("USGS-01646500"),
      .series =
          cu::DailyByParameter{.parameter = *cu::ParameterCode::make("00060"),
                               .statistic = cu::StatisticId::mean()},
      .days = *core::DayRange::make(
          std::chrono::local_days{std::chrono::year{2026} / 9 / 1},
          std::chrono::local_days{std::chrono::year{2026} / 9 / 11})};
  const auto r = finish(provider.fetch(request));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  REQUIRE(std::holds_alternative<core::DailySeries>((*r)->value.data));
  CHECK(std::get<core::DailySeries>((*r)->value.data).size() == 10);
}

TEST_CASE("USGS: the latest data are kept under their span",
          "[providers][usgs][cassette][cache]") {
  // Asked again when its dates are others; the cassette has one answer.
  const core::Latest latest{.span =
                                core::WindowSpan::of<10, std::chrono::days>()};
  const auto asked_twice = [&latest](const char* name, core::Time now,
                                     const cu::Request& first,
                                     const cu::Request& second) {
    const auto cassette = Cassette::load(name);
    auto fake =
        fake_network(cassette.script(),
                     NetworkOptions{.clock_start = now, .update_interval = 1h});
    UsgsProvider provider{*fake.network};
    const auto once = finish(provider.fetch(first, {.latest = latest}));
    REQUIRE(once);
    REQUIRE(*once);
    const auto again = finish(provider.fetch(second, {.latest = latest}));
    check_used_up(cassette);
    REQUIRE(again);
    REQUIRE(*again);
    CHECK((*again)->value == (*once)->value);
    CHECK((*again)->cached_at.has_value());
  };
  SECTION("daily values") {
    const auto ending = [](std::chrono::day end) {
      const std::chrono::local_days last{std::chrono::year{2026} /
                                         std::chrono::September / end};
      return cu::Daily{
          .station = station<core::provider::Usgs>("USGS-01646500"),
          .series = cu::DailyByParameter{.parameter =
                                             *cu::ParameterCode::make("00060"),
                                         .statistic = cu::StatisticId::mean()},
          .days = *core::DayRange::make(last - std::chrono::days{10}, last)};
    };
    asked_twice("usgs_daily", at(2026y / 9 / 11, 6h),
                ending(std::chrono::day{11}), ending(std::chrono::day{12}));
  }
  SECTION("instantaneous values") {
    const auto from = [](core::Time begin) {
      return cu::Continuous{
          .station = station<core::provider::Usgs>("USGS-01646500"),
          .series =
              cu::ByParameter{.parameter = *cu::ParameterCode::make("00060")},
          .range = span(begin, begin + 2h)};
    };
    asked_twice("usgs_continuous", at(2026y / 10 / 1, 2h),
                from(at(2026y / 10 / 1)), from(at(2026y / 10 / 1, 3min)));
  }
}

TEST_CASE("USGS: a site of several sublocations is AmbiguousSeries",
          "[providers][usgs][cassette]") {
  const auto cassette = Cassette::load("usgs_sublocations");
  auto fake = fake_network(cassette.script());
  UsgsProvider provider{*fake.network};
  const cu::Continuous request{
      .station = station<core::provider::Usgs>("USGS-02431011"),
      .series = cu::ByParameter{.parameter = *cu::ParameterCode::make("00065")},
      .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 2h))};
  const auto r = finish(provider.fetch(request));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(not *r);
  CHECK(std::holds_alternative<mov::fetch::AmbiguousSeries>(r->error().error));
}

TEST_CASE("USGS: a site's series for the picker",
          "[providers][usgs][cassette]") {
  const auto cassette = Cassette::load("usgs_site_series");
  auto fake = fake_network(cassette.script());
  UsgsProvider provider{*fake.network};
  const auto r =
      finish(provider.series(station<core::provider::Usgs>("USGS-01646500")));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  CHECK(not(*r)->value.empty());
}

TEST_CASE("NDBC: an absent month falls back to the latest file and realtime2",
          "[providers][ndbc][cassette]") {
  const auto cassette = Cassette::load("ndbc_latest_month");
  // The plan depends on `now`: the day the cassette was recorded.
  auto fake =
      fake_network(cassette.script(),
                   NetworkOptions{.clock_start = at(2026y / 10 / 16, 6h)});
  NdbcProvider provider{*fake.network};
  // Last month's finalized file is not there yet (404): its latest file
  // stands in, clipped to the request; realtime2 has the rest.
  const core::ndbc::StdMet request{
      .station = station<core::provider::Ndbc>("41002"),
      .range = span(at(2026y / 9 / 30, 22h), at(2026y / 10 / 1, 2h))};
  const auto r = finish(provider.fetch(request));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  const auto& columns = (*r)->value.data.columns();
  REQUIRE(not columns.empty());
  const auto& first = columns.begin()->second;
  REQUIRE(not first.empty());
  CHECK(first.times().front() >= at(2026y / 9 / 30, 22h));
  CHECK(first.times().back() < at(2026y / 10 / 1, 2h));
  std::size_t fell_back = 0;
  for (const auto& w : (*r)->trail.warnings) {
    if (const auto* f = std::get_if<mov::fetch::FetchWarning>(&w)) {
      fell_back += std::holds_alternative<mov::fetch::FellBack>(*f) ? 1U : 0U;
    }
  }
  CHECK(fell_back == 1);
  for (const QString& url : fake.log->urls()) {
    CHECK(url.startsWith(QStringLiteral("https://www.ndbc.noaa.gov/data/")));
  }
}

TEST_CASE("NDBC: a finalized October is its letter spelling",
          "[providers][ndbc][cassette][regression][L16]") {
  const auto cassette = Cassette::load("ndbc_october_letter");
  // Recorded 2026-12-13: October finalized, its letter file served first,
  // so neither the decimal spelling nor the latest file is asked for. The
  // range ends over 45 days before the clock: no realtime2.
  auto fake =
      fake_network(cassette.script(),
                   NetworkOptions{.clock_start = at(2026y / 12 / 13, 3h)});
  NdbcProvider provider{*fake.network};
  const core::ndbc::StdMet request{
      .station = station<core::provider::Ndbc>("41002"),
      .range = span(at(2026y / 10 / 2), at(2026y / 10 / 3))};
  const auto r = finish(provider.fetch(request));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  const auto& columns = (*r)->value.data.columns();
  REQUIRE(not columns.empty());
  const auto& first = columns.begin()->second;
  REQUIRE(first.size() == 144);  // one day of 10-minute rows
  CHECK(first.times().front() == at(2026y / 10 / 2));
  CHECK(first.times().back() == at(2026y / 10 / 2, 23h + 50min));
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("NDBC: a past year's file is inflated by its gzip magic",
          "[providers][ndbc][cassette]") {
  const auto cassette = Cassette::load("ndbc_historical_gzip");
  auto fake =
      fake_network(cassette.script(),
                   NetworkOptions{.clock_start = at(2026y / 12 / 13, 3h)});
  NdbcProvider provider{*fake.network};
  // Served as application/x-gzip without Content-Encoding: the transport
  // hands the compressed bytes on, and the parse inflates them.
  const core::ndbc::StdMet request{
      .station = station<core::provider::Ndbc>("41002"),
      .range = span(at(1973y / 1 / 1), at(1974y / 1 / 1))};
  const auto r = finish(provider.fetch(request));
  check_used_up(cassette);
  REQUIRE(r);
  REQUIRE(*r);
  const auto& columns = (*r)->value.data.columns();
  REQUIRE(not columns.empty());
  const auto& first = columns.begin()->second;
  CHECK(first.size() == 461);  // every row of 1973 (io's provenance)
  // The file holds 1973-12-01 01:00 to 1973-12-31 21:00.
  CHECK(first.times().front() == at(1973y / 12 / 1, 1h));
  CHECK(first.times().back() == at(1973y / 12 / 31, 21h));
}

TEST_CASE("the update check reads GitHub's latest release",
          "[providers][update][cassette]") {
  const auto cassette = Cassette::load("update_latest_release");
  auto fake = fake_network(cassette.script());
  UpdateCheck check{*fake.network};
  const auto r = finish(check.fetch());
  check_used_up(cassette);
  REQUIRE(r);
  const UpdateOutcome outcome = classify_update(
      *r, core::VersionNumber{
              .major_version = 4, .minor_version = 0, .patch_version = 0});
  REQUIRE(std::holds_alternative<UpdateAvailable>(outcome));
  CHECK(std::get<UpdateAvailable>(outcome).release.tag == "v4.5.1");
  CHECK(std::holds_alternative<NoNewerRelease>(classify_update(
      *r, core::VersionNumber{
              .major_version = 5, .minor_version = 0, .patch_version = 0})));
}

TEST_CASE("an update is a release, or a pre-release for who runs one",
          "[providers][update]") {
  const auto version_of = [](std::string_view text) {
    return mov::test::must(core::parse_version(text));
  };
  const auto outcome_for = [&](std::string_view latest,
                               std::string_view current) {
    return classify_update(
        mov::fetch::Fetched<mov::fetch::github::Release>{
            .value = {.info = {.tag = "v" + std::string{latest},
                               .version = version_of(latest),
                               .url = "",
                               .notes = ""},
                      .etag = std::nullopt},
            .trail = {}},
        mov::test::must(core::parse_running_version(current)));
  };
  // Whatever GitHub calls the latest release.
  CHECK(std::holds_alternative<NoNewerRelease>(
      outcome_for("5.1.0-beta.1", "5.0.0")));
  CHECK(std::holds_alternative<UpdateAvailable>(
      outcome_for("5.1.0-beta.2", "5.1.0-beta.1")));
  CHECK(std::holds_alternative<UpdateAvailable>(
      outcome_for("5.1.0", "5.1.0-beta.1")));
  CHECK(std::holds_alternative<UpdateAvailable>(
      outcome_for("5.1.0", "5.1.0-dev")));
  CHECK(std::holds_alternative<NoNewerRelease>(
      outcome_for("5.1.0-rc.1", "5.1.0-dev")));
}

TEST_CASE("a 304 to the update check is NotModified, not a skipped check",
          "[providers][update]") {
  auto fake = fake_network([](const HttpRequest& r) {
    CHECK(r.if_none_match == mov::fetch::EntityTag::make("W/\"old\""));
    return FakeResponse{.what = FakeAnswer{.status = 304, .body = ""}};
  });
  UpdateCheck check{*fake.network};
  const auto r =
      finish(check.fetch({.etag = mov::fetch::EntityTag::make("W/\"old\"")}));
  REQUIRE(r);
  CHECK(std::holds_alternative<NotModified>(classify_update(
      *r, core::VersionNumber{
              .major_version = 4, .minor_version = 0, .patch_version = 0})));
  CHECK(fake.log->requests.size() == 1);  // single_attempt: not retried
}

TEST_CASE("no cassette holds an API key", "[providers][cassette][L11]") {
  const auto names = Cassette::all();
  REQUIRE(not names.empty());
  for (const std::string& name : names) {
    // Case-insensitive: a header's name has no one spelling.
    std::string text = Cassette::text(name);
    std::ranges::transform(text, text.begin(), [](char c) {
      return mov::core::ascii::to_lower(c);
    });
    CHECK(text.find("x-api-key") == std::string::npos);
    CHECK(text.find("api_key") == std::string::npos);
    CHECK(text.find("apikey") == std::string::npos);
    CHECK(text.find("api-key") == std::string::npos);
  }
}
