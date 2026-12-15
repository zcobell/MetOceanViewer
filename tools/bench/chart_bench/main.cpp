// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// chart_bench: the chart benchmark of GH1 (docs/gui-design.md §9, decision
// 69). Usage: chart_bench --help; tools/bench/chart_bench/README.md.

#include <QGuiApplication>
#include <QList>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <cstddef>
#include <iostream>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

#include "bench_controller.hpp"
#include "bench_core.hpp"

namespace {

enum ExitCode : int { exit_ok = 0, exit_setup_failed = 1, exit_usage = 2 };

void select_graphics_api(mov::bench::GraphicsApi api) {
  using mov::bench::GraphicsApi;
  switch (api) {
    case GraphicsApi::platform_default:
      return;
    case GraphicsApi::opengl:
      QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
      return;
    case GraphicsApi::direct3d11:
      QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
      return;
    case GraphicsApi::direct3d12:
      QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D12);
      return;
    case GraphicsApi::metal:
      QQuickWindow::setGraphicsApi(QSGRendererInterface::Metal);
      return;
    case GraphicsApi::vulkan:
      QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
      return;
  }
}

int run(const mov::bench::Options& options, int& argc, char** argv) {
  select_graphics_api(options.graphics_api);
  const QGuiApplication app{argc, argv};
  // Destroyed after the engine, so after the window it watches.
  mov::bench::BenchController controller{options};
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
    return exit_setup_failed;
  }
  controller.start(*window);
  return QGuiApplication::exec();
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
    return exit_usage;
  }
  if (std::holds_alternative<mov::bench::ShowHelp>(*command)) {
    std::cout << mov::bench::usage();
    return exit_ok;
  }
  return run(std::get<mov::bench::Options>(*command), argc, argv);
}
