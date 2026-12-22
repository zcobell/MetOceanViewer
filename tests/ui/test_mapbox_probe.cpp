// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Mapbox token check over Qt Network (mov/ui/mapbox_probe.hpp;
// docs/gui-design.md §5.1) against a local HTTP server: what it asks for,
// and what each answer makes of the token; a server that is not there; a
// probe destroyed while it waits.

#include <QByteArray>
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
#include "mov/test/qt_drive.hpp"
#include "mov/ui/mapbox_probe.hpp"

namespace {

using mov::app::MapboxVerdict;
using mov::providers::test::LocalHttpServer;
using mov::providers::test::ReceivedRequest;
using mov::providers::test::ServerReply;
using namespace std::chrono_literals;

[[nodiscard]] mov::app::MapboxToken token() {
  return mov::app::MapboxToken::make("pk.abc-123").value();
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
  const auto answered = [](int status) {
    const LocalHttpServer server{[status](const ReceivedRequest&) {
      return ServerReply{.status = status};
    }};
    mov::ui::MapboxProbe probe{base_of(server)};
    return verdict_of(probe);
  };
  CHECK(answered(401) == MapboxVerdict::rejected);
  CHECK(answered(403) == MapboxVerdict::rejected);
  CHECK(answered(404) == MapboxVerdict::unverified);
  CHECK(answered(429) == MapboxVerdict::unverified);
  CHECK(answered(500) == MapboxVerdict::unverified);
}

TEST_CASE("Mapbox not reached: the token is unverified", "[ui][mapbox_probe]") {
  // A port nobody listens on any more.
  QUrl gone;
  {
    QTcpServer listening;
    REQUIRE(listening.listen(QHostAddress::LocalHost));
    gone =
        QUrl{QStringLiteral("http://127.0.0.1:%1").arg(listening.serverPort())};
  }
  mov::ui::MapboxProbe probe{gone};
  CHECK(verdict_of(probe) == MapboxVerdict::unverified);
}

TEST_CASE("a probe destroyed while it waits never answers",
          "[ui][mapbox_probe]") {
  const LocalHttpServer server{[](const ReceivedRequest&) {
    return ServerReply{.body = QByteArrayLiteral("{}"),
                       .hang_after_headers = true};
  }};
  bool answered = false;
  {
    mov::ui::MapboxProbe probe{base_of(server)};
    probe.check(token(), [&answered](MapboxVerdict) { answered = true; });
    REQUIRE(mov::test::drive_until(
        [&server] { return server.requests().size() == 1; }, 10s));
  }
  CHECK_FALSE(mov::test::drive_until([&answered] { return answered; }, 300ms));
}
