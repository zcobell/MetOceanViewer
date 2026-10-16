// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// QnamTransport against a local HTTP server on loopback
// (docs/providers-design.md §6.2, §10.3): the inactivity timeout, the
// throughput floor, the body cap (raw and compressed), aborts the server
// sees, Retry-After, redirects refused off the origin (the key never
// follows), headers, and B23: no reply and no job outlives a fetch.

#include <QByteArray>
#include <QNetworkReply>
#include <QObject>
#include <QUrl>
#include <QtGlobal>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "local_http_server.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/version.hpp"
#include "mov/fetch/limits.hpp"
#include "mov/fetch/machine.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "provider_test_support.hpp"

namespace {

namespace core = mov::core;
namespace fetch = mov::fetch;
using namespace mov::providers;
using namespace mov::providers::test;
using mov::fetch::TransportErrc;

HttpRequest get(const QUrl& url, fetch::Origin origin = fetch::Origin::usgs) {
  return HttpRequest{.url = url,
                     .origin = origin,
                     .user_agent = "MetOceanViewer/test",
                     .api_key = std::nullopt,
                     .if_none_match = std::nullopt};
}

/// One exchange to its completion.
Completion exchange(QnamTransport& transport, HttpRequest request) {
  QObject receiver;
  std::optional<Completion> got;
  const Exchange ex =
      transport.start(std::move(request), &receiver,
                      [&got](Completion c) { got = std::move(c); });
  REQUIRE(mov::test::drive_until([&] { return got.has_value(); }, 60s));
  return std::move(got).value_or(
      Completion{.outcome = fetch::TransportErrc::other});
}

std::optional<TransportErrc> failure(const Completion& c) {
  const auto* e = std::get_if<TransportErrc>(&c.outcome);
  return e != nullptr ? std::optional{*e} : std::nullopt;
}

const fetch::Response* response(const Completion& c) {
  return std::get_if<fetch::Response>(&c.outcome);
}

}  // namespace

TEST_CASE("a response carries its status, body and headers",
          "[providers][qnam]") {
  const LocalHttpServer server{[](const ReceivedRequest&) {
    return ServerReply{.status = 200,
                       .headers = {{"Content-Type", "application/json"},
                                   {"ETag", "W/\"abc\""},
                                   {"X-RateLimit-Remaining", "998"}},
                       .body = "{\"ok\":true}"};
  }};
  QnamTransport transport;
  HttpRequest request = get(server.url("/items?f=json"));
  request.api_key = "k3y";
  request.if_none_match = "W/\"old\"";
  const Completion c = exchange(transport, std::move(request));
  const auto* r = response(c);
  REQUIRE(r != nullptr);
  CHECK(r->status == 200);
  CHECK(r->rate_remaining == 998);
  CHECK(r->bytes == 11);
  CHECK(c.body == "{\"ok\":true}");
  CHECK(c.content_type == "application/json");
  CHECK(c.etag == "W/\"abc\"");
  REQUIRE(server.requests().size() == 1);
  const ReceivedRequest& seen = server.requests().front();
  CHECK(seen.headers.at("user-agent") == "MetOceanViewer/test");
  CHECK(seen.headers.at("x-api-key") == "k3y");
  CHECK(seen.headers.at("if-none-match") == "W/\"old\"");
  CHECK(not seen.target.contains("k3y"));
  CHECK(transport.live_replies() <= 1);
}

TEST_CASE("an HTTP error status is a response for the machine to judge",
          "[providers][qnam]") {
  const LocalHttpServer server{[](const ReceivedRequest&) {
    return ServerReply{.status = 404, .body = "nope"};
  }};
  QnamTransport transport;
  const Completion c = exchange(transport, get(server.url("/x")));
  REQUIRE(response(c) != nullptr);
  CHECK(response(c)->status == 404);
}

TEST_CASE("Retry-After in seconds and as a date against the server's Date",
          "[providers][qnam]") {
  SECTION("delta seconds") {
    const LocalHttpServer server{[](const ReceivedRequest&) {
      return ServerReply{.status = 429, .headers = {{"Retry-After", "7"}}};
    }};
    QnamTransport transport;
    const Completion c = exchange(transport, get(server.url("/x")));
    REQUIRE(response(c) != nullptr);
    CHECK(response(c)->status == 429);
    CHECK(response(c)->retry_after == std::chrono::seconds{7});
  }
  SECTION("an HTTP-date, read against a skewed Date header") {
    const LocalHttpServer server{[](const ReceivedRequest&) {
      return ServerReply{
          .status = 503,
          .headers = {{"Date", "Wed, 21 Oct 2015 07:28:00 GMT"},
                      {"Retry-After", "Wed, 21 Oct 2015 07:28:30 GMT"}}};
    }};
    QnamTransport transport;
    const Completion c = exchange(transport, get(server.url("/x")));
    REQUIRE(response(c) != nullptr);
    CHECK(response(c)->retry_after == std::chrono::seconds{30});
  }
}

TEST_CASE("silence after the headers is an inactivity timeout",
          "[providers][qnam][limits]") {
  const LocalHttpServer server{[](const ReceivedRequest&) {
    return ServerReply{.body = "0123456789", .hang_after_headers = true};
  }};
  QnamTransport transport{
      fetch::ExchangeLimits{.inactivity = std::chrono::seconds{1}}};
  const Completion c = exchange(transport, get(server.url("/hang")));
  CHECK(failure(c) == TransportErrc::inactivity_timeout);
}

TEST_CASE("a drip under the throughput floor is too slow",
          "[providers][qnam][limits]") {
  const LocalHttpServer server{[](const ReceivedRequest&) {
    return ServerReply{
        .chunks = std::vector<QByteArray>(12, QByteArray(64, 'x')),
        .chunk_delay = std::chrono::milliseconds{200}};
  }};
  QnamTransport transport{
      fetch::ExchangeLimits{.inactivity = std::chrono::seconds{30},
                            .min_bytes_per_window = 64 * 1024,
                            .throughput_window = std::chrono::seconds{1}}};
  const Completion c = exchange(transport, get(server.url("/drip")));
  CHECK(failure(c) == TransportErrc::too_slow);
}

TEST_CASE("the body cap: raw bytes and a compressed bomb",
          "[providers][qnam][limits]") {
  const fetch::ExchangeLimits limits{.max_body_bytes = std::uint64_t{1} << 20};
  SECTION("a raw body past the cap") {
    const LocalHttpServer server{[](const ReceivedRequest&) {
      return ServerReply{.body = QByteArray(2 << 20, 'a')};
    }};
    QnamTransport transport{limits};
    const Completion c = exchange(transport, get(server.url("/big")));
    CHECK(failure(c) == TransportErrc::body_too_large);
  }
  SECTION("Content-Encoding deflate past the decompression threshold") {
    // HTTP's deflate is the zlib format: qCompress's output after its
    // 4-byte length prefix.
    const QByteArray bomb = qCompress(QByteArray(8 << 20, '\0'), 9).mid(4);
    const LocalHttpServer server{[bomb](const ReceivedRequest&) {
      return ServerReply{.headers = {{"Content-Encoding", "deflate"}},
                         .body = bomb};
    }};
    QnamTransport transport{limits};
    const Completion c = exchange(transport, get(server.url("/bomb")));
    CHECK(failure(c) == TransportErrc::body_too_large);
  }
}

TEST_CASE("an aborted exchange closes its connection and never completes",
          "[providers][qnam]") {
  const LocalHttpServer server{[](const ReceivedRequest&) {
    return ServerReply{.body = "0123456789", .hang_after_headers = true};
  }};
  QnamTransport transport;
  QObject receiver;
  bool completed = false;
  std::optional<Exchange> ex{
      transport.start(get(server.url("/hang")), &receiver,
                      [&completed](const Completion&) { completed = true; })};
  REQUIRE(mov::test::drive_until([&] { return server.requests().size() == 1; },
                                 30s));
  ex.reset();
  REQUIRE(mov::test::drive_until([&] { return server.dropped() == 1; }, 30s));
  CHECK(not completed);
  CHECK(mov::test::drive_until([&] { return transport.live_replies() == 0; },
                               30s));
}

TEST_CASE("a refused connection is a transport failure", "[providers][qnam]") {
  quint16 port = 0;
  {
    const LocalHttpServer closed{
        [](const ReceivedRequest&) { return ServerReply{}; }};
    port = closed.port();
  }
  QnamTransport transport;
  const Completion c = exchange(
      transport, get(QUrl{QStringLiteral("http://127.0.0.1:%1/x").arg(port)}));
  CHECK(failure(c) == TransportErrc::connection_refused);
}

TEST_CASE("redirects: the same origin, at most three; nowhere else",
          "[providers][qnam][redirect]") {
  const LocalHttpServer elsewhere{
      [](const ReceivedRequest&) { return ServerReply{.body = "stolen"}; }};
  const QByteArray elsewhere_url = elsewhere.url("/take").toEncoded();
  const LocalHttpServer server{[&](const ReceivedRequest& r) {
    const QByteArray path = r.target;
    if (path == "/final") {
      return ServerReply{.body = "ok"};
    }
    if (path.startsWith("/hop")) {
      // /hopN redirects to /hop(N-1); /hop0 to /final.
      const int n = path.mid(4).toInt();
      return ServerReply{
          .status = 302,
          .headers = {{"Location", n == 0
                                       ? QByteArray{"/final"}
                                       : "/hop" + QByteArray::number(n - 1)}}};
    }
    if (path == "/away") {
      return ServerReply{.status = 302,
                         .headers = {{"Location", elsewhere_url}}};
    }
    // /tls: the same host and port over https.
    return ServerReply{
        .status = 302,
        .headers = {{"Location",
                     "https://127.0.0.1:" + QByteArray::number(server.port()) +
                         "/final"}}};
  }};
  QnamTransport transport;

  SECTION("three same-origin redirects are followed") {
    const Completion c = exchange(transport, get(server.url("/hop2")));
    REQUIRE(response(c) != nullptr);
    CHECK(c.body == "ok");
  }
  SECTION("a fourth is refused") {
    const Completion c = exchange(transport, get(server.url("/hop3")));
    CHECK(failure(c) == TransportErrc::redirect_refused);
  }
  SECTION("another port is refused, and never sees the key") {
    HttpRequest request = get(server.url("/away"));
    request.api_key = "k3y";
    const Completion c = exchange(transport, std::move(request));
    CHECK(failure(c) == TransportErrc::redirect_refused);
    CHECK(elsewhere.requests().empty());
  }
  SECTION("another scheme is refused") {
    const Completion c = exchange(transport, get(server.url("/tls")));
    CHECK(failure(c) == TransportErrc::redirect_refused);
  }
}

namespace {

/// The real transport, every request sent to the local server instead
/// (path and query kept): the providers' URLs are https on the internet.
class Rebased final : public Transport {
 public:
  Rebased(QnamTransport& inner, quint16 port) : inner_{&inner}, port_{port} {}
  [[nodiscard]] Exchange start(HttpRequest request, QObject* receiver,
                               Done done) override {
    request.url.setScheme(QStringLiteral("http"));
    request.url.setHost(QStringLiteral("127.0.0.1"));
    request.url.setPort(port_);
    return inner_->start(std::move(request), receiver, std::move(done));
  }

 private:
  QnamTransport* inner_;
  quint16 port_;
};

}  // namespace

TEST_CASE("B23: after an update check and a fetch, no reply and no job is left",
          "[providers][qnam][B23][regression]") {
  const LocalHttpServer server{[](const ReceivedRequest& r) {
    if (r.target.startsWith("/repos/")) {
      return ServerReply{
          .headers = {{"Content-Type", "application/json"}},
          .body = QByteArray::fromStdString(mov::test::read_bytes(
              mov::test::fixture("io/github/latest_release.json")))};
    }
    return ServerReply{.headers = {{"Content-Type", "application/json"}},
                       .body = QByteArray::fromStdString(mov::test::read_bytes(
                           mov::test::fixture("io/coops/water_level.json")))};
  }};
  QnamTransport real;
  {
    Network network{NetworkOptions{},
                    std::make_unique<Rebased>(real, server.port())};
    UpdateCheck check{network};
    CoopsProvider coops{network};
    const auto update = finish(check.fetch());
    REQUIRE(update);
    CHECK(std::holds_alternative<NoNewerRelease>(classify_update(
        *update,
        core::VersionNumber{
            .major_version = 9, .minor_version = 0, .patch_version = 0})));
    const auto data = finish(coops.fetch(core::coops::Request{
        .station = station<core::provider::Coops>("8729840"),
        .range = span(at(2026, 10, 1), at(2026, 10, 1, 0, 31)),
        .product = core::coops::WaterLevel{
            .kind =
                core::coops::ObservedLevel{
                    .series = core::coops::Observed::six_minute},
            .datum = core::coops::Datum::msl}}));
    REQUIRE(data);
    CHECK(data->has_value());
    CHECK(Network::live_jobs() == 0);
    CHECK(real.live_replies() == 0);
    CHECK(real.manager().findChildren<QNetworkReply*>().isEmpty());
  }
  CHECK(server.requests().size() == 2);
}
