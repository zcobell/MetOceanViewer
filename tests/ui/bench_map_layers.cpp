// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Hidden benchmark ("[.][benchmark]", label gui): what the station layers
// cost the GUI thread and MapLibre (docs/gui-design.md §5.2, G7a). The main
// window over the bundled catalogs, local one-color basemaps
// (tests/fixtures/ui/basemap-*-style.json), no network. Reported per phase,
// as one JSON line each (FrameLog, frame_log.hpp): the GUI thread's frame
// intervals, its event loop's longest stall and its longest dispatch, and
// each rendered frame's sync (the GUI thread is blocked; MapLibre applies
// style changes and parses sources in the plugin's updateSceneGraph),
// render and swap. Phases:
//  - install: the three catalogs' layers installed at startup; then one
//    line per provider for the first frame rendered after its install
//    signal (install_<provider>), the frame that parses its source;
//  - pan_all, pan_circles (twice each, alternating), pan_none,
//    pan_empty_sources, pan_types_off: the map panned at zoom 11 (glyphs
//    shown) with every layer, with the glyph layers hidden, with every
//    station layer hidden by its visibility, with every source emptied and
//    the layers visible, and with every type switched off (filters and
//    visibility, as the user would);
//  - reinstall_<provider>_<idle|pan>_<n>: one provider's layer taken away
//    and installed again, alone, ten times for USGS with the map idle and
//    ten while it pans (continuous frames, so the parse frame's interval is
//    measured), three idle for the others: the install call on the GUI
//    thread, then the phase's line and the first frame after the install;
//  - filter_<n>: a type switched off and on, with the time from the
//    switch to the swap of the first frame after it (the visible change);
//  - marks_<added|hidden|shown>, marks_reclassified_<idle|pan>_<n>: a layer of
//    20,000 high-water marks, the call on the GUI thread and the first frame
//    after it; with the map idle also ..._colored, when the frame was swapped
//    in which the mark in the middle has its new color (PixelWatch): MapLibre
//    draws the old tiles until its workers have cut the new ones;
//  - pan_marks, pan_marks_no_edges, pan_no_marks (three times each,
//    alternating): the map panned with them, without the layer of their edges,
//    and with them hidden;
//  - theme: light to dark, which reloads the basemap and every layer;
//  - pan_no_station_style: the station Style's parameters cleared
//    (Style.clearParameters), the basemap alone;
//  - transcode: QString::toUtf8() of each provider's GeoJSON, the copy the
//    plugin makes on the GUI thread for each source it adds.
// Each pan phase is bracketed by "MOV-PHASE <name> begin|end" lines on
// stderr, to split Qt's own timing logs
// (QT_LOGGING_RULES="qt.scenegraph.time.renderloop=true") by phase.
// No duration is asserted. The numbers: docs/gui-design.md §5.2. Run:
//
//   xvfb-run -a --server-args="-screen 0 1600x1000x24"
//       build/<preset>/tests/ui/mov_ui_tests "[map-layers-bench]"
//
// (one command line; a Release build for the numbers).

#include <QByteArray>
#include <QColor>
#include <QElapsedTimer>
#include <QGeoCoordinate>
#include <QMetaObject>
#include <QObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QPoint>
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
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../app/mark_fixtures.hpp"
#include "frame_log.hpp"
#include "maplibre_provider.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/policy.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/ui/map/station_style.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/station_layer.hpp"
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

/// The first frame rendered after `at`, as one JSON line named `phase`:
/// when it began after `at`, its sync and render times, and when it was
/// swapped (the change visible).
void report_first_frame(FrameLog& log, const std::string& phase, qint64 at) {
  const std::optional<mov::test::RenderedFrame> frame =
      log.first_frame_after(at);
  if (not frame) {
    std::cout << std::format("{{\"phase\":\"{}\",\"frame\":null}}\n", phase);
    return;
  }
  std::cout << std::format(
      "{{\"phase\":\"{}\",\"sync_began_after_ms\":{:.1f},\"sync_ms\":{:.1f},"
      "\"render_ms\":{:.1f},\"visible_after_ms\":{:.1f}}}\n",
      phase, FrameLog::ms(frame->sync_began - at),
      FrameLog::ms(frame->sync_ended - frame->sync_began),
      FrameLog::ms(frame->rendered - frame->sync_ended),
      FrameLog::ms(frame->swapped - at));
}

/// The color of one pixel in every frame while it lives. It reads the pixel
/// back from the GPU, so a frame's times are not to be compared with others'.
class PixelWatch {
 public:
  PixelWatch(QQuickWindow& window, const FrameLog& log, QPoint pixel)
      : window_{window} {
    // On the thread that renders, before the swap and after it.
    read_ = QObject::connect(
        &window, &QQuickWindow::afterRendering, &window,
        [this, pixel] {
          window_.beginExternalCommands();
          std::array<GLubyte, 4> rgba{};
          const double ratio = window_.effectiveDevicePixelRatio();
          QOpenGLContext::currentContext()->functions()->glReadPixels(
              static_cast<GLint>(pixel.x() * ratio),
              static_cast<GLint>((window_.height() - 1 - pixel.y()) * ratio), 1,
              1, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
          window_.endExternalCommands();
          const std::scoped_lock lock{mutex_};
          drawn_ = QColor{rgba[0], rgba[1], rgba[2]};
        },
        Qt::DirectConnection);
    swapped_ = QObject::connect(
        &window, &QQuickWindow::frameSwapped, &window,
        [this, &log] {
          const std::scoped_lock lock{mutex_};
          seen_.emplace_back(log.now(), drawn_);
        },
        Qt::DirectConnection);
  }
  PixelWatch(const PixelWatch&) = delete;
  PixelWatch& operator=(const PixelWatch&) = delete;
  PixelWatch(PixelWatch&&) = delete;
  PixelWatch& operator=(PixelWatch&&) = delete;
  ~PixelWatch() {
    QObject::disconnect(read_);
    QObject::disconnect(swapped_);
  }

  /// As one JSON line named `phase`: the color in the first frame, the color in
  /// the last, and how long after `at` the first frame with that was swapped.
  void report(const std::string& phase, qint64 at) const {
    const std::scoped_lock lock{mutex_};
    if (seen_.empty()) {
      std::cout << std::format("{{\"phase\":\"{}\",\"frame\":null}}\n", phase);
      return;
    }
    const QColor last = seen_.back().second;
    const auto first =
        std::ranges::find(seen_, last, [](const auto& s) { return s.second; });
    std::cout << std::format(
        "{{\"phase\":\"{}\",\"frames\":{},\"from\":\"{}\",\"to\":\"{}\","
        "\"visible_after_ms\":{:.1f}}}\n",
        phase, seen_.size(), seen_.front().second.name().toStdString(),
        last.name().toStdString(), FrameLog::ms(first->first - at));
  }

 private:
  QQuickWindow& window_;
  mutable std::mutex mutex_;
  QColor drawn_;
  std::vector<std::pair<qint64, QColor>> seen_;
  QMetaObject::Connection read_;
  QMetaObject::Connection swapped_;
};

/// The middle of `item` in its window.
[[nodiscard]] QPoint middle_of(const QQuickItem& item) {
  return item.mapToScene({item.width() / 2, item.height() / 2}).toPoint();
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
  mov::ui::CompositionRoot root{std::move(options), mov::ui::NoMapboxCheck{}};
  mov::app::AppState& state = root.state();
  state.appearance()->setTheme(mov::app::Appearance::Theme::Light);
  const QStringList styles{fixture_url("basemap-light-style.json"),
                           fixture_url("basemap-dark-style.json"),
                           fixture_url("basemap-liberty-style.json")};
  const auto loaded =
      root.load_main_window({{QStringLiteral("openFreeMapStyles"), styles}});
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
  mov::app::StationLayers& layers = *state.stationLayers();
  layers.set_shown(every_type);

  // ---- install ---------------------------------------------------------
  std::vector<std::pair<std::string, qint64>> installs;
  for (const mov::view::NetworkInfo& row : mov::view::network_table) {
    const std::string token{mov::core::to_token(row.source)};
    const mov::app::LayerSource* const source =
        layers.source(QString::fromStdString(token));
    QObject::connect(
        source, &mov::app::LayerSource::geoJsonChanged, &layers,
        [&installs, &log, token] { installs.emplace_back(token, log.now()); });
  }
  const qint64 install_start = log.mark();
  root.start_catalogs_when_shown(window);
  REQUIRE(mov::test::drive_until(
      [&] { return installs.size() == mov::view::network_table.size(); }, 60s));
  idle(1500ms);
  log.report("install", install_start, log.now());
  for (const auto& [provider, at] : installs) {
    report_first_frame(log, "install_" + provider, at);
  }

  // ---- panning ---------------------------------------------------------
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
    std::cerr << "MOV-PHASE " << phase << " begin\n";
    const qint64 from = log.mark();
    idle(4s);
    log.report(phase, from, log.now());
    std::cerr << "MOV-PHASE " << phase << " end\n";
    pan.stop();
    idle(300ms);
  };
  const auto find_layers = [&](const std::vector<mov::view::CatalogLayer>& of,
                               bool glyph) {
    std::vector<QObject*> found;
    for (const mov::view::CatalogLayer layer : of) {
      const mov::ui::LayerStyleIds ids = mov::ui::style_ids(layer);
      if (glyph and not ids.glyph) {
        continue;
      }
      const std::string id =
          glyph ? ids.glyph
                      .transform([](const mov::ui::GlyphLayerIds& g) {
                        return g.layer;
                      })
                      .value_or(std::string{})
                : ids.circle;
      auto* const object =
          window.findChild<QObject*>(QString::fromStdString(id));
      REQUIRE(object != nullptr);
      found.push_back(object);
    }
    return found;
  };
  const std::vector<mov::view::CatalogLayer> every_layer{
      mov::view::every_catalog_layer.begin(),
      mov::view::every_catalog_layer.end()};
  const std::vector<QObject*> glyphs = find_layers(every_layer, true);
  const std::vector<QObject*> circles = find_layers(every_layer, false);
  const auto set_visibility = [](const std::vector<QObject*>& targets,
                                 const QString& value) {
    for (QObject* layer : targets) {
      REQUIRE(QMetaObject::invokeMethod(
          layer, "setLayoutProperty",
          Q_ARG(QString, QStringLiteral("visibility")),
          Q_ARG(QVariant, value)));
    }
  };
  // With and without the glyph layers, alternating: the order does not
  // favor either.
  for (const char* round : {"", "_b"}) {
    pan_phase(std::string{"pan_all"} + round);
    set_visibility(glyphs, QStringLiteral("none"));
    idle(500ms);
    pan_phase(std::string{"pan_circles"} + round);
    set_visibility(glyphs, QStringLiteral("visible"));
    idle(500ms);
  }
  // Every station layer hidden by its visibility, the filters as they were.
  set_visibility(glyphs, QStringLiteral("none"));
  set_visibility(circles, QStringLiteral("none"));
  idle(500ms);
  pan_phase("pan_none");
  set_visibility(circles, QStringLiteral("visible"));
  set_visibility(glyphs, QStringLiteral("visible"));
  idle(500ms);
  // Control: every source emptied, the layers visible.
  {
    const auto kept_coops = layers.layer<mov::core::provider::Coops>();
    const auto kept_usgs = layers.layer<mov::core::provider::Usgs>();
    const auto kept_ndbc = layers.layer<mov::core::provider::Ndbc>();
    layers.install<mov::core::provider::Coops>(nullptr);
    layers.install<mov::core::provider::Usgs>(nullptr);
    layers.install<mov::core::provider::Ndbc>(nullptr);
    idle(1s);
    pan_phase("pan_empty_sources");
    layers.install<mov::core::provider::Coops>(kept_coops);
    layers.install<mov::core::provider::Usgs>(kept_usgs);
    layers.install<mov::core::provider::Ndbc>(kept_ndbc);
    idle(1500ms);
  }
  // Every type switched off, as a user would: filters and visibility.
  layers.set_shown(TypeSet{});
  idle(500ms);
  pan_phase("pan_types_off");
  layers.set_shown(every_type);
  idle(1s);

  // ---- each provider's install, alone ------------------------------------
  // The layer taken away (StationLayers::install with null empties its
  // source), then installed again: the install's own time on the GUI
  // thread (signals, bindings, the plugin's copy of the text), then the
  // 1.5 s after it, where MapLibre parses the source in the first sync.
  const auto reinstall = [&]<class P>(const std::string& provider, bool panning,
                                      int runs) {
    for (int run = 1; run <= runs; ++run) {
      const mov::app::SharedLayer<P> kept = layers.layer<P>();
      REQUIRE(kept != nullptr);
      layers.install<P>(nullptr);
      if (panning) {
        step = 0;
        pan.start();
      }
      idle(1500ms);
      const std::string phase = std::format("reinstall_{}_{}_{}", provider,
                                            panning ? "pan" : "idle", run);
      const qint64 from = log.mark();
      QElapsedTimer clock;
      clock.start();
      layers.install<P>(kept);
      const qint64 installed = log.now();
      const double took =
          Ms{std::chrono::nanoseconds{clock.nsecsElapsed()}}.count();
      idle(1500ms);
      pan.stop();
      std::cout << std::format(
          "{{\"phase\":\"{}\",\"install_call_ms\":{:.1f}}}\n", phase, took);
      log.report(phase, from, log.now());
      report_first_frame(log, phase + "_first_frame", installed);
      idle(300ms);
    }
  };
  reinstall.operator()<mov::core::provider::Usgs>("usgs", false, 10);
  reinstall.operator()<mov::core::provider::Usgs>("usgs", true, 10);
  reinstall.operator()<mov::core::provider::Coops>("coops", false, 3);
  reinstall.operator()<mov::core::provider::Ndbc>("ndbc", false, 3);

  // ---- a type switched off and on: filters and visibility ---------------
  for (int i = 1; i <= 5; ++i) {
    const qint64 from = log.mark();
    layers.set_shown(every_type - TypeSet{StationType::usgs_stream});
    const qint64 off = log.now();
    idle(400ms);
    layers.set_shown(every_type);
    const qint64 on = log.now();
    idle(400ms);
    log.report(std::format("filter_{}", i), from, log.now());
    report_first_frame(log, std::format("filter_{}_off", i), off);
    report_first_frame(log, std::format("filter_{}_on", i), on);
  }

  // ---- 20,000 high-water marks, some 8,000 of them in view ---------------
  // Added, sorted into other classes with the map idle and while it pans,
  // hidden and shown, and panned.
  {
    using Clock = std::chrono::steady_clock;
    const auto metres = mov::test::app::metres;
    std::vector<mov::core::HighWaterMark> marks;
    marks.reserve(20'000);
    for (int i = 0; i < 20'000; ++i) {
      const int column = i / 100;
      marks.push_back(mov::test::app::mark_at(
          {.lat = 38.5 + ((i % 100) * 0.01), .lon = -76.25 + (column * 0.0075)},
          i % 9 == 0 ? std::nullopt : std::optional{0.77 + ((i % 41) * 0.1)}));
    }
    mov::app::ProjectLayerListModel& projects = *state.projectLayers();
    mov::app::MarkLayer layer =
        mov::test::app::mark_layer(projects.reserve_id(), std::move(marks));
    const auto id = layer.id();
    const auto data = layer.data();
    const mov::core::ErrorClasses defaults = layer.classes();
    // With them the mark in the middle of the map, 1.5 m too low, is in the
    // lowest class and not in the next.
    mov::core::ErrorClasses::Breaks breaks{};
    std::ranges::copy(defaults.breaks(), breaks.begin());
    breaks.front() = metres(-1.4);
    const mov::core::ErrorClasses edited =
        mov::core::ErrorClasses::make(breaks).value();
    const auto reclassify = [&](const mov::core::ErrorClasses& classes) {
      auto sorted = mov::app::sort_marks(*data, classes);  // the pool's part
      REQUIRE(sorted);
      projects.set_classes(id, classes);
      return *std::move(sorted);
    };
    const auto timed = [&log](const std::string& phase, const auto& change) {
      const qint64 from = log.mark();
      const auto began = Clock::now();
      change();
      const double took = Ms{Clock::now() - began}.count();
      const qint64 changed = log.now();
      idle(1500ms);
      std::cout << std::format("{{\"phase\":\"{}\",\"call_ms\":{:.1f}}}\n",
                               phase, took);
      log.report(phase, from, log.now());
      report_first_frame(log, phase + "_first_frame", changed);
      return changed;
    };
    map->setProperty("center", QVariant::fromValue(start));
    idle(1s);
    timed("marks_added",
          [&] { projects.add(QStringLiteral("marks"), std::move(layer)); });
    for (int run = 1; run <= 5; ++run) {
      auto sorted = reclassify(run % 2 == 1 ? edited : defaults);
      const PixelWatch watch{window, log, middle_of(*map)};
      const qint64 changed =
          timed(std::format("marks_reclassified_idle_{}", run),
                [&] { projects.set_payload(std::move(sorted)); });
      watch.report(std::format("marks_reclassified_idle_{}_colored", run),
                   changed);
    }
    for (int run = 1; run <= 5; ++run) {
      auto sorted = reclassify(run % 2 == 0 ? edited : defaults);
      step = 0;
      pan.start();
      idle(1500ms);
      timed(std::format("marks_reclassified_pan_{}", run),
            [&] { projects.set_payload(std::move(sorted)); });
      pan.stop();
      idle(300ms);
    }
    timed("marks_hidden", [&] { projects.setShown(0, false); });
    timed("marks_shown", [&] { projects.setShown(0, true); });
    // With the marks, without their edges, and without them, in turn: the
    // order favors none.
    auto* const edges = window.findChild<QObject*>(
        mov::app::to_qstring(style_id(mov::ui::MarkStyleLayer::edge)));
    REQUIRE(edges != nullptr);
    for (const char* round : {"", "_b", "_c"}) {
      pan_phase(std::string{"pan_marks"} + round);
      set_visibility({edges}, QStringLiteral("none"));
      idle(500ms);
      pan_phase(std::string{"pan_marks_no_edges"} + round);
      set_visibility({edges}, QStringLiteral("visible"));
      projects.setShown(0, false);
      idle(500ms);
      pan_phase(std::string{"pan_no_marks"} + round);
      projects.setShown(0, true);
      idle(500ms);
    }
    projects.remove(0);
    idle(1s);
  }

  // ---- theme switch: the basemap's style reloads, every layer with it ----
  {
    const qint64 from = log.mark();
    state.appearance()->setTheme(mov::app::Appearance::Theme::Dark);
    idle(3s);
    log.report("theme", from, log.now());
  }

  // ---- control: the basemap alone, no station style ---------------------
  {
    auto* const station_style =
        window.findChild<QObject*>(QStringLiteral("stationMapStyle"));
    if (station_style != nullptr and
        QMetaObject::invokeMethod(station_style, "clearParameters")) {
      idle(1500ms);
      pan_phase("pan_no_station_style");
    } else {
      std::cout << "{\"phase\":\"pan_no_station_style\",\"skipped\":true}\n";
    }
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
  for (const mov::view::NetworkInfo& row : mov::view::network_table) {
    const std::string token{mov::core::to_token(row.source)};
    transcode(token, layers.source(QString::fromStdString(token))->geoJson());
  }
}
