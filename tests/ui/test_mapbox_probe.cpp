// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Mapbox token check over Qt Network (mov/ui/mapbox_probe.hpp;
// docs/gui-design.md §5.1) against a local HTTP server: what it asks for,
// and what each answer makes of the token; a server that is not there or
// never answers; a probe cancelled or destroyed while it waits; the token
// in no log. The check that asks nobody, too.

#include <QByteArray>
#include <QDeadlineTimer>
#include <QString>
#include <QTcpServer>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>
#include <optional>

#include "../providers/local_http_server.hpp"
#include "mov/app/mapbox_token.hpp"
#include "mov/app/mapbox_token_check.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/ui/mapbox_probe.hpp"

namespace {

using mov::app::MapboxVerdict;
using mov::providers::test::LocalHttpServer;
using mov::providers::test::ReceivedRequest;
using mov::providers::test::ServerReply;
using namespace std::chrono_literals;

constexpr const char* token_text = "pk.abc-123";

[[nodiscard]] mov::app::MapboxToken token() {
  return mov::app::MapboxToken::make(token_text).value();
}

/// Mapbox's own refusal: its JSON error.
[[nodiscard]] ServerReply mapbox_refusal(int status) {
  return ServerReply{
      .status = status,
      .headers = {{QByteArrayLiteral("Content-Type"),
                   QByteArrayLiteral("application/json; charset=utf-8")}},
      .body =
          QByteArrayLiteral(R"({"message":"Not Authorized - Invalid Token"})")};
}

/// The server's root, as the probe's base.
[[nodiscard]] QUrl base_of(const LocalHttpServer& server) {
  return server.url(QByteArrayLiteral(""));
}

/// What `probe` says of the token, driven until it answers.
[[nodiscard]] std::optional<MapboxVerdict> verdict_of(
    mov::ui::MapboxProbe& probe) {
  std::optional<MapboxVerdict> verdict;
  probe.check(token(), [&verdict](MapboxVerdict v) { verdict = v; });
  static_cast<void>(
      mov::test::drive_until([&verdict] { return verdict.has_value(); }, 20s));
  return verdict;
}

}  // namespace

TEST_CASE("the check asks for the light style with the token",
          "[ui][mapbox_probe]") {
  CHECK(mov::ui::mapbox_check_url(mov::ui::mapbox_api_base(), token()) ==
        QUrl{QStringLiteral("https://api.mapbox.com/styles/v1/mapbox/"
                            "light-v10?access_token=pk.abc-123")});

  const LocalHttpServer server{
      [](const ReceivedRequest&) { return ServerReply{.status = 200}; }};
  mov::ui::MapboxProbe probe{base_of(server)};
  CHECK(verdict_of(probe) == MapboxVerdict::accepted);
  REQUIRE(server.requests().size() == 1);
  const ReceivedRequest& request = server.requests().front();
  CHECK(request.method == QByteArrayLiteral("GET"));
  CHECK(
      request.target ==
      QByteArrayLiteral("/styles/v1/mapbox/light-v10?access_token=pk.abc-123"));
  CHECK(request.headers.at(QByteArrayLiteral("user-agent"))
            .startsWith(QByteArrayLiteral("MetOceanViewer/")));
}

TEST_CASE("each answer says what Mapbox thinks of the token",
          "[ui][mapbox_probe]") {
  const mov::test::MessageCapture messages;
  const auto answered = [](const ServerReply& reply) {
    const LocalHttpServer server{
        [reply](const ReceivedRequest&) { return reply; }};
    mov::ui::MapboxProbe probe{base_of(server)};
    return verdict_of(probe);
  };
  CHECK(answered(mapbox_refusal(401)) == MapboxVerdict::rejected);
  CHECK(answered(mapbox_refusal(403)) == MapboxVerdict::rejected);
  // A refusal not in Mapbox's words (a proxy's page, a filter's) says
  // nothing of the token.
  CHECK(answered(ServerReply{
            .status = 403,
            .headers = {{QByteArrayLiteral("Content-Type"),
                         QByteArrayLiteral("text/html")}},
            .body = QByteArrayLiteral("<html>Blocked by policy</html>")}) ==
        MapboxVerdict::unverified);
  CHECK(answered(ServerReply{.status = 401}) == MapboxVerdict::unverified);
  ServerReply not_an_error = mapbox_refusal(401);
  not_an_error.body = QByteArrayLiteral(R"(["Not Authorized"])");
  CHECK(answered(not_an_error) == MapboxVerdict::unverified);
  // Past the limit, a body is not Mapbox's few bytes.
  ServerReply too_long = mapbox_refusal(401);
  too_long.body = QByteArrayLiteral(R"({"message":")") +
                  QByteArray(mov::app::mapbox_error_body_limit, 'x') +
                  QByteArrayLiteral(R"("})");
  CHECK(answered(too_long) == MapboxVerdict::unverified);
  for (const int status : {302, 404, 429, 500}) {
    INFO(status);
    CHECK(answered(ServerReply{.status = status}) == MapboxVerdict::unverified);
  }
  // No log line holds the token.
  CHECK_FALSE(messages.any_contains(token_text));
}

TEST_CASE("an accepted style is not downloaded", "[ui][mapbox_probe]") {
  // A style that would take long to send: the check stops at the headers.
  const LocalHttpServer server{[](const ReceivedRequest&) {
    return ServerReply{.body = QByteArray(64 * 1024, ' '),
                       .hang_after_headers = true};
  }};
  mov::ui::MapboxProbe probe{base_of(server)};
  CHECK(verdict_of(probe) == MapboxVerdict::accepted);
}

TEST_CASE("Mapbox not reached: the token's check is unreachable",
          "[ui][mapbox_probe]") {
  const mov::test::MessageCapture messages;
  // A port nobody listens on any more.
  QUrl gone;
  {
    QTcpServer listening;
    REQUIRE(listening.listen(QHostAddress::LocalHost));
    gone =
        QUrl{QStringLiteral("http://127.0.0.1:%1").arg(listening.serverPort())};
  }
  mov::ui::MapboxProbe probe{gone};
  CHECK(verdict_of(probe) == MapboxVerdict::unreachable);
  CHECK_FALSE(messages.any_contains(token_text));
}

TEST_CASE("a server that never answers: unreachable at the deadline",
          "[ui][mapbox_probe]") {
  const LocalHttpServer server{
      [](const ReceivedRequest&) { return ServerReply{.silent = true}; }};
  mov::ui::MapboxProbe probe{base_of(server), 300ms};
  std::optional<MapboxVerdict> verdict;
  probe.check(token(), [&verdict](MapboxVerdict v) { verdict = v; });
  // Not before the deadline.
  CHECK_FALSE(mov::test::drive_until([&verdict] { return verdict.has_value(); },
                                     100ms));
  REQUIRE(
      mov::test::drive_until([&verdict] { return verdict.has_value(); }, 10s));
  CHECK(verdict == MapboxVerdict::unreachable);
}

// Of a 401 Qt says nothing before its body is here: that one is unreachable.
TEST_CASE("a refusal cut short is an answer all the same",
          "[ui][mapbox_probe]") {
  const LocalHttpServer server{[](const ReceivedRequest&) {
    ServerReply reply = mapbox_refusal(403);
    reply.hang_after_headers = true;
    return reply;
  }};
  mov::ui::MapboxProbe probe{base_of(server), 300ms};
  CHECK(verdict_of(probe) == MapboxVerdict::unverified);
}

// The application makes the map right after it asks, which can hold this thread
// for seconds. The server is on this thread too, so nobody has answered yet
// when it goes on, as over TLS, where the request waits for this thread.
TEST_CASE("a thread that stood still past the deadline still hears the refusal",
          "[ui][mapbox_probe]") {
  const LocalHttpServer server{
      [](const ReceivedRequest&) { return mapbox_refusal(401); }};
  mov::ui::MapboxProbe probe{base_of(server), 500ms};
  std::optional<MapboxVerdict> verdict;
  probe.check(token(), [&verdict](MapboxVerdict v) { verdict = v; });
  const QDeadlineTimer still{700ms};
  while (not still.hasExpired()) {
  }
  REQUIRE(
      mov::test::drive_until([&verdict] { return verdict.has_value(); }, 10s));
  CHECK(verdict == MapboxVerdict::rejected);
}

TEST_CASE("a probe destroyed or cancelled while it waits never answers",
          "[ui][mapbox_probe]") {
  const LocalHttpServer server{
      [](const ReceivedRequest&) { return ServerReply{.silent = true}; }};
  bool answered = false;
  {
    mov::ui::MapboxProbe probe{base_of(server)};
    probe.check(token(), [&answered](MapboxVerdict) { answered = true; });
    REQUIRE(mov::test::drive_until(
        [&server] { return server.requests().size() == 1; }, 10s));
  }
  CHECK_FALSE(mov::test::drive_until([&answered] { return answered; }, 300ms));

  mov::ui::MapboxProbe probe{base_of(server), 200ms};
  probe.check(token(), [&answered](MapboxVerdict) { answered = true; });
  probe.check(token(), [&answered](MapboxVerdict) { answered = true; });
  REQUIRE(mov::test::drive_until(
      [&server] { return server.requests().size() == 3; }, 10s));
  probe.cancel();
  // Past the deadline too.
  CHECK_FALSE(mov::test::drive_until([&answered] { return answered; }, 600ms));
}

TEST_CASE("the check that asks nobody answers unverified, later",
          "[ui][mapbox_probe]") {
  mov::ui::OfflineMapboxTokenCheck offline;
  std::optional<MapboxVerdict> verdict;
  offline.check(token(), [&verdict](MapboxVerdict v) { verdict = v; });
  CHECK_FALSE(verdict.has_value());
  REQUIRE(
      mov::test::drive_until([&verdict] { return verdict.has_value(); }, 10s));
  CHECK(verdict == MapboxVerdict::unverified);

  // Cancelled, it never answers.
  verdict.reset();
  offline.check(token(), [&verdict](MapboxVerdict v) { verdict = v; });
  offline.cancel();
  CHECK_FALSE(mov::test::drive_until([&verdict] { return verdict.has_value(); },
                                     200ms));
}
