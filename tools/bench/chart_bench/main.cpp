// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// chart_bench: the chart benchmark of GH1 (docs/gui-design.md §9, decision
// 69). Usage: chart_bench --help; tools/bench/chart_bench/README.md.

#include <QByteArray>
#include <QGuiApplication>
#include <QList>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimeZone>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <cstddef>
#include <iostream>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "bench_controller.hpp"
#include "bench_core.hpp"
#include "mov/ui/fonts.hpp"
#include "mov/ui/self_test.hpp"
#include "mov/ui/startup.hpp"

namespace {

using mov::bench::ExitCode;
using mov::bench::to_int;

[[nodiscard]] QSGRendererInterface::GraphicsApi to_qt(
    mov::bench::GraphicsApi api) {
  using mov::bench::GraphicsApi;
  switch (mov::bench::resolve(api, mov::bench::this_platform())) {
    case GraphicsApi::app:  // resolved above: never `app`
    case GraphicsApi::opengl:
      return QSGRendererInterface::OpenGL;
    case GraphicsApi::direct3d11:
      return QSGRendererInterface::Direct3D11;
    case GraphicsApi::direct3d12:
      return QSGRendererInterface::Direct3D12;
    case GraphicsApi::metal:
      return QSGRendererInterface::Metal;
    case GraphicsApi::vulkan:
      return QSGRendererInterface::Vulkan;
  }
  std::unreachable();
}

[[nodiscard]] int run(const mov::bench::Options& options, int& argc,
                      char** argv) {
  QQuickWindow::setGraphicsApi(to_qt(options.graphics_api));
  const QGuiApplication app{argc, argv};
  mov::ui::prepare_process();
  // The labels are as wide as in the application only in its own font.
  if (const auto fonts = mov::ui::check_fonts(mov::ui::register_fonts());
      not fonts) {
    std::cerr << "chart_bench: " << fonts.error() << '\n';
  }
  // One whose clocks change. Without it the ticks would be in UTC, and the
  // conversion's cost would be missing.
  QTimeZone zone{QByteArrayLiteral("America/Chicago")};
  if (not zone.isValid()) {
    std::cerr << "chart_bench: the time zone America/Chicago is not available "
                 "on this system\n";
    return to_int(ExitCode::setup_failed);
  }
  // Destroyed after the engine, so after the window it watches.
  mov::bench::BenchController controller{options, std::move(zone)};
  QQmlApplicationEngine engine;
  QObject::connect(&engine, &QQmlEngine::warnings,
                   [](const QList<QQmlError>& warnings) {
                     for (const QQmlError& warning : warnings) {
                       std::cerr << "chart_bench: QML warning: "
                                 << warning.toString().toStdString() << '\n';
                     }
                   });
  engine.setInitialProperties(
      QVariantMap{{"controller", QVariant::fromValue(&controller)}});
  engine.loadFromModule("ChartBench", "Main");
  auto* const window =
      engine.rootObjects().isEmpty()
          ? nullptr
          : qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
  if (window == nullptr) {
    std::cerr << "chart_bench: the QML window did not load\n";
    return to_int(ExitCode::setup_failed);
  }
  controller.start(*window);
  const int status = QGuiApplication::exec();  // gate: event-loop
  return controller.exit_code() ? to_int(*controller.exit_code()) : status;
}

}  // namespace

int main(int argc, char* argv[]) {
  const std::span arguments{argv, static_cast<std::size_t>(argc)};
  // Without the program name (argv[0], present unless argc is 0).
  const auto options =
      arguments.subspan(std::min<std::size_t>(1, arguments.size()));
  const std::vector<std::string_view> args(options.begin(), options.end());
  const auto command = mov::bench::parse_command_line(args);
  if (not command) {
    std::cerr << "chart_bench: " << command.error() << "\n\n"
              << mov::bench::usage();
    return to_int(ExitCode::usage);
  }
  if (std::holds_alternative<mov::bench::ShowHelp>(*command)) {
    std::cout << mov::bench::usage();
    return to_int(ExitCode::ok);
  }
  return run(std::get<mov::bench::Options>(*command), argc, argv);
}
