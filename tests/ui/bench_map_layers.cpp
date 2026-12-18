// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Hidden benchmark ("[.][benchmark]", label gui): what the station layers
// cost the GUI thread and MapLibre (docs/gui-design.md §5.2, G7a). The main
// window over the bundled catalogs, local one-color basemaps
// (tests/fixtures/ui/basemap-*-style.json), no network. Reported per phase,
// as one JSON line each (FrameLog): the GUI thread's frame intervals, its
// event loop's longest stall and its longest dispatch; and, from the render
// thread, the longest scene-graph synchronization, during which the GUI
// thread is blocked and MapLibre applies style changes (the plugin's
// updateSceneGraph). Phases:
//  - install: the three catalogs' layers installed at startup, each
//    provider's install dispatch and the syncs around it (the USGS
//    chunking decision: one install frame over 100 ms splits it);
//  - pan_all, pan_circles, pan_none, pan_types_off: the map panned at zoom
//    11 (glyphs shown) with every layer, with the glyph layers hidden, with
//    every station layer hidden by its visibility, and with every type
//    switched off (filters and visibility, as the user would);
//  - reinstall_<provider>: one provider's layer taken away and installed
//    again, alone: the install call on the GUI thread and the syncs after;
//  - filter: a type switched off and on;
//  - theme: light to dark, which reloads the basemap and every layer;
//  - transcode: QString::toUtf8() of each provider's GeoJSON, the copy the
//    plugin makes on the GUI thread for each source it adds.
// No duration is asserted. The numbers: docs/gui-design.md §5.2. Run:
//
//   xvfb-run -a --server-args="-screen 0 1600x1000x24"
//       build/<preset>/tests/ui/mov_ui_tests "[map-layers-bench]"
//
// (one command line; a Release build for the numbers).

#include <QByteArray>
#include <QElapsedTimer>
#include <QGeoCoordinate>
#include <QMetaObject>
#include <QObject>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QVariantMap>
#include <QtEnvironmentVariables>
#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "frame_log.hpp"
#include "maplibre_provider.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "timed_application.hpp"

namespace {

using namespace std::chrono_literals;
using mov::core::StationType;
using mov::core::TypeSet;
using mov::test::FrameLog;
using mov::test::Ms;

[[nodiscard]] QString fixture_url(const char* name) {
  return QUrl::fromLocalFile(QString::fromStdString(
                                 mov::test::fixture(std::string{"ui/"} + name)
                                     .generic_string()))
      .toString();
}

/// The render thread's scene-graph synchronizations: when each began and
/// how long it took. The GUI thread waits for each.
class SyncLog {
 public:
  explicit SyncLog(QQuickWindow& window) {
    clock_.start();
    QObject::connect(
        &window, &QQuickWindow::beforeSynchronizing, &window,
        [this] { began_.store(clock_.nsecsElapsed()); }, Qt::DirectConnection);
    QObject::connect(
        &window, &QQuickWindow::afterSynchronizing, &window,
        [this] {
          const qint64 end = clock_.nsecsElapsed();
          const std::scoped_lock lock{mutex_};
          syncs_.push_back({began_.load(), end - began_.load()});
        },
        Qt::DirectConnection);
  }

  /// The clock FrameLog's stamps share: both start when made, so make them
  /// together; stamps differ by the microseconds between the two.
  [[nodiscard]] qint64 now() const { return clock_.nsecsElapsed(); }

  /// The longest sync that began in [from, to], in ms, and how many there
  /// were.
  [[nodiscard]] std::pair<double, int> longest(qint64 from, qint64 to) {
    const std::scoped_lock lock{mutex_};
    double longest = 0;
    int count = 0;
    for (const Sync& sync : syncs_) {
      if (sync.began >= from and sync.began <= to) {
        longest =
            std::max(longest, Ms{std::chrono::nanoseconds{sync.took}}.count());
        ++count;
      }
    }
    return {longest, count};
  }

 private:
  struct Sync {
    qint64 began;
    qint64 took;
  };
  QElapsedTimer clock_;
  std::atomic<qint64> began_{0};
  std::mutex mutex_;
  std::vector<Sync> syncs_;
};

void report_sync(SyncLog& syncs, const std::string& phase, qint64 from,
                 qint64 to) {
  const auto [longest, count] = syncs.longest(from, to);
  std::cout << std::format(
      "{{\"phase\":\"{}\",\"syncs\":{},\"sync_max_ms\":{:.1f}}}\n", phase,
      count, longest);
}

/// Turns the event loop for `duration`, doing nothing else.
void idle(std::chrono::milliseconds duration) {
  (void)mov::test::drive_until([] { return false; }, duration);
}

const TypeSet every_type{
    StationType::coops_water_level, StationType::coops_met,
    StationType::coops_air_gap,     StationType::coops_predictions,
    StationType::usgs_stream,       StationType::ndbc_buoy,
    StationType::ndbc_fixed};

}  // namespace

TEST_CASE("the station layers' cost to the GUI thread and MapLibre",
          "[.][benchmark][map-layers-bench]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  auto options = mov::app::AppServicesOptions::in_directory(dir.path());
  options.transport = [] {
    return std::make_unique<mov::test::providers::FakeTransport>(
        [](const mov::test::providers::HttpRequest&) {
          return mov::test::providers::FakeResponse{
              .what = mov::fetch::TransportErrc::host_not_found};
        });
  };
  mov::ui::CompositionRoot root{std::move(options)};
  mov::app::AppState& state = root.state();
  state.appearance()->setTheme(mov::app::Appearance::Theme::Light);
  const QStringList styles{fixture_url("basemap-light-style.json"),
                           fixture_url("basemap-dark-style.json"),
                           fixture_url("basemap-liberty-style.json")};
  const auto loaded =
      root.load_main_window({{QStringLiteral("basemapStyles"), styles}});
  REQUIRE(loaded.has_value());
  QQuickWindow& window = **loaded;
  REQUIRE(mov::test::drive_until([&] { return window.isExposed(); }, 10s));
  auto* const map_view =
      window.findChild<QQuickItem*>(QStringLiteral("mapView"));
  REQUIRE(map_view != nullptr);
  auto* const map = map_view->property("map").value<QQuickItem*>();
  REQUIRE(map != nullptr);
  REQUIRE(mov::test::drive_until(
      [&] { return map->property("mapReady").toBool(); }, 30s));
  std::cout << std::format(
      "{{\"graphics\":{},\"render_loop\":\"{}\",\"window\":\"{}x{}\","
      "\"ratio\":{}}}\n",
      static_cast<int>(window.rendererInterface()->graphicsApi()),
      qEnvironmentVariable("QSG_RENDER_LOOP").toStdString(), window.width(),
      window.height(), window.devicePixelRatio());

  // The US East Coast, where the three catalogs are densest.
  const QGeoCoordinate start{39.0, -75.5};
  map->setProperty("zoomLevel", 11.0);
  map->setProperty("center", QVariant::fromValue(start));
  idle(2s);

  FrameLog log{window};
  SyncLog syncs{window};
  mov::app::StationLayers& layers = *state.stationLayers();
  layers.set_shown(every_type);

  // ---- install ---------------------------------------------------------
  std::vector<std::pair<std::string, qint64>> installs;
  QObject::connect(&layers, &mov::app::StationLayers::coopsInstalled, &layers,
                   [&] { installs.emplace_back("coops", syncs.now()); });
  QObject::connect(&layers, &mov::app::StationLayers::usgsInstalled, &layers,
                   [&] { installs.emplace_back("usgs", syncs.now()); });
  QObject::connect(&layers, &mov::app::StationLayers::ndbcInstalled, &layers,
                   [&] { installs.emplace_back("ndbc", syncs.now()); });
  const qint64 install_start = log.now();
  root.start_catalogs_when_shown(window);
  REQUIRE(mov::test::drive_until([&] { return installs.size() == 3; }, 60s));
  idle(1500ms);
  log.report("install", install_start, log.now());
  report_sync(syncs, "install", install_start, syncs.now());
  for (const auto& [provider, at] : installs) {
    // The install's own dispatch is in "install"'s dispatch_max; the syncs
    // in the second after it carry MapLibre's parse of the new source.
    report_sync(syncs, "install_" + provider, at, at + 1'000'000'000);
  }

  // ---- panning: glyph layers, circles only, nothing ----------------------
  // A pan of 0.0005° per 16 ms tick: continuous frames, new tiles.
  QTimer pan;
  pan.setInterval(16);
  double step = 0;
  QObject::connect(&pan, &QTimer::timeout, map, [&] {
    step += 1;
    map->setProperty("center",
                     QVariant::fromValue(QGeoCoordinate{
                         start.latitude() + 0.2 * std::sin(step / 60.0),
                         start.longitude() + 0.0005 * step}));
  });
  const auto pan_phase = [&](const std::string& phase) {
    step = 0;
    pan.start();
    idle(500ms);  // into the phase
    const qint64 from = log.now();
    const qint64 sync_from = syncs.now();
    idle(4s);
    log.report(phase, from, log.now());
    report_sync(syncs, phase, sync_from, syncs.now());
    pan.stop();
    idle(300ms);
  };
  pan_phase("pan_all");
  const QStringList glyph_layers{QStringLiteral("coops-gauges-glyph"),
                                 QStringLiteral("usgs-glyph"),
                                 QStringLiteral("ndbc-glyph")};
  std::vector<QObject*> glyphs;
  for (const QString& name : glyph_layers) {
    auto* const layer = window.findChild<QObject*>(name);
    REQUIRE(layer != nullptr);
    glyphs.push_back(layer);
  }
  for (QObject* layer : glyphs) {
    REQUIRE(
        QMetaObject::invokeMethod(layer, "setLayoutProperty",
                                  Q_ARG(QString, QStringLiteral("visibility")),
                                  Q_ARG(QVariant, QStringLiteral("none"))));
  }
  idle(500ms);
  pan_phase("pan_circles");
  // Every station layer hidden by its visibility, the filters as they were.
  const QStringList circle_layers{
      QStringLiteral("coops-predictions"), QStringLiteral("usgs"),
      QStringLiteral("ndbc"), QStringLiteral("coops-gauges")};
  std::vector<QObject*> circles;
  for (const QString& name : circle_layers) {
    auto* const layer = window.findChild<QObject*>(name);
    REQUIRE(layer != nullptr);
    circles.push_back(layer);
  }
  const auto set_visibility = [](const std::vector<QObject*>& targets,
                                 const QString& value) {
    for (QObject* layer : targets) {
      REQUIRE(QMetaObject::invokeMethod(
          layer, "setLayoutProperty",
          Q_ARG(QString, QStringLiteral("visibility")),
          Q_ARG(QVariant, value)));
    }
  };
  set_visibility(circles, QStringLiteral("none"));
  idle(500ms);
  pan_phase("pan_none");
  set_visibility(circles, QStringLiteral("visible"));
  set_visibility(glyphs, QStringLiteral("visible"));
  idle(500ms);
  // Every type switched off, as a user would: filters and visibility.
  layers.set_shown(TypeSet{});
  idle(500ms);
  pan_phase("pan_types_off");
  layers.set_shown(every_type);
  idle(1s);

  // ---- each provider's install, alone ------------------------------------
  // The layer taken away (its source emptied), then installed again: the
  // install's own time on the GUI thread (signals, bindings, the plugin's
  // copy of the text), then the frames and syncs of the 1.5 s after it,
  // where MapLibre parses the source.
  const auto reinstall = [&]<class P>(const std::string& provider) {
    const mov::app::SharedLayer<P> kept = layers.layer<P>();
    REQUIRE(kept != nullptr);
    layers.install<P>(nullptr);
    idle(1500ms);
    const qint64 from = log.now();
    const qint64 sync_from = syncs.now();
    QElapsedTimer clock;
    clock.start();
    layers.install<P>(kept);
    const double took =
        Ms{std::chrono::nanoseconds{clock.nsecsElapsed()}}.count();
    idle(1500ms);
    std::cout << std::format(
        "{{\"phase\":\"reinstall_{}\",\"install_call_ms\":{:.1f}}}\n", provider,
        took);
    log.report("reinstall_" + provider, from, log.now());
    report_sync(syncs, "reinstall_" + provider, sync_from, syncs.now());
  };
  reinstall.operator()<mov::core::provider::Coops>("coops");
  reinstall.operator()<mov::core::provider::Usgs>("usgs");
  reinstall.operator()<mov::core::provider::Ndbc>("ndbc");

  // ---- a type switched off and on: filters and visibility ---------------
  {
    const qint64 from = log.now();
    const qint64 sync_from = syncs.now();
    for (int i = 0; i < 5; ++i) {
      layers.set_shown(every_type - TypeSet{StationType::usgs_stream});
      idle(400ms);
      layers.set_shown(every_type);
      idle(400ms);
    }
    log.report("filter", from, log.now());
    report_sync(syncs, "filter", sync_from, syncs.now());
  }

  // ---- theme switch: the basemap's style reloads, every layer with it ----
  {
    const qint64 from = log.now();
    const qint64 sync_from = syncs.now();
    state.appearance()->setTheme(mov::app::Appearance::Theme::Dark);
    idle(3s);
    log.report("theme", from, log.now());
    report_sync(syncs, "theme", sync_from, syncs.now());
  }

  // ---- transcode: the GeoJSON as the plugin copies it --------------------
  const auto transcode = [](const std::string& provider,
                            const QString& geojson) {
    std::vector<double> took;
    qsizetype bytes = 0;
    for (int i = 0; i < 7; ++i) {
      QElapsedTimer clock;
      clock.start();
      const QByteArray utf8 = geojson.toUtf8();
      took.push_back(
          Ms{std::chrono::nanoseconds{clock.nsecsElapsed()}}.count());
      bytes = utf8.size();
    }
    std::ranges::sort(took);
    std::cout << std::format(
        "{{\"phase\":\"transcode_{}\",\"utf16_chars\":{},\"utf8_bytes\":{},"
        "\"median_ms\":{:.2f},\"max_ms\":{:.2f}}}\n",
        provider, geojson.size(), bytes, took[took.size() / 2], took.back());
  };
  transcode("coops", layers.coopsGeoJson());
  transcode("usgs", layers.usgsGeoJson());
  transcode("ndbc", layers.ndbcGeoJson());
}
