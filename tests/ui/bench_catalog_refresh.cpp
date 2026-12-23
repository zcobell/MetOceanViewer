// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Hidden benchmark ("[.][benchmark]", label gui): frame hitches during a
// background USGS catalog refresh (docs/gui-design.md §4.5, G6). A window
// animates continuously while the refresh runs through the real
// QnamTransport, which reads the reply on the GUI thread, against
// tools/bench/catalog_refresh/serve_usgs_catalog.py in another process (a
// page of every site and series of the snapshot, 21 MB). Reported per
// phase: the intervals between the GUI thread's frames (afterAnimating),
// the longest time the GUI thread's event loop did not turn, and the
// longest single event dispatch on the GUI thread with its receiver's class
// and event type (TimedApplication's notify()). Also reported: the render
// loop that ran, as the thread frameSwapped came from. Phases: idle;
// the refresh, from its start to its layer's install and 500 ms after; and,
// for contrast, the USGS layer built on the GUI thread (what G6 does not
// do). No duration is asserted. The numbers: docs/gui-design.md §4.5. Run:
//
//   python3 tools/bench/catalog_refresh/serve_usgs_catalog.py --port 8765 &
//   MOV_BENCH_USGS_URL=http://127.0.0.1:8765 xvfb-run -a
//       build/<preset>/tests/ui/mov_ui_tests "[catalog-refresh]"
//
// (one command line).

#include <QByteArray>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QtEnvironmentVariables>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdlib>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "frame_log.hpp"
#include "mov/app/catalog_refresher.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/provider_layer.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/station.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/catalog.hpp"
#include "mov/providers/network.hpp"
#include "mov/providers/qnam_transport.hpp"
#include "mov/providers/transport.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "timed_application.hpp"

namespace {

using namespace std::chrono_literals;
using Usgs = mov::core::provider::Usgs;
using mov::test::FrameLog;
using Ms = mov::test::Ms;

/// Every request to `base` (scheme, host and port), path and query kept.
class LocalTransport final : public mov::providers::Transport {
 public:
  explicit LocalTransport(QUrl base) : base_{std::move(base)} {}

 private:
  [[nodiscard]] mov::providers::Exchange open(
      mov::providers::HttpRequest request, QObject* receiver, Done done,
      Received received) override {
    request.url.setScheme(base_.scheme());
    request.url.setHost(base_.host());
    request.url.setPort(base_.port());
    return inner_.start(std::move(request), receiver, std::move(done),
                        std::move(received));
  }

  QUrl base_;
  mov::providers::QnamTransport inner_;
};

constexpr const char* spinner_qml = R"(
import QtQuick
Window {
    width: 800; height: 600; visible: true
    Rectangle {
        anchors.centerIn: parent; width: 300; height: 300; color: "steelblue"
        RotationAnimation on rotation {
            from: 0; to: 360; duration: 2000; loops: Animation.Infinite
        }
    }
})";

}  // namespace

TEST_CASE("frame hitches during a background USGS catalog refresh",
          "[.][benchmark][catalog-refresh]") {
  const char* base = std::getenv("MOV_BENCH_USGS_URL");
  if (base == nullptr) {
    SKIP("MOV_BENCH_USGS_URL is not set (see the comment at the top)");
  }
  QQmlEngine engine;
  QQmlComponent component{&engine};
  component.setData(spinner_qml, QUrl{});
  std::unique_ptr<QObject> root{component.create()};
  REQUIRE(root != nullptr);
  auto* window = qobject_cast<QQuickWindow*>(root.get());
  REQUIRE(window != nullptr);
  REQUIRE(mov::test::drive_until([&] { return window->isExposed(); }, 10s));
  std::cout << std::format(
      "{{\"graphics\":\"{}\",\"render_loop\":\"{}\"}}\n",
      static_cast<int>(window->rendererInterface()->graphicsApi()),
      qEnvironmentVariable("QSG_RENDER_LOOP").toStdString());

  const mov::test::ScratchDir dir;
  mov::providers::Network network{
      mov::providers::NetworkOptions{},
      std::make_unique<LocalTransport>(QUrl{QString::fromUtf8(base)})};
  mov::providers::CatalogStore store{network, dir / "stations"};
  mov::app::QtTimerSource timers;
  mov::app::NotificationListModel toasts{timers};
  mov::app::StationLayers layers;
  mov::app::CatalogRefresher refresher{store, layers, toasts, timers};

  // The snapshot's layer, as the startup installs it.
  const auto loaded = mov::test::drive(store.load<Usgs>(), 60s);
  REQUIRE(loaded.has_value());
  REQUIRE(loaded->has_value());
  auto snapshot =
      std::make_shared<const mov::io::UsgsCatalog>((*loaded)->chosen.catalog);
  {
    auto layer = mov::app::build_layer<Usgs>(snapshot);
    REQUIRE(layer.has_value());
    layers.install<Usgs>(*std::move(layer));
  }
  std::cout << std::format("{{\"snapshot_sites\":{}}}\n", snapshot->size());

  FrameLog log{*window};
  (void)mov::test::drive_until([] { return false; }, 3s);
  log.report("idle", log.now() - 2'900'000'000, log.now());

  // The refresh, in the background.
  std::optional<qint64> installed;
  QObject::connect(&layers.source<Usgs>(),
                   &mov::app::LayerSource::geoJsonChanged, &layers,
                   [&] { installed = log.now(); });
  const qint64 start = log.mark();
  REQUIRE(refresher.refresh<Usgs>(mov::app::RefreshTrigger::background) ==
          mov::app::RefreshStart::started);
  REQUIRE(mov::test::drive_until(
      [&] { return not refresher.state<Usgs>().running; }, 120s));
  const auto& last = refresher.state<Usgs>().last;
  const auto* accepted = last.has_value()
                             ? std::get_if<mov::app::RefreshAccepted>(&*last)
                             : nullptr;
  REQUIRE(accepted != nullptr);
  REQUIRE(installed.has_value());
  const qint64 installed_at = installed.value_or(start);
  (void)mov::test::drive_until([] { return false; }, 500ms);
  std::cout << std::format(
      "{{\"refresh_seconds\":{:.2f},\"sites\":{},\"was\":{}}}\n",
      Ms{std::chrono::nanoseconds{installed_at - start}}.count() / 1000.0,
      accepted->stations, accepted->previous);
  log.report("refresh", start, log.now());
  // Its dispatch record is empty: the refresh's report took it.
  log.report("refresh_install_500ms", installed_at - 250'000'000,
             installed_at + 250'000'000);

  // Contrast: the layer built on the GUI thread, mid-animation.
  (void)mov::test::drive_until([] { return false; }, 1s);
  const qint64 sync_start = log.mark();
  mov::test::TimedApplication::start_timing();
  bool built = false;
  QTimer::singleShot(200ms, window, [&] {
    const auto layer =
        mov::app::build_layer<Usgs>(layers.layer<Usgs>()->catalog);
    built = layer.has_value();
  });
  (void)mov::test::drive_until([] { return false; }, 1500ms);
  CHECK(built);
  log.report("layer_built_on_gui_thread", sync_start, log.now());
}
