// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The map plugin's Mapbox provider with a satellite style (docs/gui-design.md
// §5.1): which URLs it makes of `mapbox://`, and that it draws the JPEG tiles
// Mapbox answers with. Against a local server in Mapbox's place; the answers
// are made up to the shape of its Styles and TileJSON documentation.

#include <QByteArray>
#include <QColor>
#include <QFile>
#include <QIODevice>
#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QString>
#include <QUrl>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <memory>

#include "../providers/local_http_server.hpp"
#include "maplibre_provider.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/basemap.hpp"

namespace {

using mov::providers::test::LocalHttpServer;
using mov::providers::test::ReceivedRequest;
using mov::providers::test::ServerReply;

constexpr auto style_json = R"({
  "version": 8,
  "sources": {"mapbox": {"type": "raster", "url": "mapbox://mapbox.satellite",
                         "tileSize": 256}},
  "layers": [{"id": "satellite", "type": "raster", "source": "mapbox",
              "paint": {"raster-fade-duration": 0}}]
})";

// The tiles are on the server's own host, as Mapbox's are on *.mapbox.com.
constexpr auto tile_json = R"({
  "tilejson": "2.2.0", "scheme": "xyz", "minzoom": 0, "maxzoom": 22,
  "tiles": ["http://%1/v4/mapbox.satellite/{z}/{x}/{y}.jpg?access_token=pk.t"]
})";

constexpr auto window_qml = R"(
import QtQuick
import QtLocation
import QtPositioning

Window {
    id: window

    required property string server
    required property string style

    width: 400
    height: 300
    visible: true

    Map {
        anchors.fill: parent
        center: QtPositioning.coordinate(30, -87)
        zoomLevel: 5
        plugin: Plugin {
            name: "maplibre"
            PluginParameter { name: "maplibre.api.provider"; value: "mapbox" }
            PluginParameter { name: "maplibre.api.base_url"; value: window.server }
            PluginParameter { name: "maplibre.api.key"; value: "pk.t" }
            PluginParameter { name: "maplibre.map.styles"; value: [window.style] }
            PluginParameter { name: "maplibre.cache.memory"; value: true }
        }
    }
}
)";

[[nodiscard]] QByteArray imagery_tile() {
  QFile file{QString::fromStdU16String(
      mov::test::fixture("ui/imagery-tile.jpg").u16string())};
  REQUIRE(file.open(QIODevice::ReadOnly));
  return file.readAll();
}

}  // namespace

TEST_CASE("The Mapbox provider draws a satellite style's JPEG tiles",
          "[mapbox-tiles]") {
  mov::test::require_maplibre_provider();
  const QByteArray tile = imagery_tile();
  const LocalHttpServer server{[&tile](const ReceivedRequest& request) {
    const QByteArray path = request.target.left(request.target.indexOf('?'));
    if (path == "/styles/v1/mapbox/satellite-v9") {
      return ServerReply{.headers = {{"Content-Type", "application/json"}},
                         .body = QByteArray{style_json}};
    }
    if (path == "/v4/mapbox.satellite.json") {
      return ServerReply{
          .headers = {{"Content-Type", "application/json"}},
          .body = QString::fromUtf8(tile_json)
                      .arg(QString::fromUtf8(request.headers.at("host")))
                      .toUtf8()};
    }
    if (path.startsWith("/v4/mapbox.satellite/")) {
      return ServerReply{.headers = {{"Content-Type", "image/jpeg"}},
                         .body = tile};
    }
    return ServerReply{.status = 404};
  }};

  QQmlEngine engine;
  QQmlComponent component{&engine};
  component.setData(window_qml, QUrl{});
  const auto style = mov::view::info(mov::view::Basemap::mapbox_satellite);
  const std::unique_ptr<QObject> made{component.createWithInitialProperties(
      {{QStringLiteral("server"),
        QStringLiteral("http://127.0.0.1:%1").arg(server.port())},
       {QStringLiteral("style"),
        QString::fromUtf8(style.light_style.data(),
                          static_cast<qsizetype>(style.light_style.size()))}})};
  INFO(component.errorString().toStdString());
  auto* const window = qobject_cast<QQuickWindow*>(made.get());
  REQUIRE(window != nullptr);

  // The tile's woods, a color no blank or failed map has.
  const bool drawn = mov::test::drive_until(
      [window] {
        const QImage frame = window->grabWindow();
        int seen = 0;
        for (int y = 0; y < frame.height(); y += 4) {
          for (int x = 0; x < frame.width(); x += 4) {
            const QColor c = frame.pixelColor(x, y);
            const bool woods =
                c.green() > c.blue() + 10 and c.green() > c.red() + 5;
            seen += woods ? 1 : 0;
          }
        }
        return seen > 40;
      },
      std::chrono::seconds{30});
  const auto asked = [&server](const QByteArray& start) {
    return std::ranges::count_if(server.requests(),
                                 [&start](const ReceivedRequest& request) {
                                   return request.target.startsWith(start);
                                 });
  };
  for (const ReceivedRequest& request : server.requests()) {
    UNSCOPED_INFO(request.target.toStdString());
  }
  CHECK(drawn);
  CHECK(asked("/styles/v1/mapbox/satellite-v9?access_token=pk.t") == 1);
  CHECK(asked("/v4/mapbox.satellite.json?access_token=pk.t") == 1);
  CHECK(asked("/v4/mapbox.satellite/") > 0);
  // Each with the token, and at the window's pixel ratio.
  const bool dense = window->devicePixelRatio() > 1.0;
  CHECK(std::ranges::all_of(
      server.requests(), [dense](const ReceivedRequest& request) {
        return request.target.contains("access_token=pk.t") and
               (not request.target.startsWith("/v4/mapbox.satellite/") or
                request.target.contains("@2x.jpg") == dense);
      }));
}
