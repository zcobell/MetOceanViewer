// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Network and its jobs over the FakeTransport
// (docs/providers-design.md §6.3-§6.5, §10.2): cancellation (cancelChain
// reaches the job, cancel on a continuation does not), out-of-order
// completions, the shared cool-down and the priorities of the origin gate,
// the cache, the key, the timeout, lenient fetches, the destruction order,
// and that nothing a fetch logs names a URL or the key (L11). Where the
// order of completions matters, exchanges hang and the test completes them
// (FakeTransport::complete): no timer races another. No test asserts how
// long anything took.

#include <QByteArray>
#include <QCoreApplication>
#include <QFuture>
#include <QString>
#include <QUrl>
#include <QUrlQuery>
#include <QtGlobal>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/ndbc.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/windows.hpp"
#include "mov/fetch/error.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/providers/api_key.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/manual_clocks.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace cc = mov::core::coops;
namespace cu = mov::core::usgs;
namespace core = mov::core;
using namespace mov::providers;
using namespace mov::test::providers;
using mov::test::must;
using Kind = FakeLog::Kind;

cc::Request one_minute(core::TimeRange range) {
  return {.station = station<core::provider::Coops>("8729840"),
          .range = range,
          .product = cc::WaterLevel{
              .kind = cc::ObservedLevel{.series = cc::Observed::one_minute},
              .datum = cc::Datum::msl}};
}

QString query(const HttpRequest& r, const QString& name) {
  return QUrlQuery{r.url}.queryItemValue(name, QUrl::FullyDecoded);
}

/// A datagetter body of three one-minute records from the request's
/// begin_date.
QByteArray coops_body(const HttpRequest& r) {
  const QString begin = query(r, QStringLiteral("begin_date"));
  // "yyyyMMdd HH:mm" to "yyyy-MM-dd HH:mm"
  const QString day = begin.left(4) + "-" + begin.mid(4, 2) + "-" +
                      begin.mid(6, 2) + begin.mid(8);
  QByteArray body = R"({"metadata":{"id":"8729840"},"data":[)";
  for (int i = 0; i < 3; ++i) {
    body += std::format(
                R"({}{{"t":"{}{}","v":"{}","s":"0","f":"0,0,0,0","q":"v"}})",
                i == 0 ? "" : ",", day.left(15).toStdString(), i, i)
                .c_str();
  }
  return body + "]}";
}

FakeResponse ok(QByteArray body) {
  return FakeResponse{.what = FakeAnswer{.body = std::move(body)}};
}

/// The first time each URL was started, in order.
std::vector<QString> started(const FakeLog& log) {
  std::vector<QString> out;
  for (const auto& e : log.events) {
    if (e.kind == Kind::started) {
      out.push_back(e.url);
    }
  }
  return out;
}

}  // namespace

TEST_CASE("cancelChain on a two-level continuation reaches the job",
          "[providers][network][cancel]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; });
  CoopsProvider provider{*fake.network};
  QFuture<Result<CoopsValue>> head = raw(
      provider.fetch(one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 2)))));
  auto tail = head.then([](Result<CoopsValue> r) { return r; })
                  .then([](Result<CoopsValue> r) { return r.has_value(); });
  REQUIRE(mov::test::drive_until(
      [&] { return fake.log->count(Kind::started) == 1; }, 30s));
  tail.cancelChain();
  CHECK(head.isCanceled());
  REQUIRE(mov::test::drive_until(
      [&] { return fake.log->count(Kind::aborted) == 1; }, 30s));
  CHECK(not finish(head).has_value());
  CHECK(fake.log->count(Kind::completed) == 0);
}

TEST_CASE("cancel on a continuation does not reach the job (§1.5)",
          "[providers][network][cancel]") {
  auto fake = fake_network([](const HttpRequest& r) {
    FakeResponse response = ok(coops_body(r));
    response.when = 100ms;
    return response;
  });
  CoopsProvider provider{*fake.network};
  QFuture<Result<CoopsValue>> head = raw(provider.fetch(
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)))));
  auto tail = head.then([](Result<CoopsValue> r) { return r.has_value(); });
  tail.cancel();
  const auto r = finish(head);
  REQUIRE(r);
  CHECK(r->has_value());
  CHECK(fake.log->count(Kind::aborted) == 0);
}

TEST_CASE("a fetch cancelled before its exchange is sent",
          "[providers][network][cancel]") {
  // NDBC takes one exchange at a time: the first fetch holds the origin,
  // the second waits in the gate and is cancelled there.
  auto fake = fake_network([](const HttpRequest& r) {
    return r.url.path().contains(QStringLiteral("41001"))
               ? FakeResponse{.what = FakeAnswer{.status = 404, .body = ""},
                              .when = Hang{}}
               : FakeResponse{.what = FakeAnswer{.status = 404, .body = ""}};
  });
  NdbcProvider provider{*fake.network};
  const auto request = [](std::string_view id) {
    return core::ndbc::StdMet{
        .station = station<core::provider::Ndbc>(id),
        .range = span(at(2020y / 1 / 1), at(2020y / 2 / 1))};
  };
  auto holder = raw(provider.fetch(request("41001")));
  auto waiting = raw(provider.fetch(request("41002")));
  CHECK(fake.log->requests.size() == 1);
  waiting.cancelChain();
  CHECK(mov::test::drive(waiting, 30s) ==
        std::unexpected{mov::test::DriveError::canceled});
  // The holder's later files (fallbacks) answer at once; only the first
  // hangs until now.
  REQUIRE(fake.transport->complete(
      QStringLiteral("41001"),
      FakeResponse{.what = FakeAnswer{.status = 404, .body = ""}}));
  REQUIRE(finish(holder));
  REQUIRE(fake.log->requests.size() == 1);
  CHECK(fake.log->count(Kind::aborted) == 0);
}

TEST_CASE("a fetch cancelled while its exchange is in flight",
          "[providers][network][cancel]") {
  auto fake = fake_network([](const HttpRequest& r) {
    FakeResponse response = ok(coops_body(r));
    response.when = 100ms;
    return response;
  });
  CoopsProvider provider{*fake.network};
  QFuture<Result<CoopsValue>> f = raw(provider.fetch(
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)))));
  f.cancelChain();
  CHECK(finish(f) == std::unexpected{mov::test::DriveError::canceled});
  CHECK(fake.log->count(Kind::completed) == 0);
  CHECK(fake.log->count(Kind::aborted) == 1);
  CHECK(fake.log->live == 0);
}

TEST_CASE("cancelling a finished fetch changes nothing",
          "[providers][network][cancel]") {
  auto fake =
      fake_network([](const HttpRequest& r) { return ok(coops_body(r)); });
  CoopsProvider provider{*fake.network};
  QFuture<Result<CoopsValue>> f = raw(provider.fetch(
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)))));
  const auto r = finish(f);
  REQUIRE(r);
  f.cancelChain();
  CHECK(f.isFinished());
  CHECK(f.resultCount() == 1);
}

TEST_CASE("a destroyed Network cancels its jobs before its transport goes",
          "[providers][network][cancel]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; });
  CoopsProvider provider{*fake.network};
  const QFuture<Result<CoopsValue>> f = raw(
      provider.fetch(one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 2)))));
  REQUIRE(mov::test::drive_until(
      [&] { return fake.log->count(Kind::started) == 1; }, 30s));
  fake.network.reset();
  REQUIRE(fake.log->events.size() >= 2);
  CHECK(fake.log->events.back().kind == Kind::destroyed);
  CHECK(fake.log->events[fake.log->events.size() - 2].kind == Kind::aborted);
  CHECK(f.isCanceled());
  CHECK(finish(f) == std::unexpected{mov::test::DriveError::canceled});
}

TEST_CASE("completions out of order give the result in plan order",
          "[providers][network]") {
  // Three four-day windows; the test answers the second, then the first,
  // then the third.
  std::map<QString, QByteArray> bodies;
  auto fake = fake_network([&bodies](const HttpRequest& r) {
    bodies.emplace(query(r, QStringLiteral("begin_date")).left(8),
                   coops_body(r));
    return FakeResponse{.when = Hang{}};
  });
  const auto answer = [&](const QString& begin) {
    REQUIRE(
        mov::test::drive_until([&] { return bodies.contains(begin); }, 30s));
    REQUIRE(fake.transport->complete(QStringLiteral("begin_date=") + begin,
                                     ok(bodies.at(begin))));
  };
  CoopsProvider provider{*fake.network};
  auto f = raw(provider.fetch(
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 10)))));
  answer(QStringLiteral("20261005"));
  answer(QStringLiteral("20261001"));
  answer(QStringLiteral("20261009"));
  const auto r = finish(f);
  REQUIRE(r);
  REQUIRE(*r);
  const auto& series = std::get<core::TimeSeries>((*r)->value.data);
  REQUIRE(series.size() == 9);
  CHECK(series.times().front() == at(2026y / 10 / 1));
  CHECK(series.times().back() == at(2026y / 10 / 9, 2min));
  // The second window answered first.
  const auto first_done = std::ranges::find(fake.log->events, Kind::completed,
                                            &FakeLog::Entry::kind);
  REQUIRE(first_done != fake.log->events.end());
  CHECK(first_done->url.contains(QStringLiteral("20261005")));
}

TEST_CASE("a lenient fetch keeps the windows that parsed (--partial)",
          "[providers][network]") {
  auto fake = fake_network([](const HttpRequest& r) {
    const QString begin = query(r, QStringLiteral("begin_date"));
    return begin.startsWith(QStringLiteral("20261005")) ? ok("{\"data\": [")
                                                        : ok(coops_body(r));
  });
  CoopsProvider provider{*fake.network};
  const auto r = finish(
      provider.fetch(one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 6))),
                     FetchOptions{.priority = mov::fetch::Priority::interactive,
                                  .strictness = mov::fetch::Strictness::lenient,
                                  .timeout = std::nullopt,
                                  .retry = std::nullopt}));
  REQUIRE(r);
  REQUIRE(*r);
  CHECK(std::get<core::TimeSeries>((*r)->value.data).size() == 3);
  std::size_t failed = 0;
  for (const auto& w : (*r)->trail.warnings) {
    if (const auto* f = std::get_if<mov::fetch::FetchWarning>(&w)) {
      failed += std::holds_alternative<mov::fetch::UnitFailed>(*f) ? 1U : 0U;
    }
  }
  CHECK(failed == 1);
}

TEST_CASE("a timeout ends a hung fetch", "[providers][network]") {
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; });
  CoopsProvider provider{*fake.network};
  const auto r = finish(
      provider.fetch(one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 2))),
                     FetchOptions{.priority = mov::fetch::Priority::interactive,
                                  .strictness = mov::fetch::Strictness::strict,
                                  .timeout = std::chrono::milliseconds{150},
                                  .retry = std::nullopt}));
  REQUIRE(r);
  REQUIRE(not *r);
  CHECK(std::holds_alternative<mov::fetch::DeadlineExceeded>(r->error().error));
  CHECK(fake.log->count(Kind::aborted) == 1);
}

TEST_CASE("a cached result is a copy of its own, its trail the data's",
          "[providers][network][cache]") {
  auto fake =
      fake_network([](const HttpRequest& r) { return ok(coops_body(r)); });
  CoopsProvider provider{*fake.network};
  const auto request =
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)));
  const auto first = finish(provider.fetch(request));
  REQUIRE(first);
  REQUIRE(*first);
  const QFuture<Result<CoopsValue>> again = raw(provider.fetch(request));
  QFuture<Result<CoopsValue>> third = raw(provider.fetch(request));
  third.cancelChain();  // one consumer's cancel leaves the other's result
  const auto second = finish(again);
  REQUIRE(second);
  REQUIRE(*second);
  CHECK((*second)->value == (*first)->value);
  // Of a range that is over, nothing newer will come.
  CHECK((*first)->newer_from == std::nullopt);
  CHECK((*second)->newer_from == std::nullopt);
  // A hit sent nothing: no stats.
  CHECK((*second)->trail.stats == mov::fetch::Stats{});
  CHECK((*first)->trail.stats.exchanges == 1);
  CHECK(fake.log->requests.size() == 1);
}

TEST_CASE("a cached result says when it came from the network",
          "[providers][network][cache]") {
  const core::Time start = at(2026y / 11 / 1);
  auto fake =
      fake_network([](const HttpRequest& r) { return ok(coops_body(r)); },
                   NetworkOptions{.clock_start = start});
  CoopsProvider provider{*fake.network};
  const auto request =
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)));
  const auto cached_at = [&] {
    const auto r = finish(provider.fetch(request));
    REQUIRE(r);
    REQUIRE(*r);
    return (*r)->cached_at;
  };
  CHECK(cached_at() == std::nullopt);  // it has just come
  const core::Time hit = must(cached_at());
  CHECK(hit >= start);
  CHECK(cached_at() == hit);  // a hit makes it no younger
}

TEST_CASE("a fetch that renews a cached result sends, and replaces it",
          "[providers][network][cache]") {
  bool broken = false;
  ManualClocks clocks{at(2026y / 11 / 1)};
  auto fake = fake_network(
      [&broken](const HttpRequest& r) {
        return broken ? FakeResponse{.what = FakeAnswer{.status = 404}}
                      : ok(coops_body(r));
      },
      NetworkOptions{.clock_sources = clocks.sources()});
  CoopsProvider provider{*fake.network};
  const auto request =
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)));
  const auto fetch = [&](CacheUse use) {
    auto r = finish(provider.fetch(request, {.cache = use}));
    REQUIRE(r);
    return *std::move(r);
  };
  REQUIRE(fetch(CacheUse::read));
  const auto before = fetch(CacheUse::read);
  REQUIRE(before);
  REQUIRE(before->cached_at);
  REQUIRE(fake.log->requests.size() == 1);
  clocks.pass(1s);

  SECTION("in vain: the older one stays") {
    broken = true;
    CHECK_FALSE(fetch(CacheUse::renew));
    const std::size_t sent = fake.log->requests.size();
    CHECK(sent > 1);
    CHECK(fetch(CacheUse::read) == before);
    CHECK(fake.log->requests.size() == sent);
  }
  SECTION("the newer one is kept") {
    const auto renewed = fetch(CacheUse::renew);
    REQUIRE(renewed);
    CHECK(renewed->cached_at == std::nullopt);
    CHECK(fake.log->requests.size() == 2);
    const auto after = fetch(CacheUse::read);
    REQUIRE(after);
    CHECK(after->cached_at > before->cached_at);
    CHECK(fake.log->requests.size() == 2);
  }
}

TEST_CASE("a lenient result that lost a unit is not cached",
          "[providers][network][cache]") {
  auto fake = fake_network([](const HttpRequest& r) {
    const QString begin = query(r, QStringLiteral("begin_date"));
    return begin.startsWith(QStringLiteral("20261005")) ? ok("{\"data\": [")
                                                        : ok(coops_body(r));
  });
  CoopsProvider provider{*fake.network};
  const auto request = one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 6)));
  const FetchOptions lenient{.strictness = mov::fetch::Strictness::lenient};
  REQUIRE(finish(provider.fetch(request, lenient)));
  const auto sent = fake.log->requests.size();
  REQUIRE(finish(provider.fetch(request, lenient)));
  CHECK(fake.log->requests.size() == 2 * sent);
}

TEST_CASE("cancelling a fetch never starts its queued exchanges",
          "[providers][network][cancel]") {
  // Five windows, two in flight (CO-OPS takes two at once), three
  // queued. The Abort withdraws the queued ones before it frees the
  // in-flight places, so the gate admits none of them.
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; });
  CoopsProvider provider{*fake.network};
  QFuture<Result<CoopsValue>> f = raw(provider.fetch(
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 21)))));
  REQUIRE(mov::test::drive_until(
      [&] { return fake.log->count(Kind::started) == 2; }, 30s));
  f.cancelChain();
  CHECK(finish(f) == std::unexpected{mov::test::DriveError::canceled});
  CHECK(fake.log->count(Kind::started) == 2);
  CHECK(fake.log->count(Kind::aborted) == 2);
  CHECK(fake.log->live == 0);
}

TEST_CASE("a range that ends near now is not cached",
          "[providers][network][cache]") {
  auto fake =
      fake_network([](const HttpRequest& r) { return ok(coops_body(r)); });
  CoopsProvider provider{*fake.network};
  const auto now = std::chrono::floor<std::chrono::minutes>(
      std::chrono::system_clock::now());
  const auto request = one_minute(
      span(core::Time{now - std::chrono::minutes{30}}, core::Time{now}));
  REQUIRE(finish(provider.fetch(request)));
  REQUIRE(finish(provider.fetch(request)));
  CHECK(fake.log->requests.size() == 2);
}

namespace {

/// The latest hour before now, as the app asks for it: the instants of its
/// request are those of the minute it is made in.
template <class Provider>
auto latest_hour(Provider& provider, core::Time now, FetchOptions options,
                 auto with_range) {
  constexpr core::Latest latest{core::WindowSpan::of<1, std::chrono::hours>()};
  options.latest = latest;
  auto r = finish(
      provider.fetch(with_range(must(core::range_at(latest, now))), options));
  REQUIRE(r);
  REQUIRE(*r);
  return **std::move(r);
}

}  // namespace

TEST_CASE("the latest hour is asked for once per update of the service",
          "[providers][network][cache]") {
  ManualClocks clocks{at(2026y / 11 / 1, 6h)};
  auto fake =
      fake_network([](const HttpRequest& r) { return ok(coops_body(r)); },
                   NetworkOptions{.clock_sources = clocks.sources(),
                                  .update_interval = 15min});
  CoopsProvider provider{*fake.network};
  const auto sent = [&] { return fake.log->requests.size(); };
  core::Time now = at(2026y / 11 / 1, 6h);
  const auto pass = [&](std::chrono::minutes time) {
    clocks.pass(time);
    now += time;
  };
  const auto fetch = [&](CacheUse use = CacheUse::read) {
    return latest_hour(provider, now, {.cache = use}, one_minute);
  };
  const auto first = fetch();
  CHECK(sent() == 1);
  CHECK(first.newer_from == at(2026y / 11 / 1, 6h + 15min));

  SECTION("minutes later, by a read and by a renewal") {
    pass(3min);
    const auto second = fetch();
    CHECK(sent() == 1);
    CHECK(second.cached_at == at(2026y / 11 / 1, 6h));
    CHECK(second.newer_from == first.newer_from);
    CHECK(second.value == first.value);
    CHECK(fetch(CacheUse::renew).cached_at == second.cached_at);
    CHECK(sent() == 1);
  }
  SECTION("after the update") {
    pass(15min);
    CHECK(fetch().cached_at == std::nullopt);
    CHECK(sent() == 2);
    // The new answer took the old one's place.
    pass(14min);
    CHECK(fetch().cached_at == at(2026y / 11 / 1, 6h + 15min));
    CHECK(sent() == 2);
  }
  // Between two requests the host's spacing passes: the clock is the test's.
  SECTION("another span, product or station is another question") {
    pass(3min);
    FetchOptions two_hours{
        .latest = core::Latest{core::WindowSpan::of<2, std::chrono::hours>()}};
    const auto range = must(core::range_at(*two_hours.latest, now));
    REQUIRE(finish(provider.fetch(one_minute(range), two_hours)));
    CHECK(sent() == 2);
    pass(1min);
    static_cast<void>(latest_hour(provider, now, {}, [](core::TimeRange r) {
      auto request = one_minute(r);
      request.station = station<core::provider::Coops>("8729210");
      return request;
    }));
    CHECK(sent() == 3);
    pass(1min);
    static_cast<void>(latest_hour(provider, now, {}, [](core::TimeRange r) {
      auto request = one_minute(r);
      request.product = cc::AirGap{};
      return request;
    }));
    CHECK(sent() == 4);
  }
  SECTION("the same instants as a range of their own are another question") {
    clocks.pass(1s);
    REQUIRE(finish(provider.fetch(one_minute(span(now - 1h, now)))));
    CHECK(sent() == 2);
  }
}

TEST_CASE("without an update interval the latest hour is always asked for",
          "[providers][network][cache]") {
  ManualClocks clocks{at(2026y / 11 / 1, 6h)};
  auto fake =
      fake_network([](const HttpRequest& r) { return ok(coops_body(r)); },
                   NetworkOptions{.clock_sources = clocks.sources()});
  CoopsProvider provider{*fake.network};
  for (int i = 0; i < 2; ++i) {
    static_cast<void>(
        latest_hour(provider, at(2026y / 11 / 1, 6h), {}, one_minute));
    clocks.pass(1s);  // the host's spacing
  }
  CHECK(fake.log->requests.size() == 2);
}

TEST_CASE("a kept result is as old as its request, not as its last byte",
          "[providers][network][cache]") {
  ManualClocks clocks{at(2026y / 11 / 1)};
  auto fake = fake_network(
      [](const HttpRequest&) { return FakeResponse{.when = Hang{}}; },
      NetworkOptions{.clock_sources = clocks.sources()});
  CoopsProvider provider{*fake.network};
  const auto request =
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min)));
  auto slow = raw(provider.fetch(request));
  REQUIRE(mov::test::drive_until([&] { return fake.transport->hanging() == 1; },
                                 30s));
  clocks.pass(10min);
  REQUIRE(fake.transport->complete(QStringLiteral("datagetter"),
                                   ok(coops_body(fake.log->requests.front()))));
  REQUIRE(finish(slow));
  const auto hit = finish(provider.fetch(request));
  REQUIRE(hit);
  REQUIRE(*hit);
  CHECK((*hit)->cached_at == at(2026y / 11 / 1));
}

TEST_CASE("after the computer slept a range that was new is over",
          "[providers][network][cache][clock]") {
  // The steady clock stood still meanwhile, as Linux's does.
  ManualClocks clocks{at(2026y / 11 / 1, 6h)};
  auto fake =
      fake_network([](const HttpRequest& r) { return ok(coops_body(r)); },
                   NetworkOptions{.clock_sources = clocks.sources()});
  CoopsProvider provider{*fake.network};
  const auto request =
      one_minute(span(at(2026y / 11 / 1, 5h), at(2026y / 11 / 1, 6h)));
  clocks.suspend(8h);
  REQUIRE(finish(provider.fetch(request)));
  const auto hit = finish(provider.fetch(request));
  REQUIRE(hit);
  REQUIRE(*hit);
  CHECK((*hit)->cached_at == at(2026y / 11 / 1, 14h));
}

TEST_CASE("the API key goes to USGS only, never into a URL",
          "[providers][network][key]") {
  auto fake = fake_network([](const HttpRequest& r) {
    if (r.origin == mov::fetch::Origin::usgs) {
      return FakeResponse{.what = FakeAnswer{.status = 404, .body = "{}"}};
    }
    return ok(coops_body(r));
  });
  fake.network->set_usgs_key(*ApiKey::make("k3y-for-tests"));
  CoopsProvider coops{*fake.network};
  UsgsProvider usgs{*fake.network};
  REQUIRE(finish(coops.fetch(
      one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min))))));
  REQUIRE(finish(usgs.series(station<core::provider::Usgs>("USGS-01646500"))));
  REQUIRE(fake.log->requests.size() == 2);
  for (const HttpRequest& r : fake.log->requests) {
    const bool usgs_origin = r.origin == mov::fetch::Origin::usgs;
    CHECK(r.api_key.has_value() == usgs_origin);
    CHECK(not r.url.toString().contains(QStringLiteral("k3y")));
    CHECK(not r.url.toString().contains(QStringLiteral("api_key")));
    CHECK(r.user_agent.startsWith("MetOceanViewer/"));
  }
  fake.network->set_usgs_key(std::nullopt);
  REQUIRE(finish(usgs.series(station<core::provider::Usgs>("USGS-01646501"))));
  CHECK(not fake.log->requests.back().api_key.has_value());
}

TEST_CASE("a 429 cools the origin down for every job",
          "[providers][network][gate]") {
  // NDBC takes one exchange at a time. Job A's first answer is 429 with
  // Retry-After 1; job B, queued behind it, starts only after the pause.
  int calls = 0;
  std::vector<std::chrono::steady_clock::time_point> sent;
  auto fake = fake_network([&](const HttpRequest&) {
    sent.push_back(std::chrono::steady_clock::now());
    if (++calls == 1) {
      return FakeResponse{
          .what = FakeAnswer{.status = 429, .body = "", .retry_after = "1"}};
    }
    return FakeResponse{.what = FakeAnswer{.status = 404, .body = ""}};
  });
  NdbcProvider provider{*fake.network};
  const core::ndbc::StdMet a{
      .station = station<core::provider::Ndbc>("41002"),
      .range = span(at(2020y / 1 / 1), at(2020y / 2 / 1))};
  const core::ndbc::StdMet b{
      .station = station<core::provider::Ndbc>("42040"),
      .range = span(at(2020y / 1 / 1), at(2020y / 2 / 1))};
  auto fa = raw(provider.fetch(a));
  auto fb = raw(provider.fetch(b));
  REQUIRE(mov::test::drive(fa, 60s));
  REQUIRE(finish(fb));
  REQUIRE(sent.size() == 3);
  // A lower bound only, never how long it took: the gate holds the origin
  // for the 1 s pause, which its millisecond clock rounds (the 429 is seen
  // after the first send), so the next send comes no sooner than ~0.9 s.
  CHECK(sent[1] - sent[0] >= std::chrono::milliseconds{900});
}

TEST_CASE("the most urgent of the queued work goes first",
          "[providers][network][gate]") {
  // The blocker's first file hangs until the others are queued, the least
  // urgent first.
  auto fake = fake_network([](const HttpRequest& r) {
    const bool blocker = r.url.path().contains(QStringLiteral("41001"));
    return FakeResponse{
        .what = FakeAnswer{.status = 404, .body = ""},
        .when = blocker ? std::variant<std::chrono::milliseconds, Hang>{Hang{}}
                        : std::chrono::milliseconds{0}};
  });
  NdbcProvider provider{*fake.network};
  const auto fetched = [&](std::string_view id, mov::fetch::Priority priority) {
    return raw(provider.fetch(
        core::ndbc::StdMet{.station = station<core::provider::Ndbc>(id),
                           .range = span(at(2020y / 1 / 1), at(2020y / 2 / 1))},
        FetchOptions{.priority = priority}));
  };
  using enum mov::fetch::Priority;
  auto blocker = fetched("41001", interactive);
  auto last = fetched("41002", background);
  auto compared = fetched("41004", secondary);
  auto selected = fetched("41003", interactive);
  // The blocker's later files would hang too: answer each as it comes.
  REQUIRE(mov::test::drive_until(
      [&] {
        // false once nothing waits: the blocker's files come one at a time.
        std::ignore = fake.transport->complete(
            QStringLiteral("41001"),
            FakeResponse{.what = FakeAnswer{.status = 404, .body = ""}});
        return blocker.isFinished();
      },
      60s));
  REQUIRE(mov::test::drive(blocker, 60s));
  REQUIRE(mov::test::drive(last, 60s));
  REQUIRE(mov::test::drive(compared, 60s));
  REQUIRE(finish(selected));
  const auto order = started(*fake.log);
  REQUIRE(order.size() == 4);
  CHECK(order[1].contains(QStringLiteral("41003")));
  CHECK(order[2].contains(QStringLiteral("41004")));
  CHECK(order[3].contains(QStringLiteral("41002")));
}

namespace {

std::mutex captured_mutex;
std::vector<std::string> captured;

void capture(QtMsgType /*type*/, const QMessageLogContext& /*context*/,
             const QString& message) {
  const std::lock_guard lock{captured_mutex};
  captured.push_back(message.toStdString());
}

}  // namespace

TEST_CASE("nothing a fetch logs names a URL or the key (L11)",
          "[providers][network][L11][regression]") {
  {
    const std::lock_guard lock{captured_mutex};
    captured.clear();
  }
  const QtMessageHandler previous = qInstallMessageHandler(capture);
  {
    auto fake = fake_network([](const HttpRequest& r) {
      if (r.origin == mov::fetch::Origin::usgs) {
        return FakeResponse{.what = FakeAnswer{.status = 500, .body = "down"}};
      }
      return ok(coops_body(r));
    });
    fake.network->set_usgs_key(*ApiKey::make("k3y-for-tests"));
    CoopsProvider coops{*fake.network};
    UsgsProvider usgs{*fake.network};
    CHECK(finish(coops.fetch(
        one_minute(span(at(2026y / 10 / 1), at(2026y / 10 / 1, 10min))))));
    CHECK(finish(usgs.series(
                     station<core::provider::Usgs>("USGS-01646500"),
                     FetchOptions{
                         .retry = mov::fetch::RetryPolicy::single_attempt()}))
              .has_value());
  }
  qInstallMessageHandler(previous);
  const std::lock_guard lock{captured_mutex};
  for (const std::string& m : captured) {
    CHECK(m.find("http") == std::string::npos);
    CHECK(m.find("k3y") == std::string::npos);
  }
}
