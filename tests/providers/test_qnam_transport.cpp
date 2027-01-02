// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// QnamTransport against a local HTTP server on loopback
// (docs/providers-design.md §6.2, §10.3): the inactivity timeout, the
// throughput floor, the body cap (raw and compressed), aborts the server
// sees, Retry-After, redirects refused off the origin (the key never
// follows), headers, and B23: no reply and no job outlives a fetch.

#include <QByteArray>
#include <QEvent>
#include <QNetworkReply>
#include <QObject>
#include <QUrl>
#include <QtGlobal>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "local_http_server.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/version.hpp"
#include "mov/fetch/limits.hpp"
#include "mov/fetch/machine.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/wire/origin.hpp"
#include "mov/providers/data_providers.hpp"
#include "mov/providers/detail/same_origin.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/update_check.hpp"
#include "mov/providers/url.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"

namespace {

namespace core = mov::core;
namespace fetch = mov::fetch;
using namespace mov::providers;
using namespace mov::providers::test;
using namespace mov::test::providers;
using mov::fetch::TransportErrc;

HttpRequest get(const QUrl& url, fetch::Origin origin = fetch::Origin::usgs) {
  return HttpRequest{.url = url,
                     .origin = origin,
                     .user_agent = "MetOceanViewer/test",
                     .api_key = std::nullopt,
                     .if_none_match = std::nullopt};
}

/// The key the tests send ("k3y"); it is valid, so never absent.
std::optional<ApiKey> test_key() {
  auto key = ApiKey::make("k3y");
  return key ? std::optional<ApiKey>{*std::move(key)} : std::nullopt;
}

/// One exchange to its completion.
Completion exchange(QnamTransport& transport, HttpRequest request) {
  QObject receiver;
  std::optional<Completion> got;
  const Exchange ex =
      transport.start(std::move(request), &receiver,
                      [&got](Completion c) { got = std::move(c); });
  REQUIRE(mov::test::drive_until([&] { return got.has_value(); }, 60s));
  return std::move(got).value_or(Completion{fetch::TransportErrc::other});
}

std::optional<TransportErrc> failure(const Completion& c) {
  const auto* e = std::get_if<TransportErrc>(&c);
  return e != nullptr ? std::optional{*e} : std::nullopt;
}

const Answered* answered(const Completion& c) {
  return std::get_if<Answered>(&c);
}

const fetch::Response* response(const Completion& c) {
  const Answered* a = answered(c);
  return a != nullptr ? &a->response : nullptr;
}

/// The body of an answered completion; empty otherwise.
QByteArray body(const Completion& c) {
  const Answered* a = answered(c);
  return a != nullptr ? a->body : QByteArray{};
}

/// The CRC-32 of RFC 1952 (gzip's trailer).
std::uint32_t crc32(const QByteArray& data) {
  constexpr std::uint32_t polynomial = 0xEDB88320U;
  std::uint32_t crc = 0xFFFFFFFFU;
  for (const char c : data) {
    crc ^= static_cast<std::uint8_t>(c);
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc & 1U) != 0 ? (crc >> 1U) ^ polynomial : crc >> 1U;
    }
  }
  return crc ^ 0xFFFFFFFFU;
}

/// `data` in the gzip format (RFC 1952): qCompress's zlib stream without
/// its length prefix, zlib header and Adler-32 trailer, between gzip's
/// header and its CRC-32 and size trailer.
QByteArray gzip(const QByteArray& data) {
  const QByteArray zlib = qCompress(data, 9).mid(4);
  QByteArray out{"\x1f\x8b\x08\x00\x00\x00\x00\x00\x00\xff", 10};
  out += zlib.mid(2, zlib.size() - 6);
  const auto le32 = [&out](std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
      out += static_cast<char>((v >> (8 * i)) & 0xFFU);
    }
  };
  le32(crc32(data));
  le32(static_cast<std::uint32_t>(data.size()));
  return out;
}

/// `n` bytes that deflate about 3:1 (letters from a 6-letter alphabet,
/// pseudo-random): an ordinary JSON-like ratio, far under Qt's bomb check.
QByteArray ordinary_text(qsizetype n) {
  QByteArray out;
  out.reserve(n);
  std::uint32_t x = 2463534242U;
  while (out.size() < n) {
    x ^= x << 13U;
    x ^= x >> 17U;
    x ^= x << 5U;
    out += "abcdef"[x % 6U];
  }
  return out;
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
  request.api_key = test_key();
  request.if_none_match = fetch::EntityTag::make("W/\"old\"");
  const Completion c = exchange(transport, std::move(request));
  const Answered* a = answered(c);
  REQUIRE(a != nullptr);
  CHECK(a->response.status == 200);
  CHECK(a->response.rate_remaining == 998);
  CHECK(a->response.bytes == 11);
  CHECK(a->body == "{\"ok\":true}");
  CHECK(a->content_type == "application/json");
  CHECK(a->etag == fetch::EntityTag::make("W/\"abc\""));
  REQUIRE(server.requests().size() == 1);
  const ReceivedRequest& seen = server.requests().front();
  CHECK(seen.headers.at("user-agent") == "MetOceanViewer/test");
  CHECK(seen.headers.at("x-api-key") == "k3y");
  CHECK(seen.headers.at("if-none-match") == "W/\"old\"");
  CHECK(not seen.target.contains("k3y"));
  CHECK(transport.live_replies() <= 1);
}

TEST_CASE("an encoded slash reaches the server encoded", "[providers][qnam]") {
  const LocalHttpServer server{
      [](const ReceivedRequest&) { return ServerReply{.body = "ok"}; }};
  QUrl url = mov::providers::to_qurl(mov::io::wire::Composed{
      .origin = fetch::Origin::ndbc,
      .path = "/id/stations",
      .segments = {mov::test::must(mov::io::wire::PathSegment::make("SU37/63")),
                   mov::test::must(mov::io::wire::PathSegment::make("a b"))},
      .query = {}});
  url.setScheme(QStringLiteral("http"));
  url.setHost(QStringLiteral("127.0.0.1"));
  url.setPort(server.port());
  QnamTransport transport;
  const Completion c = exchange(transport, get(url));
  REQUIRE(response(c) != nullptr);
  REQUIRE(server.requests().size() == 1);
  CHECK(server.requests().front().target == "/id/stations/SU37%2F63/a%20b");
}

TEST_CASE("the body's bytes are reported as they arrive, before the completion",
          "[providers][qnam]") {
  // Decompressed bytes, as the body is delivered: a drip of a gzip body.
  const QByteArray text = ordinary_text(200'000);
  const QByteArray packed = gzip(text);
  const LocalHttpServer server{[&packed](const ReceivedRequest&) {
    std::vector<QByteArray> pieces;
    for (qsizetype at = 0; at < packed.size(); at += 8'192) {
      pieces.push_back(packed.mid(at, 8'192));
    }
    return ServerReply{.headers = {{"Content-Type", "application/json"},
                                   {"Content-Encoding", "gzip"}},
                       .chunks = std::move(pieces),
                       .chunk_delay = std::chrono::milliseconds{5}};
  }};
  QnamTransport transport;
  QObject receiver;
  std::optional<Completion> got;
  std::uint64_t received = 0;
  std::size_t reads = 0;
  bool after_done = false;
  const Exchange ex = transport.start(
      get(server.url("/items")), &receiver,
      [&got](Completion c) { got = std::move(c); },
      [&](std::uint64_t bytes) {
        after_done = after_done or got.has_value();
        received += bytes;
        ++reads;
      });
  REQUIRE(mov::test::drive_until([&] { return got.has_value(); }, 60s));
  CHECK(body(got.value_or(Completion{fetch::TransportErrc::other})) == text);
  CHECK(reads > 1U);
  CHECK(std::cmp_less_equal(received, text.size()));
  CHECK(received > 0U);
  CHECK(not after_done);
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
    REQUIRE(std::holds_alternative<Answered>(c));
    const fetch::Response& answer = std::get<Answered>(c).response;
    CHECK(answer.status == 429);
    CHECK(answer.retry_after == std::chrono::seconds{7});
  }
  SECTION("a gzipped 429 is still a 429 with its Retry-After") {
    // Qt reports a status it has no error for as UnknownContentError (299),
    // the code it also uses for its decompression check: only a 2xx with
    // a compressed body is read as too large.
    const LocalHttpServer server{[](const ReceivedRequest&) {
      return ServerReply{.status = 429,
                         .headers = {{"Content-Encoding", "gzip"},
                                     {"Content-Type", "application/json"},
                                     {"Retry-After", "7"}},
                         .body = gzip(R"({"error":"slow down"})")};
    }};
    QnamTransport transport;
    const Completion c = exchange(transport, get(server.url("/x")));
    REQUIRE(std::holds_alternative<Answered>(c));
    const fetch::Response& answer = std::get<Answered>(c).response;
    CHECK(answer.status == 429);
    CHECK(answer.retry_after == std::chrono::seconds{7});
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
    REQUIRE(std::holds_alternative<Answered>(c));
    const fetch::Response& answer = std::get<Answered>(c).response;
    CHECK(answer.retry_after == std::chrono::seconds{30});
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
  SECTION("an ordinary gzip body: the cap counts decompressed bytes") {
    // 2 MiB that compress about 3:1: Qt's bomb check does not fire, ours
    // does, on the bytes the parse would get.
    const QByteArray text = ordinary_text(2 << 20);
    const QByteArray compressed = gzip(text);
    REQUIRE(compressed.size() < (1 << 20));
    const LocalHttpServer server{[compressed](const ReceivedRequest&) {
      return ServerReply{.headers = {{"Content-Encoding", "gzip"}},
                         .body = compressed};
    }};
    QnamTransport transport{limits};
    const Completion c = exchange(transport, get(server.url("/gz")));
    CHECK(failure(c) == TransportErrc::body_too_large);
  }
  SECTION("a gzip body under the cap arrives whole, decompressed") {
    const QByteArray text = ordinary_text(512 << 10);
    const LocalHttpServer server{[&text](const ReceivedRequest&) {
      return ServerReply{.headers = {{"Content-Encoding", "gzip"}},
                         .body = gzip(text)};
    }};
    QnamTransport transport{limits};
    const Completion c = exchange(transport, get(server.url("/gz")));
    REQUIRE(response(c) != nullptr);
    CHECK(body(c) == text);
  }
}

TEST_CASE("a 400's body arrives as a 200's would, under the same cap",
          "[providers][qnam][limits][decision-40]") {
  // CO-OPS refuses with 400 and a body the machine reads (decision 40).
  const fetch::ExchangeLimits limits{.max_body_bytes = std::uint64_t{1} << 20};
  SECTION("a gzipped refusal arrives whole, decompressed, with its type") {
    const QByteArray refusal =
        R"({"error": {"message":"There is no IGLD for the station: 8729840"}})";
    const LocalHttpServer server{[&refusal](const ReceivedRequest&) {
      return ServerReply{.status = 400,
                         .headers = {{"Content-Encoding", "gzip"},
                                     {"Content-Type", "application/json"}},
                         .body = gzip(refusal)};
    }};
    QnamTransport transport{limits};
    const Completion c = exchange(transport, get(server.url("/refused")));
    REQUIRE(response(c) != nullptr);
    CHECK(response(c)->status == 400);
    CHECK(body(c) == refusal);
    const auto* a = std::get_if<Answered>(&c);
    REQUIRE(a != nullptr);
    CHECK(a->content_type == "application/json");
  }
  SECTION("a raw body past the cap") {
    const LocalHttpServer server{[](const ReceivedRequest&) {
      return ServerReply{.status = 400, .body = QByteArray(2 << 20, 'a')};
    }};
    QnamTransport transport{limits};
    const Completion c = exchange(transport, get(server.url("/big")));
    CHECK(failure(c) == TransportErrc::body_too_large);
  }
  const QByteArray bomb = qCompress(QByteArray(8 << 20, '\0'), 9).mid(4);
  const auto bomb_400 = [&bomb](const ReceivedRequest&) {
    return ServerReply{.status = 400,
                       .headers = {{"Content-Encoding", "deflate"}},
                       .body = bomb};
  };
  SECTION("a compressed bomb at CO-OPS, whose 400 is read") {
    const LocalHttpServer server{bomb_400};
    QnamTransport transport{limits};
    const Completion c = exchange(
        transport, get(server.url("/bomb"), fetch::Origin::coops_data));
    CHECK(failure(c) == TransportErrc::body_too_large);
  }
  SECTION("a compressed bomb at USGS, whose 400 is not read: a response") {
    const LocalHttpServer server{bomb_400};
    QnamTransport transport{limits};
    const Completion c = exchange(transport, get(server.url("/bomb")));
    REQUIRE(response(c) != nullptr);
    CHECK(response(c)->status == 400);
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

namespace {

/// Calls `on_meta_call` when a queued call reaches the object it watches,
/// then lets the call through.
class MetaCallTap final : public QObject {
 public:
  explicit MetaCallTap(std::function<void()> on_meta_call)
      : on_meta_call_{std::move(on_meta_call)} {}
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::MetaCall and on_meta_call_) {
      auto f = std::exchange(on_meta_call_, nullptr);
      f();
    }
    return QObject::eventFilter(watched, event);
  }

 private:
  std::function<void()> on_meta_call_;
};

}  // namespace

TEST_CASE("an abort after the completion was posted, before its delivery",
          "[providers][qnam][abort]") {
  // on_finished posted the completion to the receiver; the abort
  // lands between the post and the delivery. The completion is dropped.
  const LocalHttpServer server{
      [](const ReceivedRequest&) { return ServerReply{.body = "done"}; }};
  QnamTransport transport;
  QObject receiver;
  bool completed = false;
  std::optional<Exchange> ex{
      transport.start(get(server.url("/x")), &receiver,
                      [&completed](const Completion&) { completed = true; })};
  bool tapped = false;
  MetaCallTap tap{[&] {
    tapped = true;
    ex.reset();  // aborts: the queued completion is already posted
  }};
  receiver.installEventFilter(&tap);
  REQUIRE(mov::test::drive_until([&] { return tapped; }, 30s));
  // Let anything else posted run, then check.
  CHECK(mov::test::drive_until([&] { return transport.live_replies() == 0; },
                               30s));
  CHECK(not completed);
}

TEST_CASE("an owned transport destroyed mid-flight leaves nothing behind",
          "[providers][qnam][abort][asan]") {
  // An abort deletes its reply at once; the transport, destroyed
  // after (the Network's order: jobs, then the transport), finds nothing
  // and nothing deleted later touches it. ASan (asan-qt) checks the rest.
  const LocalHttpServer server{[](const ReceivedRequest&) {
    return ServerReply{.body = "0123456789", .hang_after_headers = true};
  }};
  auto transport = std::make_unique<QnamTransport>();
  QObject receiver;
  bool completed = false;
  std::optional<Exchange> ex{
      transport->start(get(server.url("/hang")), &receiver,
                       [&completed](const Completion&) { completed = true; })};
  REQUIRE(mov::test::drive_until([&] { return server.requests().size() == 1; },
                                 30s));
  ex.reset();
  CHECK(transport->live_replies() == 0);  // deleted synchronously
  transport.reset();
  mov::test::flush_deferred_deletes();
  REQUIRE(mov::test::drive_until([&] { return server.dropped() == 1; }, 30s));
  CHECK(not completed);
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
    if (path == "/host") {
      return ServerReply{
          .status = 302,
          .headers = {{"Location",
                       "http://localhost:" + QByteArray::number(server.port()) +
                           "/final"}}};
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
    CHECK(body(c) == "ok");
  }
  SECTION("a fourth is refused") {
    const Completion c = exchange(transport, get(server.url("/hop3")));
    CHECK(failure(c) == TransportErrc::redirect_refused);
  }
  SECTION("another port is refused, and never sees the key") {
    HttpRequest request = get(server.url("/away"));
    request.api_key = test_key();
    const Completion c = exchange(transport, std::move(request));
    CHECK(failure(c) == TransportErrc::redirect_refused);
    CHECK(elsewhere.requests().empty());
  }
  SECTION("another scheme is refused") {
    const Completion c = exchange(transport, get(server.url("/tls")));
    CHECK(failure(c) == TransportErrc::redirect_refused);
  }
  SECTION("another host on the same port is refused") {
    const Completion c = exchange(transport, get(server.url("/host")));
    CHECK(failure(c) == TransportErrc::redirect_refused);
    CHECK(server.requests().size() == 1);
  }
}

TEST_CASE("same_origin: scheme, host and port, on the providers' https URLs",
          "[providers][qnam][redirect]") {
  using mov::providers::detail::same_origin;
  const QUrl base{QStringLiteral("https://api.waterdata.usgs.gov/ogcapi/v0")};
  const auto to = [](const char* url) { return QUrl{QString::fromUtf8(url)}; };
  CHECK(same_origin(base, to("https://api.waterdata.usgs.gov/other?x=1")));
  CHECK(same_origin(base, to("https://api.waterdata.usgs.gov:443/a")));
  CHECK(same_origin(base, to("HTTPS://API.WaterData.USGS.gov/a")));
  CHECK(not same_origin(base, to("http://api.waterdata.usgs.gov/a")));
  CHECK(not same_origin(base, to("https://api.waterdata.usgs.gov:8443/a")));
  CHECK(not same_origin(base, to("https://api.waterdata.usgs.gov.evil.com/a")));
  CHECK(not same_origin(base, to("https://evil.com/api.waterdata.usgs.gov")));
  CHECK(not same_origin(base, to("https://waterdata.usgs.gov/a")));
  CHECK(not same_origin(base, to("https://x.api.waterdata.usgs.gov/a")));
}

namespace {

/// The real transport, every request sent to the local server instead
/// (path and query kept): the providers' URLs are https on the internet.
class Rebased final : public Transport {
 public:
  Rebased(QnamTransport& inner, quint16 port) : inner_{&inner}, port_{port} {}

 private:
  [[nodiscard]] Exchange open(HttpRequest request, QObject* receiver, Done done,
                              Received received) override {
    request.url.setScheme(QStringLiteral("http"));
    request.url.setHost(QStringLiteral("127.0.0.1"));
    request.url.setPort(port_);
    return inner_->start(std::move(request), receiver, std::move(done),
                         std::move(received));
  }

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
        .range = span(at(2026y / 10 / 1), at(2026y / 10 / 1, 31min)),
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

TEST_CASE("a form is posted, and its reply read", "[providers][qnam]") {
  const LocalHttpServer server{[](const ReceivedRequest& request) {
    return ServerReply{.body = request.method + " " + request.body};
  }};
  QnamTransport transport;
  HttpRequest request = get(server.url("/search?page=1"));
  request.form = QByteArray{"station=SU37%2F63&type=Stage"};
  const Completion got = exchange(transport, request);
  CHECK(body(got) == "POST station=SU37%2F63&type=Stage");
  REQUIRE(server.requests().size() == 1);
  const ReceivedRequest& seen = server.requests().front();
  CHECK(seen.target == "/search?page=1");
  CHECK(seen.headers.at("content-type") == "application/x-www-form-urlencoded");
  // An empty form is a POST too, and no form is a GET.
  request.form = QByteArray{""};
  CHECK(body(exchange(transport, request)) == "POST ");
  CHECK(body(exchange(transport, get(server.url("/")))) == "GET ");
}

TEST_CASE("a form follows the redirects that keep it a form",
          "[providers][qnam][redirect]") {
  const LocalHttpServer server{[](const ReceivedRequest& request) {
    if (request.target == "/final") {
      return ServerReply{.body = request.method + " " + request.body};
    }
    return ServerReply{.status = request.target.mid(1).toInt(),
                       .headers = {{"Location", "/final"}}};
  }};
  QnamTransport transport;
  const auto posted_to = [&](const QByteArray& path) {
    HttpRequest request = get(server.url(path));
    request.form = QByteArray{"a=1"};
    return exchange(transport, std::move(request));
  };
  const QByteArray kept = GENERATE(as<QByteArray>{}, "/307", "/308");
  CHECK(body(posted_to(kept)) == "POST a=1");
  CHECK(server.requests().size() == 2);
  // Asked again without its form, the service would answer another question.
  const QByteArray lost = GENERATE(as<QByteArray>{}, "/301", "/302", "/303");
  CHECK(failure(posted_to(lost)) == TransportErrc::redirect_refused);
  CHECK(server.requests().size() == 3);
  CHECK(server.requests().back().target == lost);
}
