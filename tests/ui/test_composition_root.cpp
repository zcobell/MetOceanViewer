// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The composition root (mov/ui/application.hpp, docs/gui-design.md §4.1),
// without loading its window, which needs the map.

#include <QObject>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "mov/app/app_services.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"

// The engine goes first, so no QML object outlives the AppState it refers
// to; then AppState; then AppServices (members declared in that order).
TEST_CASE("The composition root destroys the engine before the state",
          "[ui][composition]") {
  std::vector<std::string> destroyed;
  {
    const mov::test::ScratchDir dir;
    mov::ui::CompositionRoot root{
        mov::app::AppServicesOptions::in_directory(dir.path()),
        mov::ui::NoMapboxCheck{}};
    QObject::connect(&root.engine(), &QObject::destroyed,
                     [&destroyed] { destroyed.emplace_back("engine"); });
    QObject::connect(&root.state(), &QObject::destroyed,
                     [&destroyed] { destroyed.emplace_back("state"); });
  }
  CHECK(destroyed == std::vector<std::string>{"engine", "state"});
}
