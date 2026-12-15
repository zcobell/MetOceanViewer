// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/ui/application.hpp"

#include <QGuiApplication>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <utility>

#include "mov/io/projection.hpp"
#include "mov/ui/app_identity.hpp"
#include "mov/ui/self_test.hpp"
#include "mov/ui/startup.hpp"

namespace mov::ui {

namespace {

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

}  // namespace

Composition::Composition() {
  // QML refers to the state; it never owns it.
  QQmlEngine::setObjectOwnership(&state_, QQmlEngine::CppOwnership);
}

Composition::~Composition() = default;

bool Composition::load_main_window(QVariantMap properties) {
  properties.insert(QStringLiteral("appState"),
                    QVariant::fromValue(static_cast<QObject*>(&state_)));
  engine_.setInitialProperties(properties);
  engine_.loadFromModule(to_qstring(app_identity::qml_module),
                         to_qstring(app_identity::main_window_type));
  return not engine_.rootObjects().isEmpty();
}

int run_application(int& argc, char** argv) {
  select_graphics_api();
  const QGuiApplication application(argc, argv);
  set_application_metadata();
  io::configure_packaged_projection_data(packaged_projection_data_dir());

  // The packaging smoke test (docs/packaging.md): reports on stdout and
  // exits with its verdict.
  if (const auto mode = self_test_mode(QGuiApplication::arguments());
      mode != SelfTestMode::none) {
    attach_parent_console();
    if (not run_self_test(std::cout)) {
      return EXIT_FAILURE;
    }
    if (mode == SelfTestMode::basic) {
      return EXIT_SUCCESS;
    }
    Composition composition;
    if (not start_render_self_test(composition, std::cout)) {
      return EXIT_FAILURE;
    }
    return QGuiApplication::exec();
  }

  Composition composition;
  if (not composition.load_main_window()) {
    return EXIT_FAILURE;
  }
  return QGuiApplication::exec();
}

}  // namespace mov::ui
