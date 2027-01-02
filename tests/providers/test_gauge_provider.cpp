// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The provider of a plain gauge network and its catalog, over recorded answers
// of Kartverket.

#include <QByteArray>
#include <QString>
#include <QUrlQuery>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "mov/core/datum.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/kartverket.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/error.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/io/wire/kartverket.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/gauge_provider.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/transport.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/gauge_request.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/manual_clocks.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace core = mov::core;
namespace io = mov::io;
namespace wk = mov::io::wire::kartverket;
using namespace mov::providers;
using namespace mov::test::providers;
using namespace std::chrono_literals;
using core::provider::Kartverket;
using mov::test::must;

QString asked(const HttpRequest& request, const char* name) {
  return QUrlQuery{request.url}.queryItemValue(QString::fromLatin1(name));
}

/// A recorded answer; one of Oslo as if it were of `gauge`.
FakeResponse recorded(const std::string& name, const QString& gauge = "OSL") {
  QByteArray body = QByteArray::fromStdString(
      mov::test::read_bytes(mov::test::fixture("io/kartverket/" + name)));
  body.replace("code=\"OSL\"", "code=\"" + gauge.toUtf8() + '"');
  return FakeResponse{
      .what = FakeAnswer{.body = std::move(body),
                         .content_type = "text/xml; charset=utf-8"}};
}

/// The service with its four gauges, each with Oslo's levels.
FakeResponse service(const HttpRequest& request) {
  const QString what = asked(request, "tide_request");
  if (what == "stationlevels") {
    return recorded("levels_OSL.xml", asked(request, "stationcode"));
  }
  return recorded(what == "stationlist" ? "stations.xml" : "both.xml");
}

core::gauge::Request<Kartverket> both_series(core::TimeRange range) {
  return mov::test::gauge_request<Kartverket>(
      "OSL", {wk::observed_key(), wk::predicted_key()}, range);
}

}  // namespace

TEST_CASE("a plain gauge's series come as one result of its station",
          "[providers][gauge]") {
  auto fake =
      fake_network(service, NetworkOptions{.clock_start = at(2027y / 1 / 5)});
  GaugeProvider<Kartverket> provider{*fake.network};
  const auto request =
      both_series(span(at(2027y / 1 / 2, 1h), at(2027y / 1 / 2, 9h)));
  const auto got = finish(provider.fetch(request));
  REQUIRE(got);
  REQUIRE(*got);
  CHECK((*got)->value.station == request.station());
  CHECK((*got)->value.data.size() == 2);
  REQUIRE(fake.log->requests.size() == 1);
  CHECK(asked(fake.log->requests.front(), "datatype") == "all");
  CHECK(fake.log->requests.front().url.host() == "vannstand.kartverket.no");
  CHECK_FALSE(fake.log->requests.front().form);
  // The range was over: the answer is kept.
  REQUIRE(finish(provider.fetch(request)));
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("the latest values of a plain gauge are kept until there are newer",
          "[providers][gauge]") {
  const core::Time start = at(2027y / 1 / 2, 9h);
  ManualClocks clocks{start};
  auto fake =
      fake_network(service, NetworkOptions{.clock_sources = clocks.sources()});
  GaugeProvider<Kartverket> provider{*fake.network};
  constexpr core::Latest latest{core::WindowSpan::of<8, std::chrono::hours>()};
  const auto fetch = [&](core::Time now) {
    auto r = finish(provider.fetch(
        both_series(must(core::range_at(latest, now))), {.latest = latest}));
    REQUIRE(r);
    REQUIRE(*r);
    return **std::move(r);
  };
  const core::Time newer = must(fetch(start).newer_from);
  CHECK(newer > start);
  CHECK(newer <= start + 1h);
  clocks.pass(1min);
  CHECK(fetch(start + 1min).newer_from == newer);
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("an answer that is given again says when there is newer",
          "[providers][gauge]") {
  // Asked for while the range's last values could still come, and given again
  // when they no longer can: what is shown may lack them all the same.
  const core::TimeRange range =
      span(at(2027y / 1 / 2, 1h), at(2027y / 1 / 2, 9h));
  const core::Time start = range.end() + 2h - 1min;
  ManualClocks clocks{start};
  auto fake =
      fake_network(service, NetworkOptions{.clock_sources = clocks.sources()});
  GaugeProvider<Kartverket> provider{*fake.network};
  const auto newer_from = [&] {
    const auto r = finish(provider.fetch(both_series(range)));
    REQUIRE(r);
    REQUIRE(*r);
    return (*r)->newer_from;
  };
  const core::Time newer = must(newer_from());
  clocks.pass(2min);
  CHECK(newer_from() == newer);
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("a plain gauge's catalog is built, kept and refreshed",
          "[providers][gauge][catalog]") {
  const mov::test::ScratchDir dir;
  bool is_list_lost = false;
  bool are_levels_lost = false;
  // Time passes: requests to the host are some time apart.
  const auto network_at = [&](core::Time start) {
    return fake_network(
        [&](const HttpRequest& request) {
          const bool is_list = asked(request, "tide_request") == "stationlist";
          return (is_list ? is_list_lost : are_levels_lost)
                     ? FakeResponse{.what = FakeAnswer{.status = 404}}
                     : service(request);
        },
        NetworkOptions{.clock_start = start});
  };
  auto fake = network_at(at(2027y / 1 / 5));
  const auto built = finish(CatalogBuilder{*fake.network}.fetch<Kartverket>());
  REQUIRE(built);
  REQUIRE(*built);
  const io::Catalog<Kartverket>& catalog = (*built)->value;
  CHECK(catalog.size() == 4);
  CHECK(fake.log->requests.size() == 5);
  REQUIRE(catalog.header().sources.size() == 1);
  CHECK(catalog.header().sources.front().url.view() ==
        "https://vannstand.kartverket.no/tideapi.php?"
        "tide_request=stationlist&type=perm");

  auto next_day = network_at(at(2027y / 1 / 6));
  CatalogStore store{*next_day.network, dir.path()};
  const auto refreshed = [&] {
    auto settled =
        finish(store
                   .refresh<Kartverket>(
                       std::make_shared<const io::Catalog<Kartverket>>(catalog))
                   .settled);
    REQUIRE(settled);
    return *std::move(settled);
  };
  SECTION("levels that are lost stay as they were") {
    are_levels_lost = true;
    const auto outcome = refreshed();
    REQUIRE(outcome.outcome);
    CHECK(std::ranges::equal(outcome.outcome->catalog->entries(),
                             catalog.entries()));
    REQUIRE(std::filesystem::exists(store.cache_path<Kartverket>()));
  }
  SECTION("a lost list is no catalog") {
    is_list_lost = true;
    CHECK_FALSE(refreshed().outcome);
  }
}
