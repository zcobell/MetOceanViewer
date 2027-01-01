// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// GUI tests of the station layers (label gui; docs/gui-design.md §5.2,
// §5.5): the bundled catalogs' markers drawn by MapLibre in the tokens'
// provider colors, the type switches, the glyphs, and the basemap that
// follows the theme. No network: the transport refuses every request, the
// catalogs are the bundled ones, and each basemap is a local style of one
// background color (tests/fixtures/ui/basemap-*-style.json).
//
// Pixels are counted in a square around a station that has no other
// station near it: a marker is the provider's color with the background
// around it, so the checks hold whatever MapLibre's antialiasing does at
// the edge.

#include <qpa/qplatformdrag.h>
#include <qpa/qwindowsysteminterface.h>

#include <QByteArray>
#include <QByteArrayList>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFont>
#include <QFuture>
#include <QGeoCoordinate>
#include <QIODevice>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLatin1Char>
#include <QList>
#include <QMetaObject>
#include <QMimeData>
#include <QMouseEvent>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QVariant>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <ranges>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "../app/hwm_fixtures.hpp"
#include "../app/project_layer_fixtures.hpp"
#include "../providers/local_http_server.hpp"
#include "map_beside_details.hpp"
#include "maplibre_provider.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/geo_point.hpp"
#include "mov/app/hwm_breaks.hpp"
#include "mov/app/hwm_card.hpp"
#include "mov/app/hwm_classes_form.hpp"
#include "mov/app/hwm_plot_panel.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/netcdf_queue.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/saved_stations.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/shift_form.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/station_facts.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/station_search.hpp"
#include "mov/app/stations_here.hpp"
#include "mov/app/toast.hpp"
#include "mov/app/units_form.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/io/error.hpp"
#include "mov/io/key_file.hpp"
#include "mov/io/read_limits.hpp"
#include "mov/test/env.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/message_capture.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qml_warnings.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/ui/map/glyph_sprite.hpp"
#include "mov/ui/map/sprite_file.hpp"
#include "mov/ui/map/station_style.hpp"
#include "mov/ui/mapbox_probe.hpp"
#include "mov/view/add_data.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/camera_position.hpp"
#include "mov/view/compare_mark.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/marker.hpp"
#include "mov/view/ring_step.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/view_scale.hpp"
#include "window_ratio.hpp"

using namespace std::chrono_literals;

namespace {

using mov::core::StationType;
using mov::core::TypeSet;

// tests/fixtures/ui/basemap-*-style.json, in view::every_basemap's order.
const QColor light_background{0xd9, 0xe8, 0xf5};
const QColor dark_background{0x20, 0x26, 0x2e};
const QColor liberty_background{0xf5, 0xe6, 0xc8};
// basemap-mapbox-{light,dark}-style.json: Mapbox's two, its service's order.
const QColor mapbox_light_background{0xd8, 0xf0, 0xdc};
const QColor mapbox_streets_background{0xe2, 0xcf, 0xe8};
const QColor mapbox_outdoors_background{0xcf, 0xe3, 0xb4};

[[nodiscard]] QString fixture_url(const char* name) {
  return QUrl::fromLocalFile(QString::fromStdString(
                                 mov::test::fixture(std::string{"ui/"} + name)
                                     .generic_string()))
      .toString();
}

[[nodiscard]] bool near_colour(const QColor& a, const QColor& b,
                               int tolerance = 3) {
  return std::abs(a.red() - b.red()) <= tolerance and
         std::abs(a.green() - b.green()) <= tolerance and
         std::abs(a.blue() - b.blue()) <= tolerance;
}

// A station of a layer's GeoJSON: where it is, its type tokens, and
// whether it is current (no "active": false, which fades it).
struct Feature {
  QGeoCoordinate where;
  QStringList types;
  bool active = true;
};

[[nodiscard]] std::vector<Feature> features_of(const QString& geojson) {
  std::vector<Feature> features;
  const QJsonArray all =
      QJsonDocument::fromJson(geojson.toUtf8())["features"].toArray();
  features.reserve(static_cast<std::size_t>(all.size()));
  for (const auto& value : all) {
    const QJsonObject feature = value.toObject();
    const QJsonArray point = feature["geometry"]["coordinates"].toArray();
    QStringList types;
    const QJsonObject properties = feature["properties"].toObject();
    for (auto it = properties.begin(); it != properties.end(); ++it) {
      if (it.value() == QJsonValue{true}) {
        types.append(it.key());
      }
    }
    features.push_back(
        {.where = QGeoCoordinate{point[1].toDouble(), point[0].toDouble()},
         .types = std::move(types),
         .active = properties["active"] != QJsonValue{false}});
  }
  return features;
}

// The first station that `wanted` accepts with no other station of
// `everyone` within `clearance_m`, away from the poles and the
// antimeridian.
[[nodiscard]] std::optional<QGeoCoordinate> isolated(
    const std::vector<Feature>& candidates,
    const std::function<bool(const Feature&)>& wanted,
    const std::vector<Feature>& everyone, double clearance_m) {
  for (const Feature& candidate : candidates) {
    if (not wanted(candidate) or std::abs(candidate.where.latitude()) > 60 or
        std::abs(candidate.where.longitude()) > 170) {
      continue;
    }
    const bool alone = std::ranges::none_of(everyone, [&](const Feature& f) {
      return f.where != candidate.where and
             f.where.distanceTo(candidate.where) < clearance_m;
    });
    if (alone) {
      return candidate.where;
    }
  }
  return std::nullopt;
}

[[nodiscard]] std::function<bool(const Feature&)> has(const char* type) {
  return [token = QString::fromLatin1(type)](const Feature& f) {
    return f.types.contains(token);
  };
}

[[nodiscard]] std::function<bool(const Feature&)> only(const char* type) {
  return [token = QString::fromLatin1(type)](const Feature& f) {
    return f.types == QStringList{token};
  };
}

// How many pixels of a square of side 2 * half + 1 around `centre` are
// near `colour`.
[[nodiscard]] int count_near(const QImage& frame, QPoint centre, int half,
                             const QColor& colour, int tolerance = 3) {
  int count = 0;
  for (int y = centre.y() - half; y <= centre.y() + half; ++y) {
    for (int x = centre.x() - half; x <= centre.x() + half; ++x) {
      if (frame.rect().contains(x, y) and
          near_colour(frame.pixelColor(x, y), colour, tolerance)) {
        ++count;
      }
    }
  }
  return count;
}

// How many pixels of the square around `centre` are lighter than `base`
// by at least `by` (the sum of the channels): a white glyph on a marker,
// which MapLibre draws at a sub-pixel position, so blended with the fill.
[[nodiscard]] int count_lighter(const QImage& frame, QPoint centre, int half,
                                const QColor& base, int by) {
  const int floor = base.red() + base.green() + base.blue() + by;
  int count = 0;
  for (int y = centre.y() - half; y <= centre.y() + half; ++y) {
    for (int x = centre.x() - half; x <= centre.x() + half; ++x) {
      if (not frame.rect().contains(x, y)) {
        continue;
      }
      const QColor pixel = frame.pixelColor(x, y);
      if (pixel.red() + pixel.green() + pixel.blue() >= floor) {
        ++count;
      }
    }
  }
  return count;
}

// The data providers' default answer: no such host.
mov::test::providers::FakeResponse refuse(
    const mov::test::providers::HttpRequest& /*request*/) {
  return mov::test::providers::FakeResponse{
      .what = mov::fetch::TransportErrc::host_not_found};
}

// A satellite style in the place of Mapbox's, in `dir`; its URL. A raster
// source of JPEG tiles, as Mapbox's is: each the made-up imagery-tile.jpg
// (water, woods, fields, beaches and clouds). With `labels`, a white road
// drawn over it, as Mapbox's satellite-streets draws its vector layers.
[[nodiscard]] QString write_satellite_style(
    const std::filesystem::path& dir, bool labels,
    const QString& tiles = fixture_url("imagery-tile.jpg")) {
  QJsonObject sources{{"mapbox", QJsonObject{{"type", "raster"},
                                             {"tiles", QJsonArray{tiles}},
                                             {"tileSize", 256},
                                             {"maxzoom", 22}}}};
  QJsonArray layers{
      QJsonObject{{"id", "background"},
                  {"type", "background"},
                  {"paint", QJsonObject{{"background-color", "#0a1531"}}}},
      QJsonObject{{"id", "satellite"},
                  {"type", "raster"},
                  {"source", "mapbox"},
                  {"paint", QJsonObject{{"raster-fade-duration", 0}}}}};
  if (labels) {
    const QJsonArray road{QJsonArray{-179.0, 30.0}, QJsonArray{179.0, 30.0}};
    sources.insert("road",
                   QJsonObject{{"type", "geojson"},
                               {"data", QJsonObject{{"type", "LineString"},
                                                    {"coordinates", road}}}});
    layers.append(QJsonObject{
        {"id", "road"},
        {"type", "line"},
        {"source", "road"},
        {"paint", QJsonObject{{"line-color", "#ffffff"}, {"line-width", 4}}}});
  }
  const std::filesystem::path path =
      dir / (labels ? "satellite-streets.json" : "satellite.json");
  std::ofstream{path} << QJsonDocument{QJsonObject{{"version", 8},
                                                   {"sources", sources},
                                                   {"layers", layers}}}
                             .toJson()
                             .toStdString();
  return QUrl::fromLocalFile(QString::fromStdU16String(path.u16string()))
      .toString();
}

// Mapbox's styles as the tests have them, in its service's order.
[[nodiscard]] QStringList local_mapbox_styles(
    const std::filesystem::path& dir) {
  return {fixture_url("basemap-mapbox-light-style.json"),
          fixture_url("basemap-mapbox-dark-style.json"),
          fixture_url("basemap-mapbox-streets-style.json"),
          fixture_url("basemap-mapbox-outdoors-style.json"),
          write_satellite_style(dir, false),
          write_satellite_style(dir, true)};
}

// What a MapRig is made with.
struct MapRigOptions {
  // OpenFreeMap's real basemaps (network) instead of the local ones.
  bool real_basemaps = false;
  // The light theme's basemap; the local one of one color when empty.
  QString light_basemap = {};
  // The data providers' requests get its answers.
  mov::test::providers::FakeTransport::Script answer = refuse;
  // The first of Mapbox's styles, in its service's order; the local ones for
  // the rest.
  QStringList mapbox_styles = {};
  // How the token is checked: by nobody (every token unverified) unless a
  // test checks it.
  mov::ui::MapboxCheckChoice mapbox_check = mov::ui::NoMapboxCheck{};
  // A token stored, with Mapbox picked, before the window opens: a start
  // of a Mapbox user.
  std::optional<std::string> stored_mapbox_token = std::nullopt;
  mov::view::Basemap stored_basemap = mov::view::Basemap::mapbox;
  // The glyphs' sprites cannot be written until store_sprites().
  bool sprites_held = false;
};

// The bundled catalogs' layers. The first rig of the process loads them as
// the application does (about 20 s in the coverage build); the later ones
// install the same layers, which nobody writes to.
struct BundledLayers {
  mov::app::SharedLayer<mov::core::provider::Coops> coops;
  mov::app::SharedLayer<mov::core::provider::Usgs> usgs;
  mov::app::SharedLayer<mov::core::provider::Ndbc> ndbc;
};
std::optional<BundledLayers>& bundled_layers() {
  static std::optional<BundledLayers> layers;
  return layers;
}

// The main window over the bundled catalogs, with local basemaps and no
// network.
class MapRig {
 public:
  explicit MapRig(const MapRigOptions& options = {})
      : dir_{},
        root_{root_options(dir_, options), options.mapbox_check},
        warnings_{root_.engine()} {
    record_toasts();
    root_.state().appearance()->setTheme(mov::app::Appearance::Theme::Light);
    const QStringList styles{options.light_basemap.isEmpty()
                                 ? fixture_url("basemap-light-style.json")
                                 : options.light_basemap,
                             fixture_url("basemap-dark-style.json"),
                             fixture_url("basemap-liberty-style.json")};
    REQUIRE(styles.size() ==
            static_cast<qsizetype>(mov::view::service_styles(
                                       mov::view::BasemapService::openfreemap)
                                       .count));
    const QStringList mapbox_styles =
        options.mapbox_styles +
        local_mapbox_styles(dir_.path()).mid(options.mapbox_styles.size());
    REQUIRE(mapbox_styles.size() ==
            static_cast<qsizetype>(
                mov::view::service_styles(mov::view::BasemapService::mapbox)
                    .count));
    const auto loaded = root_.load_main_window(
        options.real_basemaps
            ? QVariantMap{{QStringLiteral("motion"), false}}
            : QVariantMap{{QStringLiteral("motion"), false},
                          {QStringLiteral("openFreeMapStyles"), styles},
                          {QStringLiteral("mapboxStyles"), mapbox_styles}});
    INFO((loaded ? QString{} : loaded.error()).toStdString());
    REQUIRE(loaded.has_value());
    window_ = *loaded;
    loader_ = window_->findChild<QQuickItem*>(QStringLiteral("mapLoader"));
    REQUIRE(loader_ != nullptr);
    count_new_maps();
    QObject::connect(loader_, &QQuickItem::childrenChanged, window_,
                     [this] { count_new_maps(); });
    if (not bundled_layers()) {
      root_.start_catalogs_when_shown(*window_);
    }
    REQUIRE(
        mov::test::drive_until([this] { return window_->isExposed(); }, 5s));
    // The probes look at the map's centre: clear it of the first-run card
    // and the side panel (closed at first), which the shell lays over the
    // map.
    root_.state().firstRun()->dismiss();
    REQUIRE_FALSE(root_.state().sidePanel()->open());
    // At the start of a Mapbox user, the map waits for the token's read.
    REQUIRE(mov::test::drive_until(
        [this] {
          return window_->findChild<QQuickItem*>(QStringLiteral("mapView")) !=
                 nullptr;
        },
        30s));
    REQUIRE(find_map());
    show_bundled_layers();
    tokens_ = root_.engine().singletonInstance<QObject*>(
        "MetOceanViewer.Design", "Tokens");
    REQUIRE(tokens_ != nullptr);
  }

  // The rig's directory: settings, secrets, the map's caches (map/).
  [[nodiscard]] const std::filesystem::path& dir() const { return dir_.path(); }
  // The maps the window has made so far.
  [[nodiscard]] int maps_made() const { return maps_made_; }
  // Whether a toast whose body starts with `text` has been shown, now or
  // earlier: a warning leaves after 6 s (NotificationListModel::lifetime),
  // which a slow build can spend before the test looks.
  [[nodiscard]] bool toast_said(const char* text) const {
    return std::ranges::any_of(
        toast_bodies_, [start = QString::fromUtf8(text)](const QString& body) {
          return body.startsWith(start);
        });
  }

  [[nodiscard]] mov::app::AppState& state() { return root_.state(); }
  [[nodiscard]] mov::ui::CompositionRoot& root() { return root_; }
  [[nodiscard]] mov::app::StationLayers& layers() {
    return *root_.state().stationLayers();
  }
  [[nodiscard]] QQuickWindow& window() { return *window_; }
  [[nodiscard]] QColor token(const char* name) const {
    return tokens_->property(name).value<QColor>();
  }
  // Tokens.compareSlots: the compared stations' colors, A to F.
  [[nodiscard]] QList<QColor> slot_colors() const {
    return tokens_->property("compareSlots").value<QList<QColor>>();
  }
  // A list of colors of Tokens.
  [[nodiscard]] QList<QColor> colors(const char* name) const {
    return tokens_->property(name).value<QList<QColor>>();
  }
  // As the platform's contrast preference does (Main.qml).
  void set_high_contrast(bool on) {
    REQUIRE(tokens_->setProperty("highContrast", on));
  }

  // Centres the map on `where` at the map's (Qt Location) zoom level.
  void look_at(const QGeoCoordinate& where, double zoom_level) {
    map_->setProperty("zoomLevel", zoom_level);
    map_->setProperty("center", QVariant::fromValue(where));
  }

  // The same, with `where` at `at` of the window.
  void look_at(const QGeoCoordinate& where, double zoom_level, QPointF at) {
    look_at(where, zoom_level);
    const QPointF middle{map_->width() / 2, map_->height() / 2};
    QGeoCoordinate centre;
    REQUIRE(QMetaObject::invokeMethod(
        map_, "toCoordinate", Q_RETURN_ARG(QGeoCoordinate, centre),
        Q_ARG(QPointF, middle * 2 - at), Q_ARG(bool, false)));
    look_at(centre, zoom_level);
  }

  // Where `where` is in the window, in logical pixels.
  [[nodiscard]] QPointF scene_of(const QGeoCoordinate& where) {
    QPointF local;
    REQUIRE(QMetaObject::invokeMethod(
        map_, "fromCoordinate", Q_RETURN_ARG(QPointF, local),
        Q_ARG(QGeoCoordinate, where), Q_ARG(bool, false)));
    return map_->mapToScene(local);
  }

  // Where `where` is in the window, in device pixels.
  [[nodiscard]] QPoint pixel_of(const QGeoCoordinate& where) {
    const QPointF scene = scene_of(where);
    const double ratio = window_->devicePixelRatio();
    return QPoint{static_cast<int>(std::lround(scene.x() * ratio)),
                  static_cast<int>(std::lround(scene.y() * ratio))};
  }

  // A left click at `where` of the window (logical pixels), sent as the
  // platform would send it, without QTest (which turns the event loop).
  void click_at(QPointF where) {
    for (const auto& [type, buttons] :
         {std::pair{QEvent::MouseButtonPress, Qt::MouseButtons{Qt::LeftButton}},
          std::pair{QEvent::MouseButtonRelease, Qt::MouseButtons{}}}) {
      QMouseEvent event(type, where, where, window_->mapToGlobal(where),
                        Qt::LeftButton, buttons, Qt::NoModifier);
      event.setTimestamp(click_time_);
      QCoreApplication::sendEvent(window_, &event);
    }
    // Two clicks are no double click.
    click_time_ += 1000;
  }

  // The part of the map the shell's cards leave free (MapLayout).
  [[nodiscard]] QRectF free_map() const {
    const auto* const shell =
        window_->findChild<QObject*>(QStringLiteral("shell"));
    REQUIRE(shell != nullptr);
    const auto* const layout = shell->property("mapLayout").value<QObject*>();
    REQUIRE(layout != nullptr);
    return layout->property("freeMap").toRectF();
  }

  // The glyphs' and the letters'; at least one.
  [[nodiscard]] QList<mov::ui::GlyphSprite*> sprites() const {
    auto sprites = map_view_->findChildren<mov::ui::GlyphSprite*>();
    REQUIRE(not sprites.isEmpty());
    return sprites;
  }

  // Has the sprites that `sprites_held` kept back written, elsewhere.
  void store_sprites() const {
    for (mov::ui::GlyphSprite* const sprite : sprites()) {
      REQUIRE(sprite->path().isEmpty());
      sprite->setDirectory(
          QString::fromStdString((dir() / "sprites").generic_string()));
    }
  }

  [[nodiscard]] QQuickItem& map() { return *map_; }
  // The StationMap around it.
  [[nodiscard]] QQuickItem& map_view() { return *map_view_; }

  // Waits for the map the window makes again (a switch to or from Mapbox,
  // §5.1), then uses it: whether it came, ready, within 30 s.
  [[nodiscard]] bool wait_for_new_map() {
    const QPointer<QQuickItem> old = map_view_;
    return mov::test::drive_until(
               [this, &old] {
                 auto* const found =
                     window_->findChild<QQuickItem*>(QStringLiteral("mapView"));
                 return old.isNull() and found != nullptr;
               },
               30s) and
           find_map();
  }

  // Waits until a frame satisfies `check` (MapLibre draws asynchronously,
  // and may leave a frame blank, test_main_window.cpp), for at most 30 s.
  // On failure the last frame is saved for a human.
  bool wait_for_frame(const std::function<bool(const QImage&)>& check,
                      const char* failure_name) {
    QImage last;
    const bool met = mov::test::drive_until(
        [&] {
          last = window_->grabWindow();
          return check(last);
        },
        30s);
    if (not met) {
      UNSCOPED_INFO("frame saved to "
                    << save(last, failure_name).toStdString());
    }
    return met;
  }

  // Draws the window `n` times with no event loop between, so at most the
  // first draws the map: the map's request for its next frame waits in this
  // thread's queue meanwhile. As an animation elsewhere in the window does
  // when its frames fall between the map's. The platform's update request is
  // sent directly; QQuickWindow::update() would merge with the map's.
  void draw_window(int n) {
    for (int i = 0; i < n; ++i) {
      QEvent request{QEvent::UpdateRequest};
      QCoreApplication::sendEvent(window_, &request);
    }
  }

  // Waits until the frames have stopped changing for 1.5 s, for at most
  // `timeout`; whether they did.
  bool wait_for_settled_frames(std::chrono::milliseconds timeout) {
    QImage last;
    QElapsedTimer unchanged;
    unchanged.start();
    return mov::test::drive_until(
        [&] {
          QImage frame = window_->grabWindow();
          if (frame != last) {
            last = std::move(frame);
            unchanged.restart();
            return false;
          }
          return unchanged.durationElapsed() >= 1500ms;
        },
        timeout);
  }

  // Saves `frame` as MOV_SCREENSHOT_DIR/<name>; its path.
  static QString save(const QImage& frame, const char* name) {
    const QDir dir{QStringLiteral(MOV_SCREENSHOT_DIR)};
    REQUIRE(dir.mkpath(QStringLiteral(".")));
    const QString path = dir.filePath(QString::fromUtf8(name));
    REQUIRE(frame.save(path));
    return path;
  }

 private:
  void record_toasts() {
    const mov::app::NotificationListModel* const toasts =
        root_.state().notifications();
    QObject::connect(
        toasts, &QAbstractItemModel::rowsInserted, toasts,
        [this, toasts](const QModelIndex& /*parent*/, int first, int last) {
          for (int row = first; row <= last; ++row) {
            toast_bodies_.push_back(
                toasts
                    ->data(toasts->index(row, 0),
                           mov::app::NotificationListModel::BodyRole)
                    .toString());
          }
        });
  }

  // Installs the bundled layers, or waits for the first rig's load of them.
  void show_bundled_layers() {
    mov::app::StationLayers& layers = this->layers();
    if (const std::optional<BundledLayers>& loaded = bundled_layers()) {
      layers.install<mov::core::provider::Coops>(loaded->coops);
      layers.install<mov::core::provider::Usgs>(loaded->usgs);
      layers.install<mov::core::provider::Ndbc>(loaded->ndbc);
      return;
    }
    REQUIRE(mov::test::drive_until(
        [&layers] {
          return layers.layer<mov::core::provider::Coops>() and
                 layers.layer<mov::core::provider::Usgs>() and
                 layers.layer<mov::core::provider::Ndbc>();
        },
        60s));
    bundled_layers() = {
        .coops = layers.layer<mov::core::provider::Coops>(),
        .usgs = layers.layer<mov::core::provider::Usgs>(),
        .ndbc = layers.layer<mov::core::provider::Ndbc>(),
    };
  }

  void count_new_maps() {
    for (QQuickItem* const child : loader_->childItems()) {
      if (not child->property("movCounted").toBool()) {
        child->setProperty("movCounted", true);
        ++maps_made_;
      }
    }
  }

  // Finds the map, and waits until it is ready.
  [[nodiscard]] bool find_map() {
    map_view_ = window_->findChild<QQuickItem*>(QStringLiteral("mapView"));
    if (map_view_ == nullptr) {
      return false;
    }
    map_ = map_view_->property("map").value<QQuickItem*>();
    return map_ != nullptr and
           mov::test::drive_until(
               [this] { return map_->property("mapReady").toBool(); }, 30s);
  }

  [[nodiscard]] static mov::app::AppServicesOptions root_options(
      const mov::test::ScratchDir& dir, const MapRigOptions& rig) {
    auto options = mov::app::AppServicesOptions::in_directory(dir.path());
    options.transport = [answer = rig.answer] {
      return std::make_unique<mov::test::providers::FakeTransport>(answer);
    };
    if (rig.stored_mapbox_token) {
      // As an earlier session left them: the owner-only file of a store
      // without a keychain (SecretStoreOptions::files_only), and the pick.
      std::filesystem::create_directories(dir.path() / "secrets");
      REQUIRE(mov::io::write_key_file(dir.path() / "secrets" / "mapbox-token",
                                      *rig.stored_mapbox_token));
      std::ofstream{dir.path() / "settings.ini"}
          << "[map]\nbasemap="
          << mov::view::info(rig.stored_basemap).setting_value << '\n';
    }
    if (rig.sprites_held) {
      // A file where their directory would be.
      std::filesystem::create_directories(options.map_cache_dir);
      std::ofstream{options.map_cache_dir / "sprites"} << "held";
    }
    return options;
  }

  mov::test::ScratchDir dir_;
  // Before root_: its toasts are recorded here until it is gone.
  std::vector<QString> toast_bodies_;
  mov::ui::CompositionRoot root_;
  mov::test::QmlWarnings warnings_;
  QQuickWindow* window_ = nullptr;
  QQuickItem* loader_ = nullptr;
  // The maps the loader has made, each marked once seen.
  int maps_made_ = 0;
  // The loader's map; null once a switch of service destroys it.
  QPointer<QQuickItem> map_view_;
  QQuickItem* map_ = nullptr;
  QObject* tokens_ = nullptr;
  // The next click's, in milliseconds.
  quint64 click_time_ = 1000;
};

// Every type: markers of all four layers.
const TypeSet every_type{
    StationType::coops_water_level, StationType::coops_met,
    StationType::coops_air_gap,     StationType::coops_predictions,
    StationType::usgs_stream,       StationType::ndbc_buoy,
    StationType::ndbc_fixed};

// The map's zoom level (Qt Location's; MapLibre's style zoom is one less)
// where markers are dots with no glyph, and where the glyph shows.
constexpr double dot_zoom = 9;     // style zoom 8: radius 5 px
constexpr double glyph_zoom = 13;  // style zoom 12: radius 11 px
constexpr int dot_half = 3;        // inside the 4 px fill
constexpr int glyph_half = 5;      // inside the 13 px glyph and the 9 px fill
constexpr double clearance_m = 20'000;

// Whether a glyph's light pixels are on the marker at `centre`, and its `fill`
// around them (inside its radius of 9).
[[nodiscard]] bool glyph_on_marker(const QImage& frame, QPoint centre,
                                   const QColor& fill) {
  return count_lighter(frame, centre, glyph_half, fill, 150) >= 12 and
         count_near(frame, centre, glyph_half, fill) >= 12;
}

}  // namespace

TEST_CASE("The catalogs' markers are drawn in the tokens' colors",
          "[map-layers]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  rig.layers().set_shown(every_type);

  const std::vector<Feature> coops =
      features_of(rig.layers().source<mov::core::provider::Coops>().geoJson());
  const std::vector<Feature> usgs =
      features_of(rig.layers().source<mov::core::provider::Usgs>().geoJson());
  const std::vector<Feature> ndbc =
      features_of(rig.layers().source<mov::core::provider::Ndbc>().geoJson());
  REQUIRE_FALSE(coops.empty());
  REQUIRE_FALSE(usgs.empty());
  REQUIRE_FALSE(ndbc.empty());
  std::vector<Feature> everyone = coops;
  everyone.insert(everyone.end(), usgs.begin(), usgs.end());
  everyone.insert(everyone.end(), ndbc.begin(), ndbc.end());

  // A USGS site that is current: no "active": false, so not faded.
  const auto current_stream = [](const Feature& f) {
    return f.active and f.types == QStringList{QStringLiteral("usgs.stream")};
  };
  const auto alone = [&everyone](
                         const std::vector<Feature>& candidates,
                         const std::function<bool(const Feature&)>& wanted) {
    const std::optional<QGeoCoordinate> found =
        isolated(candidates, wanted, everyone, clearance_m);
    REQUIRE(found.has_value());
    return found.value_or(QGeoCoordinate{});
  };
  const QGeoCoordinate gauge = alone(coops, has("noaa_coops.water_level"));
  const QGeoCoordinate buoy = alone(ndbc, has("ndbc.buoy"));

  // A filled marker of `colour` at `where`, on `background`.
  const auto marker_shows =
      [&rig](const QGeoCoordinate& where, const QColor& colour,
             const QColor& background, const char* failure_name) {
        rig.look_at(where, dot_zoom);
        return rig.wait_for_frame(
            [&](const QImage& frame) {
              const QPoint centre = rig.pixel_of(where);
              return near_colour(frame.pixelColor(centre), colour) and
                     count_near(frame, centre, dot_half, colour) >= 9 and
                     near_colour(frame.pixelColor(centre + QPoint{12, 0}),
                                 background);
            },
            failure_name);
      };
  // A CO-OPS gauge 25 to 80 km from `where`: in the same view at the dot
  // zoom, apart from its marker.
  const auto witness_for = [&coops](const QGeoCoordinate& where) {
    const auto found = std::ranges::find_if(coops, [&](const Feature& f) {
      const double d = f.where.distanceTo(where);
      return has("noaa_coops.water_level")(f) and d > 25'000 and d < 80'000;
    });
    return found == coops.end() ? std::optional<QGeoCoordinate>{}
                                : std::optional{found->where};
  };
  // Only the background around `where`, in a frame that shows the CO-OPS
  // gauge `witness` near it: a frame drawn before the station layers are
  // laid out, or a blank one, does not pass.
  const auto nothing_shows =
      [&rig](const QGeoCoordinate& where, const QGeoCoordinate& witness,
             const QColor& background, const char* failure_name) {
        rig.look_at(where, dot_zoom);
        const QColor gauge_colour = rig.token("coops");
        return rig.wait_for_frame(
            [&](const QImage& frame) {
              const QPoint centre = rig.pixel_of(where);
              const QPoint seen = rig.pixel_of(witness);
              return count_near(frame, centre, dot_half + 2, background) ==
                         (2 * (dot_half + 2) + 1) * (2 * (dot_half + 2) + 1) and
                     frame.rect().contains(seen) and
                     near_colour(frame.pixelColor(seen), gauge_colour);
            },
            failure_name);
      };

  // The prediction station and the USGS site a type switch hides: each
  // alone, with a CO-OPS gauge near enough to witness the frame.
  const auto with_witness =
      [&witness_for](const std::function<bool(const Feature&)>& wanted) {
        return [&witness_for, wanted](const Feature& f) {
          return wanted(f) and witness_for(f.where).has_value();
        };
      };
  const QGeoCoordinate prediction =
      alone(coops, with_witness(only("noaa_coops.predictions")));
  const QGeoCoordinate stream = alone(usgs, with_witness(current_stream));
  const QGeoCoordinate prediction_witness =
      witness_for(prediction).value_or(QGeoCoordinate{});
  const QGeoCoordinate stream_witness =
      witness_for(stream).value_or(QGeoCoordinate{});

  SECTION("each provider in its color, on the theme's basemap") {
    CHECK(marker_shows(gauge, rig.token("coops"), light_background,
                       "markers-coops.png"));
    CHECK(marker_shows(stream, rig.token("usgs"), light_background,
                       "markers-usgs.png"));
    CHECK(marker_shows(buoy, rig.token("ndbc"), light_background,
                       "markers-ndbc.png"));
  }

  SECTION("a marker is as big as pick takes it to be") {
    // Style zoom 12: radius 11 (view::marker_radius), stroke included.
    rig.look_at(buoy, glyph_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          const QPoint centre = rig.pixel_of(buoy);
          const auto background_at = [&](QPoint offset) {
            return frame.rect().contains(centre + offset) and
                   near_colour(frame.pixelColor(centre + offset),
                               light_background);
          };
          const auto marker_at = [&](QPoint offset) {
            return frame.rect().contains(centre + offset) and
                   not near_colour(frame.pixelColor(centre + offset),
                                   light_background, 20);
          };
          // 22 px across: drawn 9 px out from the centre, the basemap from
          // 13 (the pixels between are the antialiased edge, and the
          // centre may be half a pixel off).
          return marker_at({9, 0}) and marker_at({-9, 0}) and
                 marker_at({0, 9}) and marker_at({0, -9}) and
                 background_at({13, 0}) and background_at({-13, 0}) and
                 background_at({0, 13}) and background_at({0, -13});
        },
        "marker-size.png"));
  }

  SECTION("a CO-OPS gauge is drawn over a USGS site") {
    // A gauge with a current USGS site within 500 m (4 px discs at the dot
    // zoom, about a pixel apart), and nothing else within 5 km.
    std::optional<std::pair<QGeoCoordinate, QGeoCoordinate>> pair;
    for (const Feature& gauge_feature : coops) {
      if (not has("noaa_coops.water_level")(gauge_feature)) {
        continue;
      }
      const auto partner = std::ranges::find_if(usgs, [&](const Feature& site) {
        return current_stream(site) and
               site.where.distanceTo(gauge_feature.where) < 500;
      });
      if (partner == usgs.end()) {
        continue;
      }
      const bool apart = std::ranges::none_of(everyone, [&](const Feature& f) {
        return f.where != gauge_feature.where and f.where != partner->where and
               f.where.distanceTo(gauge_feature.where) < 5'000;
      });
      if (apart) {
        pair = std::pair{gauge_feature.where, partner->where};
        break;
      }
    }
    REQUIRE(pair.has_value());
    const auto [top, below] =
        pair.value_or(std::pair<QGeoCoordinate, QGeoCoordinate>{});
    const QColor coops_colour = rig.token("coops");
    rig.look_at(below, dot_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          // At the USGS site's centre, the CO-OPS fill: its layer is on
          // top, as pick ranks it.
          return near_colour(frame.pixelColor(rig.pixel_of(below)),
                             coops_colour) and
                 near_colour(frame.pixelColor(rig.pixel_of(top)), coops_colour);
        },
        "overlap-coops-over-usgs.png"));
  }

  SECTION("a prediction station is a ring") {
    const QColor ring = rig.token("coops");
    rig.look_at(prediction, dot_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          const QPoint centre = rig.pixel_of(prediction);
          // Hollow: the basemap in the middle, the ring around it.
          return near_colour(frame.pixelColor(centre), light_background) and
                 count_near(frame, centre, dot_half + 1, ring) >= 4;
        },
        "markers-prediction.png"));
  }

  SECTION("a type switched off takes its markers away") {
    rig.layers().set_shown(every_type - TypeSet{StationType::usgs_stream});
    CHECK(nothing_shows(stream, stream_witness, light_background,
                        "switch-usgs-off.png"));
    // The other layers are untouched.
    CHECK(marker_shows(buoy, rig.token("ndbc"), light_background,
                       "switch-ndbc-stays.png"));

    rig.layers().set_shown(every_type -
                           TypeSet{StationType::coops_predictions});
    CHECK(marker_shows(stream, rig.token("usgs"), light_background,
                       "switch-usgs-on.png"));
    CHECK(nothing_shows(prediction, prediction_witness, light_background,
                        "switch-predictions-off.png"));
  }

  SECTION("from the glyph zoom, the provider's glyph sits on the marker") {
    const QColor fill = rig.token("ndbc");
    rig.look_at(buoy, glyph_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          return glyph_on_marker(frame, rig.pixel_of(buoy), fill);
        },
        "glyph-ndbc.png"));
    // Below it, none: the middle of the dot is the fill only.
    rig.look_at(buoy, dot_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          const QPoint centre = rig.pixel_of(buoy);
          return count_near(frame, centre, 1, fill) == 9 and
                 count_lighter(frame, centre, 1, fill, 150) == 0;
        },
        "glyph-ndbc-below.png"));
  }

  SECTION("the basemap and the markers follow the theme") {
    rig.state().appearance()->setTheme(mov::app::Appearance::Theme::Dark);
    CHECK(rig.token("coops") != QColor{});
    CHECK(marker_shows(stream, rig.token("usgs"), dark_background,
                       "theme-dark.png"));
    CHECK(marker_shows(gauge, rig.token("coops"), dark_background,
                       "theme-dark-coops.png"));

    // The user's basemap holds whatever the theme.
    rig.state().mapSettings()->choose(mov::view::Basemap::liberty);
    CHECK(marker_shows(stream, rig.token("usgs"), liberty_background,
                       "basemap-liberty.png"));
    rig.state().appearance()->setTheme(mov::app::Appearance::Theme::Light);
    CHECK(marker_shows(stream, rig.token("usgs"), liberty_background,
                       "basemap-liberty-light.png"));

    // Following the theme again.
    rig.state().mapSettings()->choose(std::nullopt);
    CHECK(marker_shows(stream, rig.token("usgs"), light_background,
                       "basemap-follows.png"));
  }

  SECTION("to Mapbox and back, the camera and the markers stay") {
    // Where the map is before each switch; the new map must open there,
    // with no look_at between.
    const auto opens_where = [&rig](const QGeoCoordinate& where,
                                    double zoom_level) {
      const auto center = rig.map().property("center").value<QGeoCoordinate>();
      CHECK(center.distanceTo(where) < 1.0);
      CHECK(std::abs(rig.map().property("zoomLevel").toDouble() - zoom_level) <
            1e-9);
    };
    // What the new map must keep: a project layer (G13), a selected
    // station and its label, and the keyboard focus.
    mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
    rig.state().addData()->addFiles(
        {QUrl::fromLocalFile(QString::fromStdU16String(
            mov::test::fixture("io/imeds/msl_small.imeds").u16string()))});
    REQUIRE(mov::test::drive_until([&] { return projects.count() == 1; }, 30s));
    const QGeoCoordinate project_station{39.355, -74.4183};
    const QColor project_ring{QStringLiteral("#c82a70")};  // projectPalette[0]
    const auto project_draws = [&](const char* name) {
      rig.look_at(project_station, dot_zoom);
      return rig.wait_for_frame(
          [&](const QImage& frame) {
            return count_near(frame, rig.pixel_of(project_station), 7,
                              project_ring, 12) >= 8;
          },
          name);
    };
    REQUIRE(project_draws("mapbox-project-before.png"));
    rig.look_at(buoy, dot_zoom);
    REQUIRE(marker_shows(buoy, rig.token("ndbc"), light_background,
                         "mapbox-select-before.png"));
    rig.click_at(rig.scene_of(buoy));
    REQUIRE(rig.state().selection()->active());
    // The label beside the selected station, on whichever map shows.
    const auto label_beside = [&rig, &buoy] {
      auto* const label =
          rig.window().findChild<QQuickItem*>(QStringLiteral("selectionLabel"));
      if (label == nullptr or not label->isVisible()) {
        return false;
      }
      const QPointF left = label->mapToScene(QPointF{0, label->height() / 2});
      return left.x() > rig.scene_of(buoy).x() + 10 and
             std::abs(left.y() - rig.scene_of(buoy).y()) < 2;
    };
    REQUIRE(mov::test::drive_until(label_beside, 10s));
    rig.map_view().forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(rig.map_view().hasActiveFocus());

    rig.look_at(gauge, dot_zoom);
    REQUIRE(marker_shows(gauge, rig.token("coops"), light_background,
                         "mapbox-before.png"));

    // The token from the SecretStore (a file here; the offline check
    // leaves it unverified, so usable), then Mapbox.
    mov::app::MapboxSetting& mapbox = *rig.state().mapbox();
    REQUIRE(mapbox.save(QStringLiteral("pk.test-token")));
    REQUIRE(
        mov::test::drive_until([&mapbox] { return not mapbox.busy(); }, 10s));
    REQUIRE(mapbox.usable().has_value());
    rig.state().mapSettings()->choose(mov::view::Basemap::mapbox);
    REQUIRE(rig.wait_for_new_map());
    opens_where(gauge, dot_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          const QPoint centre = rig.pixel_of(gauge);
          return near_colour(frame.pixelColor(centre), rig.token("coops")) and
                 near_colour(frame.pixelColor(centre + QPoint{12, 0}),
                             mapbox_light_background);
        },
        "mapbox-light.png"));
    auto* const logo =
        rig.window().findChild<QQuickItem*>(QStringLiteral("attributionLogo"));
    REQUIRE(logo != nullptr);
    CHECK(logo->isVisible());
    CHECK(rig.map_view().hasActiveFocus());
    CHECK(project_draws("mapbox-project.png"));

    // Panned on Mapbox, then back to the theme's OpenFreeMap basemap.
    rig.look_at(buoy, dot_zoom);
    CHECK(mov::test::drive_until(label_beside, 10s));
    REQUIRE(mov::test::drive_until(
        [&rig, &buoy] {
          const mov::app::GeoPoint at =
              rig.state().mapCamera()->openingCenter();
          return QGeoCoordinate{at.lat, at.lon}.distanceTo(buoy) < 1.0;
        },
        10s));
    rig.state().mapSettings()->choose(std::nullopt);
    REQUIRE(rig.wait_for_new_map());
    opens_where(buoy, dot_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          const QPoint centre = rig.pixel_of(buoy);
          return near_colour(frame.pixelColor(centre), rig.token("ndbc")) and
                 near_colour(frame.pixelColor(centre + QPoint{12, 0}),
                             light_background);
        },
        "mapbox-back.png"));
    CHECK_FALSE(logo->isVisible());
    CHECK(mov::test::drive_until(label_beside, 10s));
    CHECK(rig.map_view().hasActiveFocus());
    CHECK(project_draws("mapbox-project-back.png"));
  }
}

namespace {
namespace imagery {

// Whether the frame's left half, clear of the cards and controls, has the
// tile's water, woods and clouds.
[[nodiscard]] bool shows(const QImage& frame) {
  int water = 0;
  int woods = 0;
  int clouds = 0;
  for (int y = frame.height() / 4; y < frame.height() * 3 / 4; y += 5) {
    for (int x = frame.width() / 8; x < frame.width() / 2; x += 5) {
      const QColor c = frame.pixelColor(x, y);
      water += c.blue() > c.green() + 25 and c.green() > c.red() ? 1 : 0;
      woods += c.green() > c.blue() + 10 and c.green() > c.red() + 5 ? 1 : 0;
      clouds += near_colour(c, QColor{252, 252, 252}, 4) ? 1 : 0;
    }
  }
  constexpr int least = 40;
  return water > least and woods > least and clouds > least;
}

// The texts of the attribution's links, in order.
[[nodiscard]] QStringList attribution_of(QQuickItem& attribution) {
  QStringList texts;
  const auto visit = [&texts](const auto& self, QQuickItem& item) -> void {
    if (item.objectName() == QLatin1String("attributionLink")) {
      texts.append(item.property("text").toString());
    }
    for (QQuickItem* const child : item.childItems()) {
      self(self, *child);
    }
  };
  visit(visit, attribution);
  return texts;
}

}  // namespace imagery

namespace startup {

using mov::providers::test::LocalHttpServer;
using mov::providers::test::ReceivedRequest;
using mov::providers::test::ServerReply;

const char* const stored_token = "pk.eyJ1Ijoic3RhcnQifQ.test";

// Mapbox's answers to the token check: its style, or its own refusal.
ServerReply accepts(const ReceivedRequest& /*request*/) {
  return ServerReply{.status = 200,
                     .headers = {{QByteArrayLiteral("Content-Type"),
                                  QByteArrayLiteral("application/json")}},
                     .body = QByteArrayLiteral("{}")};
}
ServerReply refuses(const ReceivedRequest& /*request*/) {
  return ServerReply{
      .status = 401,
      .headers = {{QByteArrayLiteral("Content-Type"),
                   QByteArrayLiteral("application/json; charset=utf-8")}},
      .body =
          QByteArrayLiteral(R"({"message":"Not Authorized - Invalid Token"})")};
}

// A port nobody listens on (yet).
quint16 closed_port() { return LocalHttpServer{accepts}.port(); }

mov::ui::MapboxApi api_at(quint16 port) {
  return mov::ui::MapboxApi{
      .base = QUrl{QStringLiteral("http://127.0.0.1:%1").arg(port)},
      .deadline = 5s};
}

// The tile cache's database, which the Mapbox map must never write.
std::filesystem::path tile_db(const MapRig& rig) {
  return rig.dir() / "map" / "maplibre" / "maplibre.db";
}

// What the setting says, for a failed wait.
std::string said(const mov::app::MapboxSetting& setting) {
  return std::format("state {}, busy {}: {}", static_cast<int>(setting.state()),
                     setting.busy(), setting.message().toStdString());
}

}  // namespace startup
}  // namespace

// Decision 117: a Mapbox user's start makes the Mapbox map at once from the
// stored token, while Mapbox is asked; one map, and no tile on disk.
// MapLibre lays a tile's symbols out without an image it does not have, and
// not again when the image comes: on a busy machine the pool wrote a sprite
// after the map had come to its marker, which then stayed without its glyph.
TEST_CASE("A sprite that comes after its tile is drawn all the same",
          "[map-layers]") {
  mov::test::require_maplibre_provider();
  MapRig rig{{.sprites_held = true}};
  rig.layers().set_shown(every_type);
  const std::vector<Feature> ndbc =
      features_of(rig.layers().source<mov::core::provider::Ndbc>().geoJson());
  const std::optional<QGeoCoordinate> found =
      isolated(ndbc, has("ndbc.buoy"), ndbc, clearance_m);
  REQUIRE(found.has_value());
  const QGeoCoordinate buoy = found.value_or(QGeoCoordinate{});
  const QColor fill = rig.token("ndbc");

  rig.look_at(buoy, glyph_zoom);
  REQUIRE(rig.wait_for_frame(
      [&](const QImage& frame) {
        return near_colour(frame.pixelColor(rig.pixel_of(buoy)), fill);
      },
      "sprite-late-marker.png"));
  REQUIRE(rig.wait_for_settled_frames(30s));
  REQUIRE_FALSE(
      glyph_on_marker(rig.window().grabWindow(), rig.pixel_of(buoy), fill));

  rig.store_sprites();
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return glyph_on_marker(frame, rig.pixel_of(buoy), fill);
      },
      "sprite-late.png"));
}

// The plugin draws the map at the window's ratio.
TEST_CASE("The map's sprites have the window's pixels, not the screen's",
          "[map-layers]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  mov::test::set_window_ratio(rig.window(), 1.5);
  CHECK(std::ranges::all_of(rig.sprites(), [](const auto* sprite) {
    return sprite->devicePixelRatio() == 1.5;
  }));
}

TEST_CASE("A start with a stored Mapbox token makes one map, Mapbox's",
          "[map-layers][mapbox-start]") {
  mov::test::require_maplibre_provider();
  const mov::test::MessageCapture messages;
  const startup::LocalHttpServer mapbox{startup::accepts};
  MapRig rig{{.mapbox_check = startup::api_at(mapbox.port()),
              .stored_mapbox_token = startup::stored_token}};
  mov::app::MapboxSetting& setting = *rig.state().mapbox();
  const bool answered = mov::test::drive_until(
      [&] {
        return setting.state() == mov::app::MapboxSetting::State::Accepted;
      },
      30s);
  INFO(startup::said(setting));
  REQUIRE(answered);
  CHECK(rig.state().mapSettings()->service() ==
        mov::app::MapSettings::Service::Mapbox);
  REQUIRE(mapbox.requests().size() == 1);
  // Panned and drawn, with a station: still the one map, and nothing in the
  // disk cache.
  rig.layers().set_shown(every_type);
  const std::vector<Feature> coops =
      features_of(rig.layers().source<mov::core::provider::Coops>().geoJson());
  const std::optional<QGeoCoordinate> found =
      isolated(coops, has("noaa_coops.water_level"), coops, clearance_m);
  REQUIRE(found.has_value());
  const QGeoCoordinate gauge = found.value_or(QGeoCoordinate{});
  rig.look_at(gauge, dot_zoom);
  const auto drawn = [&](const QImage& frame) {
    const QPoint centre = rig.pixel_of(gauge);
    return near_colour(frame.pixelColor(centre), rig.token("coops")) and
           near_colour(frame.pixelColor(centre + QPoint{12, 0}),
                       mapbox_light_background);
  };
  CHECK(rig.wait_for_frame(drawn, "mapbox-start.png"));
  CHECK(rig.maps_made() == 1);
  CHECK_FALSE(std::filesystem::exists(startup::tile_db(rig)));
  CHECK_FALSE(messages.any_contains(startup::stored_token));
}

// A start on another of Mapbox's styles asks for that one and no other, so
// that none is counted on the user's account for nothing.
TEST_CASE("A start on Mapbox Satellite asks for that style only",
          "[map-layers][mapbox-start][mapbox-styles]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir styles_dir;
  // "/0" to "/5": the style's place in its service's order.
  QByteArrayList bodies;
  for (const QString& url : local_mapbox_styles(styles_dir.path())) {
    QFile file{QUrl{url}.toLocalFile()};
    REQUIRE(file.open(QIODevice::ReadOnly));
    bodies.append(file.readAll());
  }
  const startup::LocalHttpServer server{
      [&bodies](const startup::ReceivedRequest& request) {
        return startup::ServerReply{
            .headers = {{"Content-Type", "application/json"}},
            .body = bodies.value(request.target.mid(1).toInt())};
      }};
  QStringList urls;
  for (qsizetype i = 0; i < bodies.size(); ++i) {
    urls.append(server.url(QByteArray{"/"} + QByteArray::number(i)).toString());
  }
  MapRig rig{{.mapbox_styles = urls,
              .stored_mapbox_token = startup::stored_token,
              .stored_basemap = mov::view::Basemap::mapbox_satellite}};
  CHECK(rig.wait_for_frame(imagery::shows, "satellite-start.png"));
  CHECK(rig.maps_made() == 1);
  REQUIRE_FALSE(server.requests().empty());
  CHECK(std::ranges::all_of(server.requests(), [](const auto& request) {
    return request.target == "/4";
  }));
  CHECK_FALSE(std::filesystem::exists(startup::tile_db(rig)));
}

// Mapbox not reached at the start: OpenFreeMap (its cached tiles) and a
// toast, then Mapbox once it answers.
TEST_CASE("A start offline shows OpenFreeMap, then Mapbox when it answers",
          "[map-layers][mapbox-start]") {
  mov::test::require_maplibre_provider();
  const mov::test::MessageCapture messages;
  const quint16 port = startup::closed_port();
  MapRig rig{{.mapbox_check = startup::api_at(port),
              .stored_mapbox_token = startup::stored_token}};
  mov::app::MapboxSetting& setting = *rig.state().mapbox();
  const mov::app::MapSettings& settings = *rig.state().mapSettings();
  const bool answered = mov::test::drive_until(
      [&] {
        return setting.state() == mov::app::MapboxSetting::State::Unreachable;
      },
      30s);
  INFO(startup::said(setting));
  REQUIRE(answered);
  // Mapbox's map at once, then OpenFreeMap's.
  REQUIRE(mov::test::drive_until([&] { return rig.maps_made() == 2; }, 30s));
  CHECK(settings.service() == mov::app::MapSettings::Service::OpenFreeMap);
  CHECK(settings.fallback());
  CHECK(rig.toast_said("Mapbox cannot be reached."));

  // Mapbox answers again; the network's return (or the retry) asks it.
  const startup::LocalHttpServer mapbox{startup::accepts, port};
  setting.recheck();
  REQUIRE(mov::test::drive_until(
      [&] {
        return setting.state() == mov::app::MapboxSetting::State::Accepted;
      },
      30s));
  REQUIRE(mov::test::drive_until([&] { return rig.maps_made() == 3; }, 30s));
  CHECK(settings.service() == mov::app::MapSettings::Service::Mapbox);
  CHECK_FALSE(messages.any_contains(startup::stored_token));
}

// Decision 148: from one Mapbox style to another the map stays, and Mapbox is
// not asked about the token again; the raster style's marks are drawn for
// imagery, in both themes.
TEST_CASE("One map shows each of Mapbox's styles in turn",
          "[map-layers][mapbox-styles]") {
  mov::test::require_maplibre_provider();
  const startup::LocalHttpServer mapbox{startup::accepts};
  MapRig rig{{.mapbox_check = startup::api_at(mapbox.port()),
              .stored_mapbox_token = startup::stored_token}};
  rig.layers().set_shown(every_type);
  mov::app::MapSettings& settings = *rig.state().mapSettings();
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.state().mapbox()->state() ==
               mov::app::MapboxSetting::State::Accepted;
      },
      30s));
  const std::size_t asked = mapbox.requests().size();
  const std::vector<Feature> coops =
      features_of(rig.layers().source<mov::core::provider::Coops>().geoJson());
  const QGeoCoordinate gauge = mov::test::must(
      isolated(coops, has("noaa_coops.water_level"), coops, clearance_m));
  const QColor fill = rig.token("coops");
  rig.look_at(gauge, dot_zoom);
  const auto shows_gauge_on = [&](const QColor& ground, const char* name) {
    return rig.wait_for_frame(
        [&](const QImage& frame) {
          const QPoint centre = rig.pixel_of(gauge);
          return near_colour(frame.pixelColor(centre), fill) and
                 near_colour(frame.pixelColor(centre + QPoint{12, 0}), ground);
        },
        name);
  };
  auto* const attribution =
      rig.window().findChild<QQuickItem*>(QStringLiteral("attribution"));
  REQUIRE(attribution != nullptr);
  // On the map's controls, clear of the first button's glyph.
  const auto corner_of_controls = [&rig] {
    auto* const button =
        rig.window().findChild<QQuickItem*>(QStringLiteral("basemapButton"));
    REQUIRE(button != nullptr);
    const QPointF at = button->mapToScene({3, button->height() / 2});
    return (at * rig.window().devicePixelRatio()).toPoint();
  };
  const QStringList street_links{QStringLiteral("© Mapbox"),
                                 QStringLiteral("© OpenStreetMap"),
                                 QStringLiteral("Improve this map")};
  const QStringList satellite_links{
      QStringLiteral("© Mapbox"), QStringLiteral("© OpenStreetMap"),
      QStringLiteral("© Maxar"), QStringLiteral("Improve this map")};

  CHECK(shows_gauge_on(mapbox_light_background, "styles-light.png"));
  settings.choose(mov::view::Basemap::mapbox_streets);
  CHECK(shows_gauge_on(mapbox_streets_background, "styles-streets.png"));
  settings.choose(mov::view::Basemap::mapbox_outdoors);
  CHECK(shows_gauge_on(mapbox_outdoors_background, "styles-outdoors.png"));
  CHECK(imagery::attribution_of(*attribution) == street_links);

  // From a vector style to a raster one; then the labels alone (decision
  // 162): the camera stays.
  settings.chooseIndex(mov::app::MapSettings::satelliteRow());
  CHECK(settings.shown() == mov::view::Basemap::mapbox_satellite_streets);
  for (const auto basemap : {mov::view::Basemap::mapbox_satellite,
                             mov::view::Basemap::mapbox_satellite_streets}) {
    INFO(mov::view::info(basemap).setting_value);
    const bool roads = basemap == mov::view::Basemap::mapbox_satellite_streets;
    const auto centre = rig.map().property("center").value<QGeoCoordinate>();
    settings.setSatelliteLabels(roads);
    CHECK(settings.shown() == basemap);
    CHECK(rig.map().property("center").value<QGeoCoordinate>() == centre);
    for (const auto theme : {mov::app::Appearance::Theme::Light,
                             mov::app::Appearance::Theme::Dark}) {
      rig.state().appearance()->setTheme(theme);
      const QColor surface = rig.token("surfaceSolid");
      CHECK(rig.wait_for_frame(
          [&](const QImage& frame) {
            // The theme is the frame's: its color in a button's corner. The
            // marker is the light theme's in both.
            return near_colour(frame.pixelColor(corner_of_controls()),
                               surface) and
                   imagery::shows(frame) and
                   near_colour(frame.pixelColor(rig.pixel_of(gauge)), fill);
          },
          "styles-satellite.png"));
    }
    // The road of write_satellite_style, white across the window.
    rig.look_at(QGeoCoordinate{30.0, gauge.longitude()}, dot_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          const int y = rig.pixel_of({30.0, gauge.longitude()}).y();
          const auto white = std::ranges::count_if(
              std::views::iota(frame.width() / 8, frame.width() / 2),
              [&](int x) {
                return near_colour(frame.pixelColor(x, y), Qt::white, 1);
              });
          const bool road = white > frame.width() / 4;
          return imagery::shows(frame) and road == roads;
        },
        "styles-road.png"));
    rig.look_at(gauge, dot_zoom);
    CHECK(imagery::attribution_of(*attribution) == satellite_links);
    CHECK(rig.window()
              .findChild<QQuickItem*>(QStringLiteral("attributionLogo"))
              ->isVisible());
    rig.state().appearance()->setTheme(mov::app::Appearance::Theme::Light);
  }
  // And back.
  settings.choose(mov::view::Basemap::mapbox_streets);
  CHECK(shows_gauge_on(mapbox_streets_background, "styles-streets-again.png"));
  CHECK(rig.maps_made() == 1);
  CHECK(mapbox.requests().size() == asked);
}

// The longest attribution, in the least window, with the scale bar beside it,
// under Data and Details or not.
TEST_CASE("The satellite styles' attribution fits the least window",
          "[map-layers][mapbox-styles]") {
  mov::test::require_maplibre_provider();
  MapRig rig{{.stored_mapbox_token = startup::stored_token,
              .stored_basemap = mov::view::Basemap::mapbox_satellite}};
  rig.window().resize(960, 600);
  REQUIRE(
      mov::test::drive_until([&] { return rig.map().height() == 600; }, 5s));
  const auto item = [&rig](const char* name) {
    auto* const found =
        rig.window().findChild<QQuickItem*>(QString::fromUtf8(name));
    REQUIRE(found != nullptr);
    return found;
  };
  for (const bool cards : {false, true}) {
    INFO("cards " << cards);
    if (cards) {
      rig.state().sidePanel()->setOpen(true);
      const auto pensacola =
          mov::core::StationId<mov::core::provider::Coops>::make("8729840");
      REQUIRE(pensacola.has_value());
      rig.state().selection()->select(
          mov::view::CatalogRef<mov::core::provider::Coops>{.id = *pensacola});
      REQUIRE(mov::test::drive_until(
          [&] { return item("detailsFrame")->isVisible(); }, 10s));
    }
    REQUIRE(rig.wait_for_settled_frames(20s));
    const QRectF strip = mov::test::scene_rect(*item("attribution"));
    CHECK(QRectF{0, 0, 960, 600}.contains(strip));
    REQUIRE(item("scaleBar")->isVisible());
    const QRectF bar = mov::test::scene_rect(*item("scaleBar"));
    CHECK_FALSE(bar.intersects(strip));
    for (const char* const name : {"drawer", "mapControls", "detailsFrame"}) {
      INFO(name);
      if (item(name)->isVisible()) {
        const QRectF card = mov::test::scene_rect(*item(name));
        CHECK_FALSE(card.intersects(strip));
        CHECK_FALSE(card.intersects(bar));
      }
    }
  }
}

// Mapbox refuses the stored token: OpenFreeMap, and the toast says why.
TEST_CASE("A start with a refused token falls back to OpenFreeMap",
          "[map-layers][mapbox-start]") {
  mov::test::require_maplibre_provider();
  const startup::LocalHttpServer mapbox{startup::refuses};
  MapRig rig{{.mapbox_check = startup::api_at(mapbox.port()),
              .stored_mapbox_token = startup::stored_token}};
  mov::app::MapboxSetting& setting = *rig.state().mapbox();
  const bool answered = mov::test::drive_until(
      [&] {
        return setting.state() == mov::app::MapboxSetting::State::Rejected;
      },
      30s);
  INFO(startup::said(setting));
  REQUIRE(answered);
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.state().mapSettings()->service() ==
               mov::app::MapSettings::Service::OpenFreeMap;
      },
      10s));
  REQUIRE(mov::test::drive_until([&] { return rig.maps_made() == 2; }, 30s));
  CHECK(rig.toast_said("Mapbox refused your access token."));
  // However long the map took to make: nobody is sent to look at the network.
  CHECK_FALSE(rig.toast_said("Mapbox cannot be reached."));
}

// A Mapbox map made while its style cannot load (offline at start: the
// Mapbox map keeps no disk cache, §5.1) draws the stations once the style
// loads: MapLibre retries it, and the plugin's style parameters (the
// station layers) must be added to the style that finally loads.
TEST_CASE("A basemap style that loads late still shows the stations",
          "[map-layers]") {
  mov::test::require_maplibre_provider();
  // A port nobody listens on yet.
  const quint16 port = mov::providers::test::LocalHttpServer{[](const auto&) {
                         return mov::providers::test::ServerReply{};
                       }}.port();
  const auto style_at = [port](const char* name) {
    return QStringLiteral("http://127.0.0.1:%1/%2")
        .arg(port)
        .arg(QString::fromUtf8(name));
  };
  MapRig rig{
      {.mapbox_styles = {style_at("light.json"), style_at("dark.json")}}};
  rig.layers().set_shown(every_type);
  const std::vector<Feature> coops =
      features_of(rig.layers().source<mov::core::provider::Coops>().geoJson());
  const std::optional<QGeoCoordinate> found =
      isolated(coops, has("noaa_coops.water_level"), coops, clearance_m);
  REQUIRE(found.has_value());
  const QGeoCoordinate gauge = found.value_or(QGeoCoordinate{});

  mov::app::MapboxSetting& mapbox = *rig.state().mapbox();
  REQUIRE(mapbox.save(QStringLiteral("pk.test-token")));
  REQUIRE(mov::test::drive_until([&mapbox] { return not mapbox.busy(); }, 10s));
  REQUIRE(mapbox.usable().has_value());
  rig.state().mapSettings()->choose(mov::view::Basemap::mapbox);
  REQUIRE(rig.wait_for_new_map());
  rig.look_at(gauge, dot_zoom);
  // The style's first request is refused; then the server comes up.
  REQUIRE(mov::test::drive_until([] { return false; }, 2s) == false);
  const QByteArray style = [] {
    QFile file{QString::fromStdString(
        mov::test::fixture("ui/basemap-mapbox-light-style.json")
            .generic_string())};
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
  }();
  const mov::providers::test::LocalHttpServer server{
      [&style](const auto&) {
        return mov::providers::test::ServerReply{
            .headers = {{"Content-Type", "application/json"}}, .body = style};
      },
      port};
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        const QPoint centre = rig.pixel_of(gauge);
        return near_colour(frame.pixelColor(centre), rig.token("coops")) and
               near_colour(frame.pixelColor(centre + QPoint{12, 0}),
                           mapbox_light_background);
      },
      "style-late.png"));
  CHECK_FALSE(server.requests().empty());
}

// MapLibre asks for the next frame of a transition from the scene graph's
// render thread, which sleeps between frames. Frames of the window that did
// not draw the map used to leave that request undelivered in the sleeping
// thread: the markers stayed between two colors, or a glyph at the start of
// its fade-in, until something else drew the window. The overlay port's
// portfile.cmake explains the cause and the fix. Here a transition starts,
// the window draws such frames part-way through it, and then nothing touches
// the window (no grabWindow() either) until the transition is long over. On
// a slow renderer the transition may end before the request is lost, so the
// first section looks for a lost request directly.
TEST_CASE("A still map finishes its transitions", "[map-layers][map-still]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  rig.layers().set_shown(every_type);
  rig.state().mapSettings()->choose(mov::view::Basemap::liberty);
  const std::vector<Feature> ndbc =
      features_of(rig.layers().source<mov::core::provider::Ndbc>().geoJson());
  std::vector<Feature> everyone = ndbc;
  for (const QString& other :
       {rig.layers().source<mov::core::provider::Usgs>().geoJson(),
        rig.layers().source<mov::core::provider::Coops>().geoJson()}) {
    const std::vector<Feature> features = features_of(other);
    everyone.insert(everyone.end(), features.begin(), features.end());
  }
  const std::optional<QGeoCoordinate> found =
      isolated(ndbc, has("ndbc.buoy"), everyone, clearance_m);
  REQUIRE(found.has_value());
  const QGeoCoordinate buoy = found.value_or(QGeoCoordinate{});
  const auto rest_at = [&](double zoom_level) {
    rig.look_at(buoy, zoom_level);
    REQUIRE(rig.wait_for_frame(
        [&](const QImage& frame) {
          return count_near(frame, rig.pixel_of(buoy), dot_half,
                            rig.token("ndbc")) >= 9;
        },
        "still-map-before.png"));
    REQUIRE(rig.wait_for_settled_frames(20s));
  };
  // Runs the event loop for `into_transition`, draws the window three times,
  // leaves it alone for 3 s (MapLibre's transitions and fades take 300 ms),
  // and returns what it shows then.
  const auto after_stillness = [&](std::chrono::milliseconds into_transition) {
    static_cast<void>(
        mov::test::drive_until([] { return false; }, into_transition));
    rig.draw_window(3);
    static_cast<void>(mov::test::drive_until([] { return false; }, 3s));
    return rig.window().grabWindow();
  };

  // The cause itself, whatever the renderer's speed: at rest, a frame of
  // the window without the map must not bring out a map frame that was
  // asked for before it. With a request left behind, every try did. One
  // clean try is enough: something else (a cursor, a slow renderer's late
  // frame) may add a frame to a try, but cannot take one away.
  SECTION("no request for a frame is left behind at rest") {
    rest_at(dot_zoom);
    int swaps = 0;
    const QObject counter;
    QObject::connect(&rig.window(), &QQuickWindow::frameSwapped, &counter,
                     [&swaps] { ++swaps; });
    // Runs until no frame has been drawn for 3 s, for at most 60 s.
    const auto wait_until_quiet = [&swaps] {
      int seen = swaps;
      QElapsedTimer quiet;
      quiet.start();
      return mov::test::drive_until(
          [&] {
            if (std::exchange(seen, swaps) != swaps) quiet.restart();
            return quiet.durationElapsed() >= 3s;
          },
          60s);
    };
    std::vector<int> frames;
    for (int i = 0; i < 6 and not std::ranges::contains(frames, 1); ++i) {
      rig.layers().set_shown(i % 2 == 0 ? TypeSet{} : every_type);
      REQUIRE(wait_until_quiet());
      swaps = 0;
      rig.draw_window(1);
      REQUIRE(wait_until_quiet());
      frames.push_back(swaps);
    }
    CAPTURE(frames);
    CHECK(std::ranges::contains(frames, 1));
  }

  SECTION("the markers' change of color") {
    rest_at(dot_zoom);
    using Theme = mov::app::Appearance::Theme;
    for (const Theme theme : {Theme::Dark, Theme::Light}) {
      const QColor before = rig.token("ndbc");
      rig.state().appearance()->setTheme(theme);
      const QColor after = rig.token("ndbc");
      REQUIRE(not near_colour(before, after, 20));
      const QImage frame = after_stillness(50ms);
      const QColor drawn = frame.pixelColor(rig.pixel_of(buoy));
      INFO("saved to "
           << MapRig::save(frame, "still-map-color.png").toStdString());
      INFO("the marker is " << drawn.name().toStdString() << ", from "
                            << before.name().toStdString() << " to "
                            << after.name().toStdString());
      CHECK(near_colour(drawn, after));
    }
  }

  SECTION("a glyph's fade-in") {
    const QColor fill = rig.token("ndbc");
    // The fade starts once the new zoom's tile is laid out, which takes a
    // varying time: several points, from before the glyph shows at all.
    for (const auto into : {40ms, 60ms, 80ms, 100ms}) {
      rest_at(dot_zoom);
      rig.look_at(buoy, glyph_zoom);
      const QImage still = after_stillness(into);
      const auto glyph_pixels = [&](const QImage& frame) {
        return count_lighter(frame, rig.pixel_of(buoy), glyph_half, fill, 150);
      };
      // Drawn again until it settles, it is the same: nothing was left.
      INFO("saved to "
           << MapRig::save(still, "still-map-glyph.png").toStdString());
      for (int i = 0; i < 40; ++i) {
        rig.window().update();
        static_cast<void>(mov::test::drive_until([] { return false; }, 20ms));
      }
      const int settled = glyph_pixels(rig.window().grabWindow());
      CAPTURE(into.count(), settled);
      REQUIRE(settled >= 12);
      CHECK(glyph_pixels(still) == settled);
    }
  }
}

// A click on a marker, end to end (docs/gui-design.md §4.1, §5.5): the
// station is selected, the Details frame shows, the selection ring is
// drawn round the marker and the label names the station; a selection
// made away from the map flies to its station.
TEST_CASE("A click on a marker selects its station and rings it",
          "[map-layers]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  rig.layers().set_shown(every_type);
  const std::vector<Feature> ndbc =
      features_of(rig.layers().source<mov::core::provider::Ndbc>().geoJson());
  std::vector<Feature> everyone =
      features_of(rig.layers().source<mov::core::provider::Coops>().geoJson());
  everyone.insert(everyone.end(), ndbc.begin(), ndbc.end());
  const std::vector<Feature> usgs =
      features_of(rig.layers().source<mov::core::provider::Usgs>().geoJson());
  everyone.insert(everyone.end(), usgs.begin(), usgs.end());
  const std::optional<QGeoCoordinate> found =
      isolated(ndbc, has("ndbc.buoy"), everyone, clearance_m);
  REQUIRE(found.has_value());
  const QGeoCoordinate buoy = found.value_or(QGeoCoordinate{});
  const QColor fill = rig.token("ndbc");
  const QColor ring = rig.token("selectionRing");

  rig.look_at(buoy, dot_zoom);
  REQUIRE(rig.wait_for_frame(
      [&](const QImage& frame) {
        const QPoint centre = rig.pixel_of(buoy);
        return count_near(frame, centre, dot_half, fill) >= 9 and
               count_near(frame, centre, 12, ring) == 0;
      },
      "select-before.png"));

  rig.click_at(rig.scene_of(buoy));
  mov::app::Selection& selection = *rig.state().selection();
  REQUIRE(selection.active());
  const std::optional<mov::view::StationRef> current = selection.station();
  const auto* const selected =
      current ? std::get_if<mov::view::CatalogRef<mov::core::provider::Ndbc>>(
                    &*current)
              : nullptr;
  REQUIRE(selected != nullptr);
  const auto* const entry =
      rig.layers().layer<mov::core::provider::Ndbc>()->catalog->find(
          selected->id);
  REQUIRE(entry != nullptr);
  CHECK(QGeoCoordinate{entry->station.location.lat(),
                       entry->station.location.lon()}
            .distanceTo(buoy) < 1.0);

  auto* const details =
      rig.window().findChild<QQuickItem*>(QStringLiteral("detailsFrame"));
  REQUIRE(details != nullptr);
  CHECK(details->isVisible());
  auto* const label =
      rig.window().findChild<QQuickItem*>(QStringLiteral("selectionLabel"));
  REQUIRE(label != nullptr);
  CHECK(label->isVisible());
  CHECK(rig.state().mapMarks()->selected().name ==
        QString::fromUtf8(
            entry->station.name.view().data(),
            static_cast<qsizetype>(entry->station.name.view().size())));

  // Style zoom 8: the marker's radius is 5 px; the ring starts 2 px out
  // and is 3 px wide, so its pixels lie 7 to 10 px from the centre, with
  // the marker's fill inside it.
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        const QPoint centre = rig.pixel_of(buoy);
        return count_near(frame, centre, dot_half, fill) >= 9 and
               count_near(frame, centre, 11, ring, 12) >= 30 and
               count_near(frame, centre, 4, ring, 12) == 0;
      },
      "select-ring.png"));
  // For review: the selected station, its ring, label and Details.
  static_cast<void>(MapRig::save(rig.window().grabWindow(), "selection.png"));
  // The label sits clear of the ring, on the side that Details leaves free:
  // the card is higher while the fetch runs than once it has failed.
  const QPointF label_left = label->mapToScene(QPointF{0, label->height() / 2});
  const double on_the_right = label_left.x() - rig.scene_of(buoy).x();
  const double on_the_left = -on_the_right - label->width();
  CHECK(std::max(on_the_right, on_the_left) > 10);
  CHECK(std::abs(label_left.y() - rig.scene_of(buoy).y()) < 2);

  // Elsewhere, then the same station selected from a list: the map flies
  // back to it, in to the glyph zoom.
  rig.look_at(QGeoCoordinate{buoy.latitude() + 3, buoy.longitude() + 3},
              dot_zoom);
  selection.select(mov::view::StationRef{*selected},
                   mov::app::Selection::Reveal::fly_to);
  // It lands in the middle of the map between the Data button's card, which
  // ends at 80 px, and Details.
  const QPointF middle = rig.free_map().center();
  CHECK(middle.x() == (80 + details->x()) / 2);
  CHECK(mov::test::drive_until(
      [&] {
        const QPointF off = rig.scene_of(buoy) - middle;
        return std::hypot(off.x(), off.y()) < 0.5 and
               rig.map().property("zoomLevel").toDouble() >= 10.0;
      },
      5s));
}

namespace {

// A gauge alone on the map, clicked at a place of the window
// (docs/chart-design.md §7.1, N6).
class ClickRig {
 public:
  explicit ClickRig(MapRig& rig) : rig_{rig} {
    rig.layers().set_shown(every_type);
    const std::vector<Feature> coops = features_of(
        rig.layers().source<mov::core::provider::Coops>().geoJson());
    std::vector<Feature> everyone = coops;
    for (const QString& other :
         {rig.layers().source<mov::core::provider::Usgs>().geoJson(),
          rig.layers().source<mov::core::provider::Ndbc>().geoJson()}) {
      const std::vector<Feature> features = features_of(other);
      everyone.insert(everyone.end(), features.begin(), features.end());
    }
    const std::optional<QGeoCoordinate> found =
        isolated(coops, has("noaa_coops.water_level"), everyone, clearance_m);
    REQUIRE(found.has_value());
    gauge_ = found.value_or(QGeoCoordinate{});
    card_ = rig.window().findChild<QQuickItem*>(QStringLiteral("detailsFrame"));
    REQUIRE(card_ != nullptr);
  }

  // With Details closed, brings the gauge to `at` and clicks it there.
  void click_gauge_at(QPointF at) {
    rig_.state().selection()->clear();
    rig_.look_at(gauge_, dot_zoom, at);
    REQUIRE(shows_at(at));
    rig_.click_at(at);
    REQUIRE(rig_.state().selection()->active());
  }

  // Gives the card `height`, in place of what its content asks for.
  void set_card_height(double height) { held_.emplace(*card_, height); }

  [[nodiscard]] QPointF gauge_place() { return rig_.scene_of(gauge_); }
  [[nodiscard]] bool shows_at(QPointF at) {
    const QPointF off = gauge_place() - at;
    return std::hypot(off.x(), off.y()) < 0.5;
  }

  void check_comes_to(QPointF at) {
    const bool came = mov::test::drive_until([&] { return shows_at(at); }, 10s);
    INFO("at " << gauge_place().x() << ", " << gauge_place().y());
    CHECK(came);
  }

  // Several frames, in each of which a pan could have begun, and longer
  // than one takes (Tokens.durationLong).
  void check_stays_at(QPointF at) {
    rig_.draw_window(3);
    static_cast<void>(mov::test::drive_until([] { return false; }, 700ms));
    INFO("at " << gauge_place().x() << ", " << gauge_place().y());
    CHECK(shows_at(at));
  }

  [[nodiscard]] const QQuickItem& card() const { return *card_; }

 private:
  MapRig& rig_;
  QGeoCoordinate gauge_;
  QQuickItem* card_ = nullptr;
  std::optional<mov::test::HeldHeight> held_;
};

// In the usual window the card is at x 744, and a mark is 24 px round
// (Tokens.mapMarkRadius).
constexpr double free_map_edge = 744 - 24;

}  // namespace

// docs/chart-design.md §7.1, N6: a station picked on the map stays where
// it is, unless the card covers it; then the map pans by the least that shows
// it whole.
TEST_CASE("A click moves the map only from under the card",
          "[map-layers][uncover]") {
  mov::test::require_maplibre_provider();
  MapRig rig{{.answer = mov::test::providers::answer}};
  ClickRig click{rig};
  REQUIRE(click.card().x() == 744);
  const auto click_and_wait_for_data = [&](QPointF at) {
    click.click_gauge_at(at);
    REQUIRE(mov::test::drive_until(
        [&] {
          return rig.state().details()->kind() ==
                 mov::app::Details::Kind::Ready;
        },
        30s));
  };

  // Clear of the card.
  click_and_wait_for_data({400, 300});
  click.check_stays_at({400, 300});
  // Under the card as it opens, and under it once its data are in: the same
  // place, straight west.
  click_and_wait_for_data({1000, 200});
  click.check_comes_to({free_map_edge, 200});
  click_and_wait_for_data({1000, 500});
  click.check_comes_to({free_map_edge, 500});
  // Just clear of it.
  click_and_wait_for_data({free_map_edge - 1, 200});
  click.check_stays_at({free_map_edge - 1, 200});

  // A window so tall that the card ends far above the station.
  rig.window().resize(1280, 1300);
  REQUIRE(
      mov::test::drive_until([&] { return rig.map().height() == 1300; }, 5s));
  click_and_wait_for_data({1000, 1000});
  click.check_stays_at({1000, 1000});
}

// docs/chart-design.md §7.3: a member's letter reaches farther right than any
// ring.
TEST_CASE("The card uncovers all of a compared station's marks",
          "[map-layers][uncover]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  ClickRig click{rig};
  click.set_card_height(mov::test::short_card);
  REQUIRE(click.card().x() == 744);
  click.click_gauge_at({400, 200});
  rig.state().compare().set().add(
      mov::test::must(rig.state().selection()->station()));
  // 18 px left of the card: the marker is clear of it, the letter is not.
  click.click_gauge_at({726, 200});
  click.check_comes_to({free_map_edge, 200});
  const mov::view::PixelOffset letter = mov::view::compare_letter_offset(
      mov::view::marker_radius(mov::view::MarkerKind::gauge,
                               *mov::view::StyleZoom::make(16)),
      0);
  CHECK(free_map_edge + letter.x + mov::view::compare_sprite_size.value() / 2 <=
        744);
}

TEST_CASE("The card uncovers a clicked station when it grows over it",
          "[map-layers][uncover]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  ClickRig click{rig};
  const QPointF below_the_short_card{1000, 600};
  click.set_card_height(mov::test::short_card);

  SECTION("not before, and then once") {
    click.click_gauge_at(below_the_short_card);
    click.check_stays_at(below_the_short_card);
    click.set_card_height(mov::test::two_pane_card);
    click.check_comes_to({free_map_edge, 600});
  }
  SECTION("not for the height of the station before") {
    // What a Layout does: its height follows its content a frame later.
    click.set_card_height(mov::test::two_pane_card);
    click.click_gauge_at(below_the_short_card);
    click.set_card_height(mov::test::short_card);
    click.check_stays_at(below_the_short_card);
  }
  SECTION("not once the user has moved the map") {
    click.click_gauge_at({600, 700});
    REQUIRE(QMetaObject::invokeMethod(&rig.map_view(), "panBy",
                                      Q_ARG(int, -400), Q_ARG(int, 100)));
    REQUIRE(click.shows_at({1000, 600}));
    click.set_card_height(mov::test::two_pane_card);
    click.check_stays_at({1000, 600});
  }
}

// The user has the map: a click stops a flight, so the station clicked
// stays under the pointer.
TEST_CASE("A click on a station stops a flight", "[map-layers][uncover]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  ClickRig click{rig};
  click.click_gauge_at({500, 400});
  rig.state().selection()->clear();
  const QVariant before = rig.map().property("center");
  // The other cases' flights take no time.
  REQUIRE(rig.window().setProperty("motion", true));
  REQUIRE(QMetaObject::invokeMethod(&rig.map_view(), "resetView"));
  REQUIRE(mov::test::drive_until(
      [&] { return rig.map().property("center") != before; }, 5s));
  const QPointF at = click.gauge_place();
  rig.click_at(at);
  REQUIRE(rig.state().selection()->active());
  click.check_stays_at(at);
}

// A session's place, from the camera to the map and back: what a save has next
// is where the map is.
TEST_CASE("The map goes where a session was", "[map-layers][session]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  static_cast<void>(rig.wait_for_settled_frames(5s));
  const auto place =
      mov::view::CameraPosition::make({.lat = 30.25, .lon = -87.5}, 9.0);
  REQUIRE(place.has_value());
  rig.state().mapCamera()->go_to(*place);
  // The map says where it is with every step of its flight.
  REQUIRE(mov::test::drive_until(
      [&] {
        const auto center =
            rig.map().property("center").value<QGeoCoordinate>();
        return std::abs(rig.map().property("zoomLevel").toDouble() - 9.0) <
                   1e-6 and
               std::abs(center.latitude() - 30.25) < 1e-6 and
               std::abs(center.longitude() + 87.5) < 1e-6;
      },
      10s));
  CHECK(rig.state().mapCamera()->position() == *place);
}

// A click on a CO-OPS gauge, with the data providers answered by a
// FakeTransport (docs/gui-design.md §4.1, "A click, end to end"): the
// selection's fetch runs and the Details panel shows the station's data.
TEST_CASE("A click on a marker fills the Details panel", "[map-layers]") {
  mov::test::require_maplibre_provider();
  MapRig rig{{.answer = mov::test::providers::answer}};
  rig.layers().set_shown(every_type);
  const std::vector<Feature> coops =
      features_of(rig.layers().source<mov::core::provider::Coops>().geoJson());
  std::vector<Feature> everyone = coops;
  for (const QString& other :
       {rig.layers().source<mov::core::provider::Usgs>().geoJson(),
        rig.layers().source<mov::core::provider::Ndbc>().geoJson()}) {
    const std::vector<Feature> features = features_of(other);
    everyone.insert(everyone.end(), features.begin(), features.end());
  }
  const std::optional<QGeoCoordinate> found =
      isolated(coops, has("noaa_coops.water_level"), everyone, clearance_m);
  REQUIRE(found.has_value());
  const QGeoCoordinate gauge = found.value_or(QGeoCoordinate{});
  rig.look_at(gauge, dot_zoom);
  const QColor fill = rig.token("coops");
  REQUIRE(rig.wait_for_frame(
      [&](const QImage& frame) {
        return count_near(frame, rig.pixel_of(gauge), dot_half, fill) >= 9;
      },
      "details-before.png"));

  rig.click_at(rig.scene_of(gauge));
  REQUIRE(rig.state().selection()->active());
  mov::app::Details& details = *rig.state().details();
  REQUIRE(mov::test::drive_until(
      [&] { return details.kind() == mov::app::Details::Kind::Ready; }, 30s));
  CHECK(details.series()->rowCount({}) > 0);
  CHECK(details.stats()->rowCount({}) > 0);
  CHECK(details.stationName() == rig.state().mapMarks()->selected().name);

  auto* const stats =
      rig.window().findChild<QQuickItem*>(QStringLiteral("detailsStats"));
  REQUIRE(stats != nullptr);
  CHECK(stats->isVisible());
  auto* const loading =
      rig.window().findChild<QQuickItem*>(QStringLiteral("detailsLoading"));
  REQUIRE(loading != nullptr);
  CHECK_FALSE(loading->isVisible());
  // For review: the station's data in the Details panel.
  static_cast<void>(MapRig::save(rig.window().grabWindow(), "details.png"));
}

// ---- the compared stations' marks (docs/chart-design.md §7.3) -------------

namespace {
namespace compare {

using mov::core::provider::Coops;
using mov::core::provider::Ndbc;

const std::array letters{'A', 'B', 'C', 'D', 'E', 'F'};

template <class P>
[[nodiscard]] mov::view::StationRef ref(std::string_view id) {
  const auto station = mov::core::StationId<P>::make(id);
  REQUIRE(station.has_value());
  return mov::view::CatalogRef<P>{.id = *station};
}

// A gauge's marker at the two zooms the tests look at (view::marker_radius),
// and what lies round it, by the distance from its edge.
constexpr double dot_radius = 5;
constexpr double glyph_radius = 11;
constexpr double in_gap = 0.5;   // the marker's stroke, then the gap: to 2
constexpr double in_ring = 3.5;  // the member's ring: 2 to 5
constexpr double in_outer_ring = 7.5;  // the selection's round it: 6 to 9
constexpr double beyond = 12;

// Whether the pixels at `distance` from `centre` (window px), left of it and
// below it, are `colour`: the letter is at the top right.
[[nodiscard]] bool ring_at(const QImage& frame, QPointF centre, double distance,
                           const QColor& colour, int tolerance = 14) {
  const double ratio = frame.devicePixelRatio();
  return std::ranges::all_of(
      std::array{QPointF{-distance, 0}, QPointF{0, distance}},
      [&](QPointF offset) {
        const QPointF at = (centre + offset) * ratio;
        const QPoint pixel{static_cast<int>(std::floor(at.x())),
                           static_cast<int>(std::floor(at.y()))};
        return frame.rect().contains(pixel) and
               near_colour(frame.pixelColor(pixel), colour, tolerance);
      });
}

// How a letter's mark looks: the slot's color, the halo's and the letter's.
struct Look {
  QColor slot;
  QColor halo;
  QColor text;
};
[[nodiscard]] Look look_of(const MapRig& rig, qsizetype slot) {
  return {.slot = rig.slot_colors().at(slot),
          .halo = rig.token("markerStroke"),
          .text = rig.token("compareSlotText")};
}

// From a station to its letter's centre. The numbers are
// test_compare_mark.cpp's to check.
[[nodiscard]] QPointF letter_offset(double marker_radius,
                                    std::size_t level = 0) {
  const auto radius = mov::view::Pixels::make(marker_radius);
  REQUIRE(radius.has_value());
  const mov::view::PixelOffset offset =
      mov::view::compare_letter_offset(*radius, level);
  return {offset.x, offset.y};
}

// Whether the marker at `centre` (window px) is filled with `colour` left of
// its middle, between the glyph and the stroke, at the glyph zoom.
[[nodiscard]] bool filled_with(const QImage& frame, QPointF centre,
                               const QColor& colour) {
  const QPointF at = (centre + QPointF{-7.5, 0}) * frame.devicePixelRatio();
  return near_colour(frame.pixelColor(static_cast<int>(std::floor(at.x())),
                                      static_cast<int>(std::floor(at.y()))),
                     colour);
}

// The letter the frame shows at the top right of the station at `centre`, at
// its `level` of the letters there: the
// one whose own sprite in `look` differs least from the frame there, or
// nullopt when even that one differs by more than a tenth of the range a
// channel. The map draws at a fraction of a pixel, hence the shifts.
[[nodiscard]] std::optional<char> letter_at(const QImage& frame, QPointF centre,
                                            double marker_radius,
                                            const Look& look,
                                            std::size_t level = 0) {
  const double ratio = frame.devicePixelRatio();
  const QPointF at = (centre + letter_offset(marker_radius, level)) * ratio;
  double least = 25.5;
  std::optional<char> best;
  for (const char letter : letters) {
    const QImage sprite = mov::ui::render_glyph(
        {.glyph = QString{QLatin1Char{letter}},
         .font_family = QStringLiteral("Inter"),
         .weight = QFont::DemiBold,
         .color = look.text,
         .pixel_size = mov::view::compare_sprite_size.value(),
         .device_pixel_ratio = ratio,
         .disc = mov::ui::GlyphDisc{
             .fill = look.slot,
             .outline = look.halo,
             .outline_width = mov::view::compare_disc_outline.value(),
             .glyph_size = mov::ui::compare_letter_size.value()}});
    REQUIRE(not sprite.isNull());
    const QPoint corner{
        static_cast<int>(std::lround(at.x() - sprite.width() / 2.0)),
        static_cast<int>(std::lround(at.y() - sprite.height() / 2.0))};
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dx = -1; dx <= 1; ++dx) {
        double sum = 0;
        int count = 0;
        for (int y = 0; y < sprite.height(); ++y) {
          for (int x = 0; x < sprite.width(); ++x) {
            const QColor want = sprite.pixelColor(x, y);
            const QPoint pixel = corner + QPoint{x + dx, y + dy};
            if (want.alpha() < 255 or not frame.rect().contains(pixel)) {
              continue;
            }
            const QColor got = frame.pixelColor(pixel);
            sum += std::abs(want.red() - got.red()) +
                   std::abs(want.green() - got.green()) +
                   std::abs(want.blue() - got.blue());
            count += 3;
          }
        }
        if (count > 0 and sum / count < least) {
          least = sum / count;
          best = letter;
        }
      }
    }
  }
  return best;
}

// The member that `station` is.
[[nodiscard]] mov::app::MemberId member_of(
    MapRig& rig, const mov::view::StationRef& station) {
  const mov::app::CompareSet& set = rig.state().compare().set();
  const auto slot = mov::test::must(set.slot_of(station));
  return mov::test::must(set.members()[slot.index()]).id;
}

// The place of a station of the installed layers.
[[nodiscard]] QGeoCoordinate place_of(MapRig& rig,
                                      const mov::view::StationRef& station) {
  const auto at = mov::test::must(
      mov::app::facts_of(rig.layers(), *rig.state().projectLayers(), station)
          .at);
  return {at.lat(), at.lon()};
}

// Pensacola's gauge.
[[nodiscard]] mov::view::StationRef gauge() { return ref<Coops>("8729840"); }

// Whether the frame shows `station` compared as `letter` by its ring, gap and
// letter.
[[nodiscard]] bool shows_member(MapRig& rig, const QImage& frame,
                                const QGeoCoordinate& where,
                                double marker_radius, char letter) {
  const Look look = look_of(rig, letter - 'A');
  const QPointF centre = rig.scene_of(where);
  return ring_at(frame, centre, marker_radius + in_gap, look.halo) and
         ring_at(frame, centre, marker_radius + in_ring, look.slot) and
         letter_at(frame, centre, marker_radius, look) == letter;
}

// A basemap as busy as satellite imagery: patches of water, forest, field,
// sand and roof, some 9 px wide at the glyph zoom, round Pensacola's gauge.
// The app has no such basemap; the marks must be readable on one.
class Imagery {
 public:
  Imagery() {
    constexpr int side = 256;
    constexpr double reach = 0.2;  // degrees
    constexpr double lat = 30.4044;
    constexpr double lon = -87.2112;
    QImage image{side, side, QImage::Format_RGB32};
    std::minstd_rand random{20261224};  // NOLINT(cert-msc51-cpp)
    const std::array tones{QColor{0x1d, 0x35, 0x48}, QColor{0x2f, 0x4a, 0x2c},
                           QColor{0x7c, 0x86, 0x52}, QColor{0xcf, 0xbd, 0x96},
                           QColor{0x8d, 0x84, 0x7c}, QColor{0xe8, 0xe6, 0xe0}};
    for (int y = 0; y < side; ++y) {
      for (int x = 0; x < side; ++x) {
        image.setPixelColor(x, y, tones[random() % tones.size()]);
      }
    }
    const QString png =
        QString::fromStdU16String((dir_.path() / "imagery.png").u16string());
    REQUIRE(image.save(png));
    const QJsonArray corners{QJsonArray{lon - reach, lat + reach},
                             QJsonArray{lon + reach, lat + reach},
                             QJsonArray{lon + reach, lat - reach},
                             QJsonArray{lon - reach, lat - reach}};
    const QJsonObject style{
        {"version", 8},
        {"sources",
         QJsonObject{{"imagery",
                      QJsonObject{{"type", "image"},
                                  {"url", QUrl::fromLocalFile(png).toString()},
                                  {"coordinates", corners}}}}},
        {"layers",
         QJsonArray{QJsonObject{{"id", "background"},
                                {"type", "background"},
                                {"paint",
                                 QJsonObject{{"background-color", "#1d3548"}}}},
                    QJsonObject{
                        {"id", "imagery"},
                        {"type", "raster"},
                        {"source", "imagery"},
                        {"paint", QJsonObject{{"raster-fade-duration", 0}}}}}}};
    std::ofstream{style_file()} << QJsonDocument{style}.toJson().toStdString();
  }
  [[nodiscard]] QString url() const {
    return QUrl::fromLocalFile(
               QString::fromStdU16String(style_file().u16string()))
        .toString();
  }

 private:
  [[nodiscard]] std::filesystem::path style_file() const {
    return dir_.path() / "imagery-style.json";
  }
  mov::test::ScratchDir dir_;
};

}  // namespace compare
}  // namespace

TEST_CASE("Each compared station has its slot's ring and letter",
          "[map-layers][compare-marks]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  rig.layers().set_shown(every_type);
  // Six gauges of the Gulf coast, some near other stations: a member's marks
  // are above every marker.
  const std::array stations{"8729840", "8729108", "8735180",
                            "8747437", "8761305", "8761724"};
  for (const char* const id : stations) {
    rig.state().compare().set().add(compare::ref<compare::Coops>(id));
  }
  for (std::size_t i = 0; i < stations.size(); ++i) {
    const char letter = compare::letters[i];
    INFO("member " << letter);
    const QGeoCoordinate where =
        compare::place_of(rig, compare::ref<compare::Coops>(stations[i]));
    for (const auto& [zoom, radius] :
         {std::pair{glyph_zoom, compare::glyph_radius},
          std::pair{dot_zoom, compare::dot_radius}}) {
      INFO("zoom level " << zoom);
      rig.look_at(where, zoom);
      CHECK(rig.wait_for_frame(
          [&](const QImage& frame) {
            return compare::shows_member(rig, frame, where, radius, letter);
          },
          "compare-member.png"));
    }
  }

  // A leaves: its marks go, and only they.
  const QGeoCoordinate first = compare::place_of(rig, compare::gauge());
  rig.state().compare().set().remove(compare::member_of(rig, compare::gauge()));
  rig.look_at(first, glyph_zoom);
  const compare::Look look = compare::look_of(rig, 0);
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return compare::filled_with(frame, rig.scene_of(first),
                                    rig.token("coops")) and
               count_near(frame, rig.pixel_of(first),
                          static_cast<int>(24 * frame.devicePixelRatio()),
                          look.slot) == 0;
      },
      "compare-left.png"));
  for (std::size_t i = 1; i < stations.size(); ++i) {
    const char letter = compare::letters[i];
    INFO("member " << letter);
    const QGeoCoordinate where =
        compare::place_of(rig, compare::ref<compare::Coops>(stations[i]));
    rig.look_at(where, dot_zoom);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          return compare::shows_member(rig, frame, where, compare::dot_radius,
                                       letter);
        },
        "compare-stayed.png"));
  }
}

// As a provider's glyph ("A sprite that comes after its tile is drawn all the
// same"): the pool may write a letter after the map has laid its tile out.
TEST_CASE("A letter whose sprite comes late is drawn all the same",
          "[map-layers][compare-marks]") {
  mov::test::require_maplibre_provider();
  MapRig rig{{.sprites_held = true}};
  rig.layers().set_shown(every_type);
  rig.state().compare().set().add(compare::gauge());
  const QGeoCoordinate where = compare::place_of(rig, compare::gauge());
  const compare::Look look = compare::look_of(rig, 0);
  rig.look_at(where, glyph_zoom);
  // The ring needs no sprite.
  REQUIRE(rig.wait_for_frame(
      [&](const QImage& frame) {
        return compare::ring_at(frame, rig.scene_of(where),
                                compare::glyph_radius + compare::in_ring,
                                look.slot);
      },
      "compare-late-ring.png"));
  REQUIRE(rig.wait_for_settled_frames(30s));
  REQUIRE_FALSE(compare::shows_member(rig, rig.window().grabWindow(), where,
                                      compare::glyph_radius, 'A'));

  rig.store_sprites();
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return compare::shows_member(rig, frame, where, compare::glyph_radius,
                                     'A');
      },
      "compare-late-letter.png"));
}

TEST_CASE("Compare marks read in both themes and on any basemap",
          "[map-layers][compare-marks]") {
  mov::test::require_maplibre_provider();
  const auto reads = [](MapRig& rig, const char* failure_name) {
    rig.layers().set_shown(every_type);
    rig.state().compare().set().add(compare::ref<compare::Ndbc>("42040"));
    rig.state().compare().set().add(compare::gauge());
    const QGeoCoordinate where = compare::place_of(rig, compare::gauge());
    rig.look_at(where, glyph_zoom);
    return rig.wait_for_frame(
        [&](const QImage& frame) {
          return compare::shows_member(rig, frame, where, compare::glyph_radius,
                                       'B');
        },
        failure_name);
  };
  using Theme = mov::app::Appearance::Theme;

  SECTION("the dark theme, then the light one again") {
    MapRig rig;
    rig.state().appearance()->setTheme(Theme::Dark);
    CHECK(reads(rig, "compare-dark.png"));
    rig.state().appearance()->setTheme(Theme::Light);
    CHECK(reads(rig, "compare-light-again.png"));
  }
  SECTION("the dark theme's colors on a light basemap") {
    MapRig rig;
    rig.state().appearance()->setTheme(Theme::Dark);
    rig.state().mapSettings()->choose(mov::view::Basemap::liberty);
    CHECK(reads(rig, "compare-dark-on-liberty.png"));
  }
  SECTION("high contrast") {
    MapRig rig;
    rig.set_high_contrast(true);
    CHECK(reads(rig, "compare-high-contrast.png"));
    rig.state().appearance()->setTheme(Theme::Dark);
    CHECK(reads(rig, "compare-high-contrast-dark.png"));
  }
  SECTION("satellite imagery") {
    const compare::Imagery imagery;
    MapRig rig{{.light_basemap = imagery.url()}};
    CHECK(reads(rig, "compare-imagery.png"));
    // The basemap was there: its tones are round the mark, all of them.
    const QImage frame = rig.window().grabWindow();
    const QPoint centre =
        rig.pixel_of(compare::place_of(rig, compare::gauge()));
    for (const QColor& tone :
         {QColor{0x1d, 0x35, 0x48}, QColor{0xcf, 0xbd, 0x96},
          QColor{0xe8, 0xe6, 0xe0}}) {
      CHECK(count_near(frame, centre, 60, tone, 8) > 0);
    }
  }
}

// The order of ui::CompareLayer: the member's ring at the marker, the
// selection's round it, the letter over both.
TEST_CASE("A compared station keeps its marks when selected and highlighted",
          "[map-layers][compare-marks]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  rig.layers().set_shown(every_type);
  const std::vector<Feature> ndbc =
      features_of(rig.layers().source<compare::Ndbc>().geoJson());
  std::vector<Feature> everyone = ndbc;
  for (const QString& other :
       {rig.layers().source<mov::core::provider::Usgs>().geoJson(),
        rig.layers().source<compare::Coops>().geoJson()}) {
    const std::vector<Feature> features = features_of(other);
    everyone.insert(everyone.end(), features.begin(), features.end());
  }
  const QGeoCoordinate where =
      mov::test::must(isolated(ndbc, has("ndbc.buoy"), everyone, clearance_m));
  // Not in the middle of the window, where the X server's pointer is at a pixel
  // ratio of 1.25: it would hover the station.
  rig.look_at(where, glyph_zoom, {400, 300});
  const QColor fill = rig.token("ndbc");
  REQUIRE(rig.wait_for_frame(
      [&](const QImage& frame) {
        return count_near(frame, rig.pixel_of(where), glyph_half, fill) >= 12;
      },
      "compare-order-before.png"));

  // Selected first, as a user meets it: the selection's ring is the first.
  rig.click_at(rig.scene_of(where));
  const mov::view::StationRef station =
      mov::test::must(rig.state().selection()->station());
  const QColor selection = rig.token("selectionRing");
  const compare::Look look = compare::look_of(rig, 0);
  constexpr double edge = compare::glyph_radius;
  const auto at = [&](const QImage& frame, double distance,
                      const QColor& colour) {
    return compare::ring_at(frame, rig.scene_of(where), edge + distance,
                            colour);
  };
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return at(frame, compare::in_ring, selection) and
               at(frame, compare::in_outer_ring, light_background);
      },
      "compare-order-selected.png"));

  // It joins: its ring takes that place, and the selection's goes round it.
  rig.state().compare().set().add(station);
  const auto member_and_selection = [&](const QImage& frame) {
    return compare::filled_with(frame, rig.scene_of(where), fill) and
           compare::shows_member(rig, frame, where, edge, 'A') and
           at(frame, compare::in_outer_ring, selection) and
           at(frame, compare::beyond, light_background);
  };
  CHECK(rig.wait_for_frame(member_and_selection, "compare-order-member.png"));

  // A favorite has no mark on the map: nothing there changes.
  mov::app::Favorites& favorites = *rig.state().favorites();
  REQUIRE_FALSE(favorites.selectedIsFavorite());
  favorites.toggleSelected();
  REQUIRE(favorites.selectedIsFavorite());
  static_cast<void>(rig.wait_for_settled_frames(5s));
  CHECK(rig.wait_for_frame(member_and_selection, "compare-order-favorite.png"));

  // Highlighted: the ring's gap is filled, and nothing else moves.
  const mov::app::MemberId member = compare::member_of(rig, station);
  rig.state().compare().set().highlight(member);
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return compare::filled_with(frame, rig.scene_of(where), fill) and
               at(frame, 1, look.slot) and
               at(frame, compare::in_ring, look.slot) and
               at(frame, compare::in_outer_ring, selection) and
               compare::letter_at(frame, rig.scene_of(where), edge, look) ==
                   'A';
      },
      "compare-order-highlighted.png"));
  rig.state().compare().set().highlight(std::nullopt);
  CHECK(rig.wait_for_frame(member_and_selection, "compare-order-again.png"));

  // Deselected, then out of the set.
  rig.state().selection()->clear();
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return compare::shows_member(rig, frame, where, edge, 'A') and
               at(frame, compare::in_outer_ring, light_background);
      },
      "compare-order-deselected.png"));
}

// The CO-OPS gauge and the NDBC station of Dauphin Island have one position.
TEST_CASE("Two compared stations at one place show both letters",
          "[map-layers][compare-marks]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  rig.layers().set_shown(every_type);
  const auto gauge = compare::ref<compare::Coops>("8735180");
  const auto met = compare::ref<compare::Ndbc>("DILA1");
  const QGeoCoordinate where = compare::place_of(rig, gauge);
  REQUIRE(where.distanceTo(compare::place_of(rig, met)) < 10);
  rig.state().compare().set().add(gauge);
  rig.state().compare().set().add(met);
  const auto shows_both = [&](const QImage& frame, double radius) {
    const QPointF centre = rig.scene_of(where);
    return compare::letter_at(frame, centre, radius,
                              compare::look_of(rig, 0)) == 'A' and
           compare::letter_at(frame, centre, radius, compare::look_of(rig, 1),
                              1) == 'B';
  };
  for (const auto& [zoom, radius] :
       {std::pair{dot_zoom, compare::dot_radius},
        std::pair{glyph_zoom, compare::glyph_radius}}) {
    INFO("zoom level " << zoom);
    rig.look_at(where, zoom);
    CHECK(rig.wait_for_frame(
        [&, r = radius](const QImage& frame) { return shows_both(frame, r); },
        "compare-one-place.png"));
  }
  static_cast<void>(
      MapRig::save(rig.window().grabWindow(), "compare-one-place-in.png"));

  // Highlighting one covers neither letter.
  rig.state().compare().set().highlight(compare::member_of(rig, gauge));
  static_cast<void>(rig.wait_for_settled_frames(5s));
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return shows_both(frame, compare::glyph_radius);
      },
      "compare-one-place-highlighted.png"));

  // Each letter is its own station's target.
  const QPointF centre = rig.scene_of(where);
  rig.click_at(centre + compare::letter_offset(compare::glyph_radius, 1));
  CHECK(rig.state().selection()->station() == met);
  rig.click_at(rig.scene_of(where) +
               compare::letter_offset(compare::glyph_radius, 0));
  CHECK(rig.state().selection()->station() == gauge);
}

// MapLibre draws one map tile's features after another's, whatever their order
// in the source, so these pairs, near each other on both sides of a tile's edge
// at the dot zoom, tell whether layers order the marks.
TEST_CASE("The highlighted member's marks lie over a neighbor's",
          "[map-layers][compare-marks]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  rig.layers().set_shown(every_type);
  for (const auto& [a, b] :
       {std::pair{"9414304", "9414797"}, std::pair{"9448009", "9448043"},
        std::pair{"9751373", "9751419"}, std::pair{"9758053", "9758066"}}) {
    const std::array pair{compare::ref<compare::Coops>(a),
                          compare::ref<compare::Coops>(b)};
    const std::array places{compare::place_of(rig, pair[0]),
                            compare::place_of(rig, pair[1])};
    for (const mov::view::StationRef& station : pair) {
      rig.state().compare().set().add(station);
    }
    for (const std::size_t on_top : {std::size_t{0}, std::size_t{1}}) {
      INFO(a << "/" << b << ", highlighted " << compare::letters[on_top]);
      const std::size_t under = 1 - on_top;
      // In the middle, where letter_at finds a letter's pixels as they were
      // drawn.
      rig.look_at(places[on_top], dot_zoom);
      rig.state().compare().set().highlight(
          compare::member_of(rig, pair[on_top]));
      const compare::Look look =
          compare::look_of(rig, static_cast<qsizetype>(on_top));
      const QPointF centre = rig.scene_of(places[on_top]);
      const QPointF other = rig.scene_of(places[under]);
      // The middle of the filled ring, where the other's ring crosses it and no
      // letter lies.
      std::vector<QPointF> crossing;
      for (int k = 0; k < 720; ++k) {
        const double t = k * std::numbers::pi / 360;
        const QPointF at = centre + QPointF{std::cos(t), std::sin(t)} * 7.5;
        const auto from = [&at](QPointF p) {
          return std::hypot(at.x() - p.x(), at.y() - p.y());
        };
        if (from(other) > 7.8 and from(other) < 9.2 and
            from(centre + compare::letter_offset(compare::dot_radius)) > 11 and
            from(other + compare::letter_offset(compare::dot_radius)) > 11) {
          crossing.push_back(at);
        }
      }
      REQUIRE_FALSE(crossing.empty());
      const auto covered = [&](const QImage& frame) {
        return std::ranges::all_of(crossing, [&](QPointF at) {
          const QPointF px = at * frame.devicePixelRatio();
          return near_colour(frame.pixelColor(static_cast<int>(px.x()),
                                              static_cast<int>(px.y())),
                             look.slot);
        });
      };
      CHECK(rig.wait_for_frame(covered, "compare-highlighted-ring.png"));
      CHECK(rig.wait_for_frame(
          [&](const QImage& frame) {
            return compare::letter_at(frame, centre, compare::dot_radius,
                                      look) == compare::letters[on_top];
          },
          "compare-highlighted-letter.png"));
    }
    rig.state().compare().set().highlight(std::nullopt);
    for (const mov::view::StationRef& station : pair) {
      rig.state().compare().set().remove(compare::member_of(rig, station));
    }
  }
}

// Decision 161: a second click on Pilottown's gauge shows the two stations
// there; the one chosen is then drawn on top.
TEST_CASE("Pilottown's two stations can both be picked on the map",
          "[map-layers][here]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  const auto gauge = compare::ref<compare::Coops>("8760721");
  const auto twin = compare::ref<compare::Ndbc>("PILL1");
  const QGeoCoordinate where = compare::place_of(rig, gauge);
  // Left of where Details opens.
  const QPointF at{520, 400};
  rig.look_at(where, dot_zoom, at);
  const mov::app::Selection& selection = *rig.state().selection();
  const mov::app::StationsHere& here = *rig.state().stationsHere();
  REQUIRE(rig.wait_for_frame(
      [&](const QImage& frame) {
        return count_near(frame, rig.pixel_of(where), dot_half,
                          rig.token("coops")) >= 9;
      },
      "here-before.png"));
  rig.click_at(rig.scene_of(where));
  CHECK(selection.station() == gauge);
  CHECK_FALSE(here.isOpen());
  CHECK(rig.state().mapMarks()->selected().more == 1);
  rig.click_at(rig.scene_of(where));
  REQUIRE(here.isOpen());
  CHECK(rig.wait_for_settled_frames(20s));
  // Still open: the map did not move, though Details grew.
  REQUIRE(here.isOpen());
  CHECK(std::abs(rig.scene_of(where).x() - at.x()) < 1);
  rig.state().stationsHere()->choose(1);
  CHECK(selection.station() == twin);
  CHECK_FALSE(here.isOpen());
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return count_near(frame, rig.pixel_of(where), dot_half,
                          rig.token("ndbc")) >= 9;
      },
      "here-on-top.png"));
  // The map's own move closes them.
  rig.click_at(rig.scene_of(where));
  REQUIRE(here.isOpen());
  rig.look_at(where, dot_zoom + 0.5);
  CHECK(mov::test::drive_until([&] { return not here.isOpen(); }, 5s));
}

// For a human to look at: the list at Pilottown (2 stations), Fort Morgan (5)
// and Tampa (36), light and dark, at 1280 x 800 and 960 x 600, on OpenFreeMap's
// basemaps (network, so hidden). Saves here-<place>-<theme>-<size>.png.
TEST_CASE("Screenshots of the stations on top of each other",
          "[.][screenshot][here-screenshot]") {
  mov::test::require_maplibre_provider();
  using Theme = mov::app::Appearance::Theme;
  MapRig rig{{.real_basemaps = true, .answer = mov::test::providers::answer}};
  struct Place {
    const char* name;
    const char* station;
    double zoom_level;
  };
  struct Size {
    int width;
    int height;
  };
  mov::app::Selection& selection = *rig.state().selection();
  for (const Size size : {Size{.width = 1280, .height = 800},
                          Size{.width = 960, .height = 600}}) {
    rig.window().resize(size.width, size.height);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.map().height() == size.height; }, 5s));
    for (const bool dark : {false, true}) {
      rig.state().appearance()->setTheme(dark ? Theme::Dark : Theme::Light);
      for (const Place& place :
           {Place{.name = "pilottown", .station = "8760721", .zoom_level = 9},
            Place{.name = "5", .station = "8734383", .zoom_level = 5.1},
            Place{.name = "36", .station = "8726674", .zoom_level = 5.1}}) {
        const std::string name =
            std::format("here-{}-{}-{}x{}", place.name, dark ? "dark" : "light",
                        size.width, size.height);
        INFO(name);
        const auto station = compare::ref<compare::Coops>(place.station);
        rig.look_at(compare::place_of(rig, station), place.zoom_level,
                    {size.width * 0.33, size.height * 0.45});
        selection.select(station);
        CHECK(mov::test::drive_until(
            [&] {
              // Failed is an answer too: the recorded ones have no wind.
              const auto kind = rig.state().details()->kind();
              return kind == mov::app::Details::Kind::Ready or
                     kind == mov::app::Details::Kind::Failed;
            },
            30s));
        CHECK(rig.wait_for_settled_frames(15s));
        rig.state().stationsHere()->toggleSelected();
        CHECK(rig.state().stationsHere()->isOpen());
        if (not rig.wait_for_settled_frames(15s)) {
          WARN("The map was still changing after 15 s");
        }
        WARN("Screenshot: " << MapRig::save(rig.window().grabWindow(),
                                            (name + ".png").c_str())
                                   .toStdString());
        rig.state().stationsHere()->close();
        selection.clear();
      }
    }
  }
}

// For a human to look at: six compared stations on OpenFreeMap's light and
// dark basemaps (network, so hidden), zoomed out and in, one of them selected
// and one highlighted; then with high contrast, and on made-up imagery. Saves
// compare-marks-*.png.
TEST_CASE("Screenshots of the compared stations' marks",
          "[.][screenshot][compare-marks-screenshot]") {
  mov::test::require_maplibre_provider();
  using Theme = mov::app::Appearance::Theme;
  const auto shoot = [](MapRig& rig, const std::string& name) {
    if (not rig.wait_for_settled_frames(20s)) {
      WARN("The map was still changing after 20 s");
    }
    WARN("Screenshot: " << MapRig::save(
                               rig.window().grabWindow(),
                               ("compare-marks-" + name + ".png").c_str())
                               .toStdString());
  };
  const auto fill = [](MapRig& rig) {
    mov::app::CompareSet& set = rig.state().compare().set();
    set.add(compare::ref<compare::Coops>("8761724"));  // Grand Isle
    set.add(compare::ref<compare::Coops>("8761305"));  // Shell Beach
    set.add(compare::ref<compare::Coops>("8747437"));  // Bay Waveland
    set.add(compare::ref<compare::Coops>("8760922"));  // Pilots Station East
    set.add(compare::ref<compare::Coops>("8735180"));  // Dauphin Island
    set.add(compare::ref<compare::Ndbc>("42040"));     // a buoy
  };
  {
    MapRig rig{{.real_basemaps = true, .answer = mov::test::providers::answer}};
    fill(rig);
    const auto shell_beach = compare::ref<compare::Coops>("8761305");
    for (const bool dark : {false, true}) {
      rig.state().appearance()->setTheme(dark ? Theme::Dark : Theme::Light);
      const std::string theme = dark ? "dark" : "light";
      rig.state().selection()->clear();
      rig.state().compare().set().highlight(std::nullopt);
      rig.look_at(QGeoCoordinate{29.6, -89.0}, 6);
      shoot(rig, theme + "-far");
      rig.look_at(QGeoCoordinate{29.7, -89.0}, 8.6);
      shoot(rig, theme + "-out");
      rig.look_at(QGeoCoordinate{29.95, -89.2}, 10.4);
      shoot(rig, theme + "-in");
      rig.state().selection()->select(shell_beach);
      const auto bay_waveland = compare::ref<compare::Coops>("8747437");
      rig.state().compare().set().highlight(
          compare::member_of(rig, bay_waveland));
      // Both left of the Details panel.
      rig.look_at(QGeoCoordinate{29.7, -89.0}, 8.6);
      shoot(rig, theme + "-out-selected-B-highlighted-C");
      rig.state().selection()->clear();
      rig.look_at(compare::place_of(rig, bay_waveland), 10.4);
      shoot(rig, theme + "-in-highlighted-C");
    }
    rig.state().appearance()->setTheme(Theme::Light);
    rig.set_high_contrast(true);
    shoot(rig, "light-in-high-contrast");
  }
  const compare::Imagery imagery;
  MapRig rig{{.light_basemap = imagery.url()}};
  rig.state().compare().set().add(compare::gauge());
  rig.look_at(compare::place_of(rig, compare::gauge()), glyph_zoom);
  shoot(rig, "imagery");
}

// For a human to look at: Compare of the two stations of one IMEDS file, whose
// first two lines alone say that it is a water level in meters, on the map and
// expanded, then of a file that says nothing. On OpenFreeMap's basemaps
// (network), so hidden. Saves one-file-*.png.
TEST_CASE("Screenshots of the compared stations of one file",
          "[.][screenshot][one-file-screenshot]") {
  mov::test::require_maplibre_provider();
  using Theme = mov::app::Appearance::Theme;
  MapRig rig{{.real_basemaps = true, .answer = mov::test::providers::answer}};
  mov::app::ComparePanel& panel = *rig.state().comparePanel();
  auto* const expanded =
      rig.window().findChild<QObject*>(QStringLiteral("expandedChart"));
  auto* const button =
      rig.window().findChild<QQuickItem*>(QStringLiteral("expandButton"));
  REQUIRE(expanded != nullptr);
  REQUIRE(button != nullptr);
  const auto shoot = [&rig](const std::string& name) {
    if (not rig.wait_for_settled_frames(20s)) {
      WARN("The map was still changing after 20 s");
    }
    WARN("Screenshot: " << MapRig::save(rig.window().grabWindow(),
                                        ("one-file-" + name + ".png").c_str())
                               .toStdString());
  };
  const auto compare_both = [&](mov::view::LayerId layer) {
    static_cast<void>(rig.state().compare().set().clear());
    for (const std::uint32_t station : {0U, 1U}) {
      rig.state().compare().set().add(
          mov::view::ProjectStationRef{.layer = layer, .station = station});
    }
    panel.setComparing(true);
    REQUIRE(mov::test::drive_until([&] { return panel.allLoaded(); }, 30s));
  };
  rig.look_at(QGeoCoordinate{41.5, -68.0}, 5);
  compare_both(mov::test::app::add_project(
      *rig.state().projectLayers(),
      "../../MetOceanViewer/function_tests/ReadIMEDS/mllw.imeds",
      QStringLiteral("mllw.imeds")));
  for (const bool dark : {false, true}) {
    rig.state().appearance()->setTheme(dark ? Theme::Dark : Theme::Light);
    const std::string theme = dark ? "dark" : "light";
    shoot(theme);
    REQUIRE(QMetaObject::invokeMethod(button, "click"));
    shoot(theme + "-expanded");
    REQUIRE(QMetaObject::invokeMethod(expanded, "close"));
  }
  rig.state().appearance()->setTheme(Theme::Light);
  rig.look_at(QGeoCoordinate{30.3, -86.0}, 6);
  compare_both(mov::test::app::add_table(
      *rig.state().projectLayers(), mov::test::app::gauges_without_a_word(),
      QStringLiteral("heights.imeds")));
  shoot("light-without-a-word");
}

// Add data in the main window (docs/gui-design.md §4.9): a project's
// stations on the map in its palette color, below the catalogs'; for
// review, the drop overlay during a drag, the dialog with files under way
// and the project's Data row.
TEST_CASE("A project's stations are drawn in its palette color",
          "[map-layers][add_data]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  const QUrl imeds = QUrl::fromLocalFile(QString::fromStdU16String(
      mov::test::fixture("io/imeds/msl_small.imeds").u16string()));
  QQuickWindow& window = rig.window();

  // The overlay during a drag over the map.
  QMimeData mime;
  mime.setUrls({imeds});
  const QPoint middle{window.width() / 2, window.height() / 2};
  REQUIRE(QWindowSystemInterface::handleDrag(&window, &mime, middle,
                                             Qt::CopyAction, Qt::LeftButton,
                                             Qt::NoModifier)
              .isAccepted());
  auto* const overlay =
      window.findChild<QQuickItem*>(QStringLiteral("dropOverlay"));
  REQUIRE(overlay != nullptr);
  REQUIRE(mov::test::drive_until([&] { return overlay->isVisible(); }, 5s));
  WARN("Screenshot: "
       << MapRig::save(window.grabWindow(), "add-data-drop.png").toStdString());
  static_cast<void>(QWindowSystemInterface::handleDrag(
      &window, nullptr, QPoint{}, Qt::IgnoreAction, Qt::NoButton,
      Qt::NoModifier));

  // The netCDF queue, held by a task that waits for its release: the
  // files wait behind it.
  auto released = std::make_shared<std::atomic<bool>>(false);
  const auto hold_queue = [&] {
    released->store(false);
    return rig.root().netcdf().read([released](const mov::io::ReadContext& ctx)
                                        -> std::expected<bool, mov::io::Error> {
      while (not *released and not ctx.stop.stop_requested()) {
        std::this_thread::yield();
      }
      return true;
    });
  };
  mov::app::AddData& add = *rig.state().addData();
  const QUrl mllw = QUrl::fromLocalFile(QString::fromStdU16String(
      mov::test::fixture("io/imeds/mllw_small.imeds").u16string()));

  // A slow silent add: after a second, its progress toast (decision 110).
  {
    const auto holding = hold_queue();
    add.addFiles({mllw});
    REQUIRE(mov::test::drive_until(
        [&] { return rig.state().notifications()->rowCount({}) == 1; }, 5s));
    static_cast<void>(mov::test::drive_until([] { return false; }, 300ms));
    WARN("Screenshot: " << MapRig::save(window.grabWindow(),
                                        "add-data-toast.png")
                               .toStdString());
    *released = true;
    REQUIRE(
        mov::test::drive_until([&] { return add.pendingCount() == 0; }, 30s));
  }
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  REQUIRE(projects.count() == 1);
  projects.remove(0);

  // The dialog with files under way: a folder opens it, then two IMEDS
  // files are read on a pool whose threads are all held, so the reads,
  // admitted, run until it is released.
  const mov::test::ScratchDir folder;
  add.addFiles({QUrl::fromLocalFile(
      QString::fromStdU16String(folder.path().u16string()))});
  REQUIRE(add.dialogOpen());
  QThreadPool& pool = *QThreadPool::globalInstance();
  released->store(false);
  auto held = std::make_shared<std::atomic<int>>(0);
  std::vector<QFuture<void>> holds;
  holds.reserve(static_cast<std::size_t>(pool.maxThreadCount()));
  for (int i = 0; i < pool.maxThreadCount(); ++i) {
    holds.push_back(QtConcurrent::run(&pool, [released, held] {
      held->fetch_add(1);
      while (not *released) {
        std::this_thread::yield();
      }
    }));
  }
  REQUIRE(mov::test::drive_until(
      [&] { return held->load() == pool.maxThreadCount(); }, 5s));
  add.addFiles({imeds, mllw});
  const auto status_of = [&](int row) {
    return add.files()->files()[static_cast<std::size_t>(row)].status;
  };
  REQUIRE(mov::test::drive_until(
      [&] {
        return add.files()->rowCount({}) == 3 and
               status_of(1) == mov::view::AddStatus::reading and
               status_of(2) == mov::view::AddStatus::reading;
      },
      5s));
  // Its enter transition done, the bars running.
  static_cast<void>(mov::test::drive_until([] { return false; }, 500ms));
  WARN("Screenshot: " << MapRig::save(window.grabWindow(),
                                      "add-data-progress.png")
                             .toStdString());
  *released = true;
  REQUIRE(mov::test::drive_until([&] { return add.pendingCount() == 0; }, 30s));
  add.closeDialog();
  // In the order the files came: msl_small.imeds first, in the first
  // palette slot.
  REQUIRE(projects.count() == 2);
  using ProjectRole = mov::app::ProjectLayerListModel::Role;
  CHECK(projects.data(projects.index(0), ProjectRole::NameRole).toString() ==
        QStringLiteral("msl_small.imeds"));
  CHECK(projects.data(projects.index(0), ProjectRole::LayerColorRole)
            .value<mov::app::LayerColor>()
            .slot() == 0);
  projects.remove(1);

  // Its first station in its palette color, over the CO-OPS gauge at the
  // same place: the project layers are drawn above the catalogs (decision
  // 108).
  const QGeoCoordinate station{39.355, -74.4183};
  rig.look_at(station, dot_zoom);
  const QColor ring{QStringLiteral("#c82a70")};  // Tokens.projectPalette[0]
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return count_near(frame, rig.pixel_of(station), 7, ring, 12) >= 8;
      },
      "project-layer-failed.png"));

  // The search limited to the projects (decision 109).
  rig.state().stationSearch()->setScopeIndex(
      static_cast<int>(mov::app::StationSearch::scopeNames().indexOf(
          QStringLiteral("Projects"))));
  auto* const field =
      window.findChild<QQuickItem*>(QStringLiteral("searchField"));
  REQUIRE(field != nullptr);
  window.requestActivate();
  field->forceActiveFocus();
  REQUIRE(field->setProperty("text", QStringLiteral("NOAA")));
  REQUIRE(rig.state().stationSearch()->resultCount() == 2);
  static_cast<void>(rig.wait_for_settled_frames(5s));
  WARN(
      "Screenshot: " << MapRig::save(window.grabWindow(), "search-projects.png")
                            .toStdString());
  REQUIRE(field->setProperty("text", QString{}));
  rig.state().stationSearch()->setScopeIndex(0);
  field->setFocus(false);

  // For review: Zoom to shows both stations, their rings over the
  // catalogs' markers, beside the project's Data row.
  rig.state().sidePanel()->setOpen(true);
  projects.zoomTo(0);
  static_cast<void>(rig.wait_for_settled_frames(20s));
  WARN("Screenshot: "
       << MapRig::save(window.grabWindow(), "project-layer.png").toStdString());
}

// Three layers of one file (docs/phase6-design.md §2.2): the innermost ring is
// the first layer's, the others go round it, each in its layer's color.
TEST_CASE("Stations at one place stand in nested rings",
          "[map-layers][nested_rings]") {
  mov::test::require_maplibre_provider();
  // Over imagery the rings are filled: the inner ones must be on top.
  const bool imagery = GENERATE(false, true);
  CAPTURE(imagery);
  MapRig rig{imagery
                 ? MapRigOptions{.stored_mapbox_token = startup::stored_token,
                                 .stored_basemap =
                                     mov::view::Basemap::mapbox_satellite}
                 : MapRigOptions{}};
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  for (const char* const name : {"first", "second", "third"}) {
    mov::test::app::add_project(projects, "io/imeds/msl_small.imeds",
                                QString::fromLatin1(name));
  }
  // Colors that nothing else on the map has.
  const std::array colors{QColor{0xff, 0x00, 0xff}, QColor{0x00, 0xaa, 0x00},
                          QColor{0x00, 0x00, 0xff}};
  for (int row = 0; row < 3; ++row) {
    projects.setOwnColor(row, colors.at(static_cast<std::size_t>(row)).name());
  }
  const QGeoCoordinate station{39.355, -74.4183};
  rig.look_at(station, dot_zoom);
  const double ratio = rig.window().devicePixelRatio();
  // In the ring of `step`, half way through its stroke, right of the station.
  const auto on_ring = [&](std::size_t step) {
    // Qt Location's zoom level is the style zoom plus one.
    const auto zoom = mov::view::StyleZoom::make(dot_zoom - 1).value();
    const double radius =
        mov::view::project_radius(
            zoom, mov::test::must(mov::view::RingStep::make(step)))
            .value();
    return rig.pixel_of(station) +
           QPoint{static_cast<int>(std::lround((radius - 1.0) * ratio)), 0};
  };
  const auto shows = [&](const QImage& frame, std::size_t step,
                         const QColor& color) {
    return count_near(frame, on_ring(step), 1, color, 40) >= 2;
  };

  SECTION("three, each in its color") {
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          return shows(frame, 0, colors[0]) and shows(frame, 1, colors[1]) and
                 shows(frame, 2, colors[2]);
        },
        "nested-rings-failed.png"));
    WARN("Screenshot: " << MapRig::save(rig.window().grabWindow(),
                                        imagery ? "nested-rings-imagery.png"
                                                : "nested-rings.png")
                               .toStdString());
  }
  SECTION("two, once one is hidden") {
    projects.setShown(1, false);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          return shows(frame, 0, colors[0]) and shows(frame, 1, colors[2]) and
                 not shows(frame, 2, colors[2]);
        },
        "nested-rings-two-failed.png"));
  }
  SECTION("a click on the outermost selects its station") {
    const double outer = mov::view::project_radius(
                             mov::view::StyleZoom::make(dot_zoom - 1).value(),
                             mov::view::RingStep::all.back())
                             .value();
    rig.click_at(rig.scene_of(station) + QPointF{outer - 1.0, 0.0});
    const mov::view::StationRef selected =
        mov::test::must(rig.state().selection()->station());
    const auto* const ref =
        std::get_if<mov::view::ProjectStationRef>(&selected);
    REQUIRE(ref != nullptr);
    CHECK(ref->layer == projects.layers()[2].id);
  }
}

// A mark is a disc in its class's color, larger the farther the class is from
// none; where the model is dry it is an empty ring.
TEST_CASE("High-water marks are drawn by their class", "[map-layers][marks]") {
  mov::test::require_maplibre_provider();
  const bool dark = GENERATE(false, true);
  CAPTURE(dark);
  MapRig rig;
  rig.state().appearance()->setTheme(dark ? mov::app::Appearance::Theme::Dark
                                          : mov::app::Appearance::Theme::Light);
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  using mov::test::app::mark_at;
  // Off the coast, clear of every catalog station: the highest class, a dry
  // one, and one next to the middle.
  constexpr double lat = 27.9;
  const auto id = mov::test::app::add_marks(
      projects, QStringLiteral("Ivan"),
      {mark_at({.lat = lat, .lon = -86.52}, 5.0),
       mark_at({.lat = lat, .lon = -86.5}, std::nullopt),
       mark_at({.lat = lat, .lon = -86.48}, 2.8)});
  const std::array<QGeoCoordinate, 3> at{QGeoCoordinate{lat, -86.52},
                                         QGeoCoordinate{lat, -86.5},
                                         QGeoCoordinate{lat, -86.48}};
  rig.look_at(at[1], 13);
  const auto ramp = rig.colors("hwmClasses");
  REQUIRE(ramp.size() == 8);
  const QColor dry = rig.token("hwmDry");
  const QColor ground = dark ? dark_background : light_background;
  // How far to the right of a mark its color reaches, in logical pixels.
  const auto reach = [&](const QImage& frame, std::size_t mark,
                         const QColor& color) {
    const double ratio = rig.window().devicePixelRatio();
    const QPoint from = rig.pixel_of(at.at(mark));
    int last = 0;
    for (int x = 0; x < static_cast<int>(16 * ratio); ++x) {
      if (near_colour(frame.pixelColor(from + QPoint{x, 0}), color, 12)) {
        last = x;
      }
    }
    return last / ratio;
  };
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return near_colour(frame.pixelColor(rig.pixel_of(at[0])), ramp[7],
                           12) and
               near_colour(frame.pixelColor(rig.pixel_of(at[2])), ramp[4],
                           12) and
               // The ring, and the map in it.
               near_colour(frame.pixelColor(rig.pixel_of(at[1])), ground,
                           12) and
               reach(frame, 1, dry) >= 3.0 and
               reach(frame, 0, ramp[7]) >= reach(frame, 2, ramp[4]) + 2.0;
      },
      "marks-failed.png"));

  SECTION("an edit of the classes recolors the map") {
    auto& form = *rig.state().hwmClassesForm();
    form.open(mov::app::LayerKey{id});
    form.limits()->type(6, QStringLiteral("3"));
    REQUIRE(form.apply());
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          return near_colour(frame.pixelColor(rig.pixel_of(at[0])), ramp[6],
                             12);
        },
        "marks-edited-failed.png"));
  }
  SECTION("hidden, they go") {
    projects.setShown(0, false);
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          return std::ranges::all_of(at, [&](const QGeoCoordinate& where) {
            return near_colour(frame.pixelColor(rig.pixel_of(where)), ground,
                               12);
          });
        },
        "marks-hidden-failed.png"));
  }
  SECTION("a click selects one, and rings it") {
    rig.click_at(rig.scene_of(at[2]));
    CHECK(rig.state().selection()->mark() ==
          mov::view::HwmRef{.layer = id, .mark = 2});
    CHECK(rig.state().hwmCard()->active());
    // From the disc's own size on: a middle one is not in a gauge's ring.
    CHECK(rig.wait_for_frame(
        [&](const QImage& frame) {
          const double ring = reach(frame, 2, rig.token("selectionRing"));
          return ring > 0.0 and ring <= 13.0;
        },
        "marks-selected-failed.png"));
  }
}

// Of marks at one place the first is on top, whichever is the larger, and the
// first layer's over a later one's: what a click selects is what is seen.
TEST_CASE("Of marks at one place the first is drawn on top",
          "[map-layers][marks]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  using mov::test::app::mark_at;
  constexpr double lat = 27.9;
  const QGeoCoordinate small_first{lat, -86.52};
  const QGeoCoordinate large_first{lat, -86.5};
  const auto of = [](const QGeoCoordinate& at, double modeled) {
    return mark_at({.lat = at.latitude(), .lon = at.longitude()}, modeled);
  };
  constexpr double middle = 2.8;
  constexpr double highest = 5.0;
  constexpr double lowest = 0.5;
  const auto id = mov::test::app::add_marks(
      projects, QStringLiteral("First"),
      {of(small_first, middle), of(small_first, highest),
       of(large_first, highest), of(large_first, middle)});
  mov::test::app::add_marks(projects, QStringLiteral("Second"),
                            {of(small_first, lowest), of(large_first, lowest)});
  rig.look_at(large_first, 13);
  const auto ramp = rig.colors("hwmClasses");
  REQUIRE(ramp.size() == 8);
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return near_colour(frame.pixelColor(rig.pixel_of(small_first)), ramp[4],
                           12) and
               near_colour(frame.pixelColor(rig.pixel_of(large_first)), ramp[7],
                           12);
      },
      "marks-coincident-failed.png"));
  rig.click_at(rig.scene_of(small_first));
  CHECK(rig.state().selection()->mark() ==
        mov::view::HwmRef{.layer = id, .mark = 0});
  rig.click_at(rig.scene_of(large_first));
  CHECK(rig.state().selection()->mark() ==
        mov::view::HwmRef{.layer = id, .mark = 2});

  // The one that is chosen comes over the first, the smaller one too, and goes
  // with its layer.
  rig.state().selection()->select(mov::view::HwmRef{.layer = id, .mark = 1});
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return near_colour(frame.pixelColor(rig.pixel_of(small_first)), ramp[7],
                           12);
      },
      "marks-coincident-chosen-failed.png"));
  projects.setShown(0, false);
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return near_colour(frame.pixelColor(rig.pixel_of(small_first)), ramp[0],
                           12);
      },
      "marks-coincident-hidden-failed.png"));
}

// Over imagery the rings of the project's stations are filled; the fill lies
// under the marks, so a mark in a ring is seen, and so is the ring.
TEST_CASE("A mark in a station's ring is seen over satellite imagery",
          "[map-layers][marks][mapbox-styles]") {
  mov::test::require_maplibre_provider();
  MapRig rig{{.stored_mapbox_token = startup::stored_token,
              .stored_basemap = mov::view::Basemap::mapbox_satellite}};
  REQUIRE(rig.state().mapSettings()->imagery());
  rig.layers().set_shown({});
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  const mov::core::LatLon place{.lat = 29, .lon = -90};
  static_cast<void>(mov::test::app::add_table(
      projects, mov::test::app::table_of_values_above_msl(),
      QStringLiteral("Run")));
  mov::test::app::add_marks(projects, QStringLiteral("Ivan"),
                            {mov::test::app::mark_at(place, 2.8)});
  const QGeoCoordinate at{place.lat, place.lon};
  rig.look_at(at, 13);
  const auto ramp = rig.colors("hwmClasses");
  const auto palette = rig.colors("projectPalette");
  REQUIRE(ramp.size() == 8);
  REQUIRE_FALSE(palette.isEmpty());
  // Imagery has the light theme's colors, which the rig starts in.
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        const QPoint centre = rig.pixel_of(at);
        const double ratio = rig.window().devicePixelRatio();
        const auto ring = std::views::iota(static_cast<int>(6 * ratio),
                                           static_cast<int>(12 * ratio));
        return near_colour(frame.pixelColor(centre), ramp[4], 12) and
               std::ranges::any_of(ring, [&](int x) {
                 return near_colour(frame.pixelColor(centre + QPoint{x, 0}),
                                    palette[0], 12);
               });
      },
      "marks-in-ring-satellite-failed.png"));

  // Without the mark the ring is filled: the ground may have any color.
  projects.setShown(1, false);
  CHECK(rig.wait_for_frame(
      [&](const QImage& frame) {
        return near_colour(frame.pixelColor(rig.pixel_of(at)), Qt::white, 12);
      },
      "ring-filled-satellite-failed.png"));
}

namespace {

/// The item named `name` that shows in `within`: a Repeater's rows are nobody's
/// QObject children.
QQuickItem* shown_item(const QQuickItem& within, const QString& name) {
  for (QQuickItem* const child : within.childItems()) {
    QQuickItem* const found =
        child->objectName() == name ? child : shown_item(*child, name);
    if (found != nullptr) {
      return found;
    }
  }
  return nullptr;
}

}  // namespace

// For review: the menu of a project layer and the dialogs it opens
// (docs/phase6-design.md §2.1), as layer-<what>-<size>-<light|dark>.png.
// Hidden: 36 pictures; run it by name.
TEST_CASE("Screenshots of a project layer's menu and dialogs",
          "[.][screenshot][layer-screenshot]") {
  mov::test::require_maplibre_provider();
  MapRig rig;
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  const auto shift = [&](double metres, std::chrono::milliseconds later) {
    const mov::app::ProjectLayer& layer = projects.layers().back();
    auto fields = stations_of(layer)->set().series.fields();
    if (metres != 0.0) {
      fields.columns[0].shift = mov::core::Raise{
          mov::core::Length::in(metres, mov::core::LengthUnit::meter)};
    }
    fields.later = later;
    const auto accepted = projects.set_series(layer.id, std::move(fields));
    REQUIRE(accepted);
  };
  const auto add = [&](const char* name) {
    static_cast<void>(mov::test::app::add_table(
        projects, mov::test::app::run_table(), QString::fromLatin1(name)));
  };
  add("Fine mesh");
  add("Coarse mesh");
  shift(0.12, 0ms);
  add("ivan_sensitivity_levee_marsh_fort.61.nc");
  shift(0.0, 1h);
  mov::test::app::add_project(projects, "io/imeds/msl_small.imeds",
                              QStringLiteral("pensacola_usace.imeds"));
  for (int row = 0; row < 3; ++row) {
    projects.setModel(row, true);
  }
  projects.setShown(3, false);
  rig.look_at(QGeoCoordinate{30.3, -87.6}, 9);

  QQuickWindow& window = rig.window();
  const auto object = [&window](const char* name) {
    auto* const found = window.findChild<QObject*>(QString::fromLatin1(name));
    INFO(name);
    REQUIRE(found != nullptr);
    return found;
  };
  const auto open = [](QObject& popup) {
    REQUIRE(QMetaObject::invokeMethod(&popup, "open"));
    REQUIRE(mov::test::drive_until(
        [&] { return popup.property("opened").toBool(); }, 5s));
  };
  const auto close = [](QObject& popup) {
    REQUIRE(QMetaObject::invokeMethod(&popup, "close"));
    REQUIRE(mov::test::drive_until(
        [&] { return not popup.property("visible").toBool(); }, 5s));
  };
  const mov::app::LayerKey layer{projects.layers()[1].id};
  for (const QSize size : {QSize{1280, 800}, QSize{960, 600}}) {
    window.resize(size);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.map().height() == size.height(); }, 5s));
    rig.state().sidePanel()->setOpen(true);
    for (const bool dark : {false, true}) {
      rig.state().appearance()->setTheme(
          dark ? mov::app::Appearance::Theme::Dark
               : mov::app::Appearance::Theme::Light);
      const auto shoot = [&](const char* what) {
        REQUIRE(rig.wait_for_settled_frames(10s));
        const std::string name =
            std::format("layer-{}-{}x{}-{}.png", what, size.width(),
                        size.height(), dark ? "dark" : "light");
        WARN("Screenshot: "
             << MapRig::save(window.grabWindow(), name.c_str()).toStdString());
      };
      const auto* const row =
          shown_item(*window.contentItem(), QStringLiteral("projectRow1"));
      REQUIRE(row != nullptr);
      auto* const menu = row->findChild<QObject*>("projectMenu");
      REQUIRE(menu != nullptr);
      open(*menu);
      auto* const colors = menu->findChild<QObject*>("colorMenu");
      REQUIRE(colors != nullptr);
      REQUIRE(menu->setProperty("currentIndex", 1));
      shoot("menu");
      open(*colors);
      shoot("colors");
      close(*colors);
      auto* const lines = menu->findChild<QObject*>("lineStyleMenu");
      REQUIRE(lines != nullptr);
      REQUIRE(menu->setProperty("currentIndex", 2));
      open(*lines);
      shoot("line-styles");
      close(*lines);
      close(*menu);
      for (const auto& [name, what] : {std::pair{"shiftDialog", "shift"},
                                       std::pair{"unitsDialog", "units"}}) {
        auto* const dialog = object(name);
        REQUIRE(QMetaObject::invokeMethod(dialog, "edit",
                                          Q_ARG(mov::app::LayerKey, layer)));
        REQUIRE(mov::test::drive_until(
            [&] { return dialog->property("opened").toBool(); }, 5s));
        shoot(what);
        if (std::string_view{what} == "shift") {
          rig.state().shiftForm()->setOnAnotherDatum(true);
          rig.state().shiftForm()->setAmount(QStringLiteral("0.12"));
          rig.state().shiftForm()->setDatumIndex(0);
          rig.state().shiftForm()->setLater(QStringLiteral("-90"));
          rig.state().shiftForm()->setLaterUnit(1);
          shoot("shift-filled");
          rig.state().shiftForm()->setAmount(QStringLiteral("0.12 m"));
          shoot("shift-problem");
        } else {
          rig.state().unitsForm()->setColumn(2);
          shoot("units-stated");
        }
        close(*dialog);
      }
      auto* const rename = object("renameDialog");
      REQUIRE(QMetaObject::invokeMethod(rename, "edit",
                                        Q_ARG(mov::app::LayerKey, layer)));
      REQUIRE(mov::test::drive_until(
          [&] { return rename->property("opened").toBool(); }, 5s));
      shoot("rename");
      close(*rename);
    }
  }
}

namespace {

// `count` marks along the lines between `turns`, with errors that swing between
// about -1.2 and +1.7 m, and every ninth dry.
void marks_along(std::vector<mov::core::HighWaterMark>& marks,
                 std::size_t count, const std::vector<mov::core::LatLon>& turns,
                 double middle) {
  const auto legs = static_cast<double>(turns.size() - 1);
  for (std::size_t i = 0; i < count; ++i) {
    const double along =
        legs * static_cast<double>(i) / static_cast<double>(count);
    const auto leg = static_cast<std::size_t>(along);
    const double t = along - static_cast<double>(leg);
    const double error =
        middle + (0.55 * std::sin(1.7 * static_cast<double>(marks.size())));
    marks.push_back(mov::test::app::mark_at(
        {.lat = std::lerp(turns[leg].lat, turns[leg + 1].lat, t),
         .lon = std::lerp(turns[leg].lon, turns[leg + 1].lon, t)},
        marks.size() % 9 == 4 ? std::nullopt : std::optional{2.77 + error}));
  }
}

// 116 marks round Pensacola Bay, as many as the drawing of the design has.
[[nodiscard]] std::vector<mov::core::HighWaterMark> marks_of_the_bay() {
  std::vector<mov::core::HighWaterMark> marks;
  marks_along(marks, 26,
              {{.lat = 30.51, .lon = -87.19},
               {.lat = 30.43, .lon = -87.17},
               {.lat = 30.36, .lon = -87.31}},
              0.9);
  marks_along(marks, 10,
              {{.lat = 30.49, .lon = -87.14}, {.lat = 30.44, .lon = -87.12}},
              0.4);
  marks_along(marks, 30,
              {{.lat = 30.32, .lon = -87.29},
               {.lat = 30.33, .lon = -87.1},
               {.lat = 30.36, .lon = -86.92}},
              -0.2);
  marks_along(marks, 24,
              {{.lat = 30.35, .lon = -87.18},
               {.lat = 30.37, .lon = -87.04},
               {.lat = 30.4, .lon = -86.86}},
              -0.1);
  marks_along(marks, 16,
              {{.lat = 30.28, .lon = -87.56}, {.lat = 30.31, .lon = -87.35}},
              0.3);
  marks_along(marks, 10,
              {{.lat = 30.4, .lon = -87.07}, {.lat = 30.46, .lon = -87.02}},
              -0.4);
  return marks;
}

}  // namespace

// For a human to look at, beside the drawings of the design: the marks with
// their legend, one's card and the classes' dialog, on OpenFreeMap's basemaps
// (network), as marks-<what>-<size>-<light|dark>.png. Hidden: 16 pictures; run
// it by name.
TEST_CASE("Screenshots of high-water marks",
          "[.][screenshot][marks-screenshot]") {
  mov::test::require_maplibre_provider();
  MapRig rig{MapRigOptions{.real_basemaps = true}};
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  const auto id = mov::test::app::add_marks(
      projects, QStringLiteral("Ivan high-water marks"), marks_of_the_bay());
  static_cast<void>(mov::test::app::add_table(
      projects, mov::test::app::run_table(), QStringLiteral("Fine mesh")));
  QQuickWindow& window = rig.window();
  auto* const dialog =
      window.findChild<QObject*>(QStringLiteral("classesDialog"));
  REQUIRE(dialog != nullptr);
  for (const QSize size : {QSize{1280, 800}, QSize{960, 600}}) {
    window.resize(size);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.map().height() == size.height(); }, 5s));
    for (const bool dark : {false, true}) {
      rig.state().appearance()->setTheme(
          dark ? mov::app::Appearance::Theme::Dark
               : mov::app::Appearance::Theme::Light);
      rig.look_at(QGeoCoordinate{30.36, -87.15}, 11);
      const auto shoot = [&](const char* what) {
        static_cast<void>(rig.wait_for_settled_frames(30s));
        const std::string name =
            std::format("marks-{}-{}x{}-{}.png", what, size.width(),
                        size.height(), dark ? "dark" : "light");
        WARN("Screenshot: "
             << MapRig::save(window.grabWindow(), name.c_str()).toStdString());
      };
      rig.state().sidePanel()->setOpen(true);
      shoot("map");
      REQUIRE(QMetaObject::invokeMethod(
          dialog, "edit", Q_ARG(mov::app::LayerKey, mov::app::LayerKey{id})));
      REQUIRE(mov::test::drive_until(
          [&] { return dialog->property("opened").toBool(); }, 5s));
      rig.state().hwmClassesForm()->limits()->type(2, QStringLiteral("-1.2"));
      shoot("classes");
      REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
      REQUIRE(mov::test::drive_until(
          [&] { return not dialog->property("visible").toBool(); }, 5s));
      rig.state().sidePanel()->setOpen(false);
      rig.state().selection()->select(
          mov::view::HwmRef{.layer = id, .mark = 9});
      shoot("card");
      rig.state().selection()->select(
          mov::view::HwmRef{.layer = id, .mark = 4});
      shoot("card-dry");
      rig.state().selection()->clear();
    }
  }
}

namespace {

// `marks`, with the observed heights spread over 1 to 4.4 m, and their errors
// as they were.
[[nodiscard]] std::vector<mov::core::HighWaterMark> with_spread_heights(
    std::vector<mov::core::HighWaterMark> marks) {
  std::ranges::for_each(marks, [i = 0](mov::core::HighWaterMark& mark) mutable {
    const double observed = 1.0 + (3.4 * std::fmod(0.618 * i++, 1.0));
    const auto error = mov::core::modeled_error(mark);
    mark.observed = mov::test::app::metres(observed);
    if (error) {
      mark.modeled = mov::core::Wet{mark.observed + *error};
    }
  });
  return marks;
}

}  // namespace

// For a human to look at, beside the drawings of the design: the scatter plot
// in the card and expanded, on OpenFreeMap's basemaps (network), as
// scatter-<what>-<size>-<light|dark>.png. Hidden; run it by name.
TEST_CASE("Screenshots of the scatter plot of high-water marks",
          "[.][screenshot][scatter-screenshot]") {
  mov::test::require_maplibre_provider();
  MapRig rig{MapRigOptions{.real_basemaps = true}};
  mov::app::ProjectLayerListModel& projects = *rig.state().projectLayers();
  mov::app::HwmPlotPanel& panel = *rig.state().hwmPlot();
  const auto few = with_spread_heights(marks_of_the_bay());
  std::vector<mov::core::HighWaterMark> many;
  std::ranges::for_each(std::views::iota(0, 87), [&](int) {
    std::ranges::copy(few, std::back_inserter(many));
  });
  std::ranges::for_each(many, [i = 0](mov::core::HighWaterMark& mark) mutable {
    const auto* const wet = std::get_if<mov::core::Wet>(&mark.modeled);
    const double off = 0.9 * std::sin(12.9 * i);
    mark.observed =
        mark.observed + mov::test::app::metres(0.6 * std::cos(7.7 * i++));
    if (wet != nullptr) {
      mark.modeled =
          mov::core::Wet{mark.observed + mov::test::app::metres(off)};
    }
  });
  auto dry = few;
  std::ranges::for_each(dry, [](mov::core::HighWaterMark& mark) {
    mark.modeled = mov::core::Dry{};
  });
  const std::array layers{
      std::pair{"few",
                mov::test::app::add_marks(
                    projects, QStringLiteral("Ivan high-water marks"), few)},
      std::pair{"many", mov::test::app::add_marks(
                            projects, QStringLiteral("10,092 marks"), many)},
      std::pair{"dry", mov::test::app::add_marks(
                           projects, QStringLiteral("Dry everywhere"), dry)},
      std::pair{"one", mov::test::app::add_marks(projects,
                                                 QStringLiteral("One wet mark"),
                                                 {few[0], few[4]})}};
  // Only the first on the map.
  std::ranges::for_each(std::array{1, 2, 3},
                        [&](int row) { projects.setShown(row, false); });
  QQuickWindow& window = rig.window();
  auto* const expanded =
      window.findChild<QObject*>(QStringLiteral("expandedPlotDialog"));
  REQUIRE(expanded != nullptr);
  for (const QSize size : {QSize{1280, 800}, QSize{960, 600}}) {
    window.resize(size);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.map().height() == size.height(); }, 5s));
    for (const bool dark : {false, true}) {
      rig.state().appearance()->setTheme(
          dark ? mov::app::Appearance::Theme::Dark
               : mov::app::Appearance::Theme::Light);
      rig.look_at(QGeoCoordinate{30.36, -87.15}, 11);
      const auto shoot = [&](const std::string& what) {
        static_cast<void>(rig.wait_for_settled_frames(30s));
        const std::string name =
            std::format("scatter-{}-{}x{}-{}.png", what, size.width(),
                        size.height(), dark ? "dark" : "light");
        WARN("Screenshot: "
             << MapRig::save(window.grabWindow(), name.c_str()).toStdString());
      };
      for (const auto& [name, id] : layers) {
        panel.open(id);
        // The third mark from the lowest.
        std::ranges::for_each(std::views::iota(0, 3), [&](int) {
          panel.step(mov::app::HwmPlotPanel::Step::Right);
        });
        shoot(std::string{name} + "-card");
        if (not panel.lines().plotted) {
          continue;
        }
        REQUIRE(QMetaObject::invokeMethod(expanded, "open"));
        REQUIRE(mov::test::drive_until(
            [&] { return expanded->property("opened").toBool(); }, 5s));
        panel.step(mov::app::HwmPlotPanel::Step::First);
        panel.step(mov::app::HwmPlotPanel::Step::Right);
        shoot(std::string{name} + "-expanded");
        REQUIRE(QMetaObject::invokeMethod(expanded, "close"));
        REQUIRE(mov::test::drive_until(
            [&] { return not expanded->property("visible").toBool(); }, 5s));
      }
      panel.close();
      // The way there, from a mark's card.
      rig.state().selection()->select(
          mov::view::HwmRef{.layer = layers[0].second, .mark = 9});
      shoot("way");
      rig.state().selection()->clear();
    }
  }
}

// For a human to look at, not a gate: the markers over New York Harbor on
// OpenFreeMap's basemaps (network), light and dark, with the bundled
// catalogs and The Battery selected, its data (a FakeTransport's) in
// Details. Hidden, so ctest never reaches the network; run it by name:
//   build/<preset>/tests/ui/mov_ui_tests "[map-screenshot]"
// (under xvfb-run on a headless host). Saves
// build/<preset>/tests/ui/screenshots/main-window-{light,dark}.png after
// the frames settle (up to 20 s each). Offline the basemap is empty and it
// still passes.
TEST_CASE("Screenshots of the main window with markers",
          "[.][screenshot][map-screenshot]") {
  mov::test::require_maplibre_provider();
  MapRig rig{{.real_basemaps = true, .answer = mov::test::providers::answer}};
  const QGeoCoordinate harbor{40.62, -74.05};
  rig.look_at(harbor, 10.5);
  // The Battery selected, its data (the FakeTransport's) in Details.
  const auto battery =
      mov::core::StationId<mov::core::provider::Coops>::make("8518750");
  REQUIRE(battery.has_value());
  rig.state().selection()->select(
      mov::view::CatalogRef<mov::core::provider::Coops>{.id = *battery});
  CHECK(mov::test::drive_until(
      [&] {
        return rig.state().details()->kind() == mov::app::Details::Kind::Ready;
      },
      30s));
  if (not rig.wait_for_settled_frames(20s)) {
    WARN("The map was still changing after 20 s");
  }
  WARN("Screenshot: " << MapRig::save(rig.window().grabWindow(),
                                      "main-window-light.png")
                             .toStdString());

  rig.state().appearance()->setTheme(mov::app::Appearance::Theme::Dark);
  if (not rig.wait_for_settled_frames(20s)) {
    WARN("The map was still changing after 20 s");
  }
  WARN("Screenshot: " << MapRig::save(rig.window().grabWindow(),
                                      "main-window-dark.png")
                             .toStdString());
}

// Saves, for review, the whole window round the map's controls, as
// place-<size>-<what is open>-<light|dark>.png, at 1280 x 800 and
// 960 x 600: nothing, Data, both of these with twelve project layers counted
// (-badge), Pensacola's Details, both, both with the style menu, that with a
// toast, and both with Compare of five stations; and in the least window toasts
// beside Details. On OpenFreeMap's basemaps (network), so hidden.
TEST_CASE("Screenshots of the map's controls under Data and beside Details",
          "[.][screenshot][place-screenshot]") {
  mov::test::require_maplibre_provider();
  MapRig rig{{.real_basemaps = true, .answer = mov::test::providers::answer}};
  const auto pensacola =
      mov::core::StationId<mov::core::provider::Coops>::make("8729840");
  REQUIRE(pensacola.has_value());
  mov::app::Selection& selection = *rig.state().selection();
  const auto shoot = [&rig](const std::string& name) {
    if (not rig.wait_for_settled_frames(15s)) {
      WARN("The map was still changing after 15 s");
    }
    WARN("Screenshot: " << MapRig::save(rig.window().grabWindow(),
                                        (name + ".png").c_str())
                               .toStdString());
  };
  const auto open = [&] {
    selection.select(
        mov::view::CatalogRef<mov::core::provider::Coops>{.id = *pensacola},
        mov::app::Selection::Reveal::fly_to);
    CHECK(mov::test::drive_until(
        [&] {
          return rig.state().details()->kind() ==
                 mov::app::Details::Kind::Ready;
        },
        30s));
  };
  mov::app::SidePanelState& data = *rig.state().sidePanel();
  mov::app::ComparePanel& compared = *rig.state().comparePanel();
  auto* const menu =
      rig.window().findChild<QObject*>(QStringLiteral("basemapMenu"));
  REQUIRE(menu != nullptr);
  auto* const button =
      rig.window().findChild<QQuickItem*>(QStringLiteral("dataButton"));
  REQUIRE(button != nullptr);
  mov::app::NotificationListModel& toasts = *rig.state().notifications();
  const auto post_update = [&toasts] {
    toasts.post(mov::app::Toast{
        .kind = mov::app::Toast::Kind::info,
        .message = {.title = QStringLiteral("USGS stations updated"),
                    .body =
                        QStringLiteral("17,204 stations, 6 more than before."),
                    .details = {}},
        .origin = std::nullopt});
  };
  for (const char* const id :
       {"8729840", "8735180", "8729108", "8737048", "8729210"}) {
    const auto station =
        mov::core::StationId<mov::core::provider::Coops>::make(id);
    REQUIRE(station.has_value());
    rig.state().compare().set().add(
        mov::view::CatalogRef<mov::core::provider::Coops>{.id = *station});
  }
  for (const QSize size : {QSize{1280, 800}, QSize{960, 600}}) {
    rig.window().resize(size);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.map().height() == size.height(); }, 5s));
    for (const bool dark : {false, true}) {
      rig.state().appearance()->setTheme(
          dark ? mov::app::Appearance::Theme::Dark
               : mov::app::Appearance::Theme::Light);
      const auto shoot_as = [&](const char* what) {
        shoot(std::format("place-{}x{}-{}-{}", size.width(), size.height(),
                          what, dark ? "dark" : "light"));
      };
      selection.clear();
      data.setOpen(false);
      rig.look_at(QGeoCoordinate{32.0, -86.0}, 6);
      shoot_as("closed");
      REQUIRE(button->setProperty("projects", 12));
      shoot_as("closed-badge");
      data.setOpen(true);
      shoot_as("data-badge");
      REQUIRE(button->setProperty("projects", 0));
      shoot_as("data");
      data.setOpen(false);
      open();
      shoot_as("details");
      data.setOpen(true);
      shoot_as("both");
      REQUIRE(QMetaObject::invokeMethod(menu, "open"));
      shoot_as("both-styles");
      post_update();
      shoot_as("both-styles-toast");
      toasts.dismiss(0);
      REQUIRE(QMetaObject::invokeMethod(menu, "close"));
      compared.setComparing(true);
      shoot_as("both-compare");
      compared.setComparing(false);
    }
  }
  rig.state().appearance()->setTheme(mov::app::Appearance::Theme::Light);
  data.setOpen(false);
  // With no actions, and with the four buttons a toast may have.
  post_update();
  mov::test::IdleToasts source;
  toasts.post(mov::test::toast_with_two_actions(source));
  shoot("place-960x600-toasts");
}

// Saves map-mapbox-light.png beside main-window-light.png: the same view on
// Mapbox's light basemap, with its logo and attribution (§5.1). It needs
// the network and a Mapbox public token in MOV_MAPBOX_TOKEN, else it
// skips; the token is never printed. Hidden, as the case above.
TEST_CASE("Screenshot of the main window on Mapbox",
          "[.][screenshot][map-screenshot]") {
  mov::test::require_maplibre_provider();
  const std::optional<std::string> token = mov::test::env("MOV_MAPBOX_TOKEN");
  if (not token or token->empty()) {
    SKIP("set MOV_MAPBOX_TOKEN to a Mapbox public token to take it");
  }
  MapRig rig{{.real_basemaps = true, .answer = mov::test::providers::answer}};
  mov::app::MapboxSetting& mapbox = *rig.state().mapbox();
  REQUIRE(mapbox.save(QString::fromStdString(*token)));
  REQUIRE(mov::test::drive_until([&mapbox] { return not mapbox.busy(); }, 10s));
  REQUIRE(mapbox.usable().has_value());
  rig.state().mapSettings()->choose(mov::view::Basemap::mapbox);
  REQUIRE(rig.wait_for_new_map());
  rig.look_at(QGeoCoordinate{40.62, -74.05}, 10.5);
  if (not rig.wait_for_settled_frames(20s)) {
    WARN("The map was still changing after 20 s");
  }
  WARN("Screenshot: " << MapRig::save(rig.window().grabWindow(),
                                      "map-mapbox-light.png")
                             .toStdString());
}

// Saves mapbox-styles-*.png for review: the satellite style's place under
// markers, a selected station and compared ones, in both themes; the map's
// menu of styles, and Settings' picker. The imagery is the made-up tile, or
// MOV_IMAGERY_TILES, a URL template of tiles ("file:///.../{z}-{y}-{x}").
TEST_CASE("Screenshots of the satellite style and the pickers",
          "[.][screenshot][mapbox-styles-screenshot]") {
  mov::test::require_maplibre_provider();
  using Theme = mov::app::Appearance::Theme;
  const mov::test::ScratchDir styles_dir;
  const std::optional<std::string> tiles = mov::test::env("MOV_IMAGERY_TILES");
  QStringList styles = local_mapbox_styles(styles_dir.path()).first(4);
  if (tiles) {
    styles.append(write_satellite_style(styles_dir.path(), false,
                                        QString::fromStdString(*tiles)));
  }
  MapRig rig{{.answer = mov::test::providers::answer,
              .mapbox_styles = styles,
              .stored_mapbox_token = startup::stored_token,
              .stored_basemap = mov::view::Basemap::mapbox_satellite}};
  const auto shoot = [&rig](const std::string& name) {
    mov::app::NotificationListModel& toasts = *rig.state().notifications();
    while (toasts.rowCount({}) > 0) {
      toasts.dismiss(0);
    }
    if (not rig.wait_for_settled_frames(20s)) {
      WARN("The map was still changing after 20 s");
    }
    WARN("Screenshot: " << MapRig::save(
                               rig.window().grabWindow(),
                               ("mapbox-styles-" + name + ".png").c_str())
                               .toStdString());
  };
  const auto invoke = [&rig](const char* name, const char* method) {
    auto* const object =
        rig.window().findChild<QObject*>(QString::fromUtf8(name));
    REQUIRE(object != nullptr);
    REQUIRE(QMetaObject::invokeMethod(object, method));
  };
  const auto pensacola = compare::gauge();
  const auto creek = compare::ref<mov::core::provider::Usgs>("USGS-02376115");
  const auto perdido = compare::ref<compare::Ndbc>("PPTA1");
  for (const bool dark : {false, true}) {
    rig.state().appearance()->setTheme(dark ? Theme::Dark : Theme::Light);
    const std::string theme = dark ? "dark" : "light";
    mov::app::CompareSet& set = rig.state().compare().set();
    rig.state().selection()->clear();
    rig.window().resize(1280, 800);
    rig.look_at(QGeoCoordinate{30.4, -87.2}, 10.4);
    shoot(theme + "-markers");
    rig.state().selection()->select(pensacola);
    rig.look_at(QGeoCoordinate{30.4, -87.0}, 10.4);
    shoot(theme + "-selected");
    rig.state().selection()->clear();
    set.add(pensacola);
    set.add(creek);
    set.add(perdido);
    shoot(theme + "-compared");
    for (const auto& station : {pensacola, creek, perdido}) {
      set.remove(compare::member_of(rig, station));
    }
    rig.state().selection()->select(pensacola);
    rig.window().resize(960, 600);
    REQUIRE(
        mov::test::drive_until([&] { return rig.map().height() == 600; }, 5s));
    invoke("basemapMenu", "open");
    shoot(theme + "-menu-least-window");
    invoke("basemapMenu", "close");
    rig.state().selection()->clear();
    invoke("basemapMenu", "open");
    shoot(theme + "-menu");
    invoke("basemapMenu", "close");
    auto* const settings =
        rig.window().findChild<QObject*>(QStringLiteral("settingsDialog"));
    REQUIRE(settings != nullptr);
    REQUIRE(QMetaObject::invokeMethod(settings, "openAt",
                                      Q_ARG(QString, QStringLiteral("map"))));
    REQUIRE(mov::test::drive_until(
        [&] { return settings->property("opened").toBool(); }, 10s));
    shoot(theme + "-settings");
    auto* const picker =
        rig.window().findChild<QQuickItem*>(QStringLiteral("basemapPicker"));
    REQUIRE(picker != nullptr);
    rig.click_at(
        picker->mapToScene(QPointF{picker->width() / 2, picker->height() / 2}));
    shoot(theme + "-settings-picker");
    REQUIRE(QMetaObject::invokeMethod(settings, "close"));
    REQUIRE(mov::test::drive_until(
        [&] { return not settings->property("visible").toBool(); }, 10s));
  }
}
