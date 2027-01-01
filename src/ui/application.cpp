// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/application.hpp"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLocale>
#include <QNetworkInformation>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUtf8StringView>
#include <QVariant>
#include <QVariantMap>
#include <QtLogging>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <iostream>
#include <memory>
#include <utility>

#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/catalog_startup.hpp"
#include "mov/app/mapbox_setting.hpp"
#include "mov/app/usgs_key.hpp"
#include "mov/ui/app_identity.hpp"
#include "mov/ui/chart/chart_image.hpp"
#include "mov/ui/color_scheme.hpp"
#include "mov/ui/crash_stack.hpp"
#include "mov/ui/files_to_open.hpp"
#include "mov/ui/fonts.hpp"
#include "mov/ui/map_graphics.hpp"
#include "mov/ui/mapbox_probe.hpp"
#include "mov/ui/offscreen_surfaces.hpp"
#include "mov/ui/renderer.hpp"
#include "mov/ui/self_test.hpp"
#include "mov/ui/session_end.hpp"
#include "mov/ui/startup.hpp"
#include "mov/view/export.hpp"

namespace mov::ui {

CompositionRoot::CompositionRoot(app::AppServicesOptions options,
                                 const MapboxCheckChoice& mapbox_check)
    : services_{std::move(options)},
      chart_timers_{services_.timer_source()},
      mapbox_check_{make_mapbox_check(mapbox_check)},
      state_{app::AppStateServices{
          .clock = services_.clock(),
          .timer_source = services_.timer_source(),
          .chart_timers = chart_timers_,
          .zones = services_.zones(),
          .settings_report = services_.settings_report(),
          .settings_store = services_.settings_store(),
          .settings_writer = services_.settings_writer(),
          .catalogs = services_.catalogs(),
          .map_cache_dir = services_.map_cache_dir(),
          .tile_cache_clearer = tile_cache_clearer_,
          .network = services_.network(),
          .providers = services_.data_providers(),
          .usgs_key_step = app::stored_usgs_key(
              services_.secrets(), services_.timer_source(), usgs_key_context_,
              usgs_key_load_),
          .update_check = services_.update_check(),
          .secrets = services_.secrets(),
          .mapbox_check = *mapbox_check_,
          .netcdf = services_.netcdf(),
          // The engine is made after the state, and before anyone exports.
          .chart_page =
              [this](view::ImageFormat format, std::size_t panes) {
                return chart_page(engine_, format, panes, QLocale{});
              },
          .plot_page =
              [this](view::ImageFormat format) {
                return plot_page(engine_, format, QLocale{});
              },
          .image_pool = image_pool_,
          .home_country = services_.home_country(),
      }} {
  // QML refers to the state; it never owns it.
  QQmlEngine::setObjectOwnership(&state_, QQmlEngine::CppOwnership);
  follow_system_color_scheme(*QGuiApplication::styleHints(),
                             *state_.appearance());
  cancel_export_at_session_end(*qGuiApp, *state_.fileSaver());
}

CompositionRoot::~CompositionRoot() = default;

std::expected<QQuickWindow*, QString> CompositionRoot::load_main_window(
    QVariantMap properties) {
  if (loaded_) {
    return std::unexpected{QStringLiteral("the main window is loaded already")};
  }
  loaded_ = true;
  properties.insert(
      QUtf8StringView{app_identity::main_window_state_property}.toString(),
      QVariant::fromValue(static_cast<QObject*>(&state_)));
  engine_.setInitialProperties(properties);
  engine_.loadFromModule(QUtf8StringView{app_identity::qml_module},
                         QUtf8StringView{app_identity::main_window_type});
  if (engine_.rootObjects().isEmpty()) {
    return std::unexpected{
        QStringLiteral("the main window did not load (see the QML errors)")};
  }
  auto* const window =
      qobject_cast<QQuickWindow*>(engine_.rootObjects().constFirst());
  if (window == nullptr) {
    return std::unexpected{
        QStringLiteral("the main window's root is not a Window")};
  }
  chart_timers_.follow(*window);
  tell_renderer(*window);
  return window;
}

void CompositionRoot::start_catalogs_when_shown(QQuickWindow& window) {
  // frameSwapped comes from the render thread under the threaded render
  // loop: the state as context queues the call to the GUI thread. Once.
  QObject::connect(
      &window, &QQuickWindow::frameSwapped, &state_,
      [this] { state_.catalog_startup().start(); }, Qt::SingleShotConnection);
  // The update check follows the catalogs' startup (§4.5 step 3, §4.11).
  QObject::connect(
      &state_.catalog_startup(), &app::CatalogStartup::ready,
      state_.releaseCheck(), [this] { state_.releaseCheck()->start(); },
      Qt::SingleShotConnection);
}

namespace {

// The application's one event loop, whichever mode runs.
[[nodiscard]] int run_event_loop() {
  return QGuiApplication::exec();  // gate: event-loop
}

// The packaging smoke test (docs/packaging.md): reports on stdout and exits
// with its verdict.
[[nodiscard]] int run_requested_self_test(SelfTestMode mode,
                                          const FontRegistration& fonts) {
  attach_parent_console();
  print_stack_of_crash();
  if (not run_self_test(std::cout, fonts)) {
    return EXIT_FAILURE;
  }
  if (mode == SelfTestMode::basic) {
    return EXIT_SUCCESS;
  }
  if (mode == SelfTestMode::keychain) {
    QObject context;
    start_keychain_self_test(context, std::cout);
    return run_event_loop();
  }
  // Not the user's settings or catalog cache: a directory of its own.
  const QTemporaryDir scratch;
  if (not scratch.isValid()) {
    std::cout << "FAIL map renders: no temporary directory\n" << std::flush;
    return EXIT_FAILURE;
  }
  CompositionRoot root{app::AppServicesOptions::in_directory(
                           QFileInfo{scratch.path()}.filesystemFilePath()),
                       NoMapboxCheck{}};
  if (not start_render_self_test(root, std::cout)) {
    return EXIT_FAILURE;
  }
  return run_event_loop();
}

// Mapbox could not be reached (decision 117): asked again as soon as the
// platform says the network is back, besides MapboxSetting's own retries.
// Only where Qt has a reachability backend; the application's alone, so no
// test loads one.
void recheck_mapbox_when_online(app::MapboxSetting& mapbox) {
  if (not QNetworkInformation::loadBackendByFeatures(
          QNetworkInformation::Feature::Reachability)) {
    return;
  }
  QObject::connect(
      QNetworkInformation::instance(),
      &QNetworkInformation::reachabilityChanged, &mapbox,
      [&mapbox](QNetworkInformation::Reachability reachability) {
        if (reachability == QNetworkInformation::Reachability::Online) {
          mapbox.recheck();
        }
      });
}

[[nodiscard]] int run_main_window(FilesToOpen& files) {
  // The user's token is checked with Mapbox itself (§5.1).
  CompositionRoot root{app::AppServicesOptions::for_user(), MapboxApi{}};
  recheck_mapbox_when_online(*root.state().mapbox());
  const auto window =
      root.load_main_window({{QStringLiteral("mapProblem"),
                              map_graphics_problem().value_or(QString{})}});
  if (not window) {
    std::cerr << "metoceanviewer: " << window.error().toStdString() << '\n';
    return EXIT_FAILURE;
  }
  root.start_catalogs_when_shown(**window);
  files.deliver_to(*root.state().addData(), **window);
  return run_event_loop();
}

}  // namespace

int run_application(int& argc, char** argv) {
  select_graphics_api();
  QGuiApplication application(argc, argv);
  prepare_process();
  const OffscreenSurfaceKeeper offscreen_surfaces{application};
  const FontRegistration fonts = register_fonts();
  // The application runs without them (Qt's fallback fonts), so a warning;
  // the self-test fails on it.
  if (const auto checked = check_fonts(fonts); not checked) {
    qWarning("Bundled fonts: %s", checked.error().c_str());
  }
  const QStringList arguments = QGuiApplication::arguments();
  const SelfTestMode mode = self_test_mode(arguments);
  if (mode != SelfTestMode::none) {
    return run_requested_self_test(mode, fonts);
  }
  for (const QString& option : options_in(arguments)) {
    qWarning("Unknown option: %s", qUtf8Printable(option));
  }
  FilesToOpen files{application, arguments, QDir::current()};
  return run_main_window(files);
}

}  // namespace mov::ui
