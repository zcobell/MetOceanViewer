// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Whether the rail's drawer is open (mov/app/side_panel_state.hpp,
// decision 104): closed at first, remembered in the settings.

#include <QObject>
#include <catch2/catch_test_macros.hpp>

#include "mov/app/settings_store.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/view/settings.hpp"

TEST_CASE("the drawer is closed at first and its state is stored",
          "[app][side_panel]") {
  mov::app::SettingsStore settings{mov::view::UserSettings{}};
  mov::app::SidePanelState panel{settings};
  int changes = 0;
  QObject::connect(&panel, &mov::app::SidePanelState::openChanged,
                   [&changes] { ++changes; });
  CHECK_FALSE(panel.open());
  panel.setOpen(true);
  CHECK(panel.open());
  CHECK(settings.current().remembered.side_panel_open);
  panel.setOpen(true);  // no change, no signal
  CHECK(changes == 1);
  // A change made elsewhere reaches it.
  settings.update(
      [](mov::view::UserSettings& s) { s.remembered.side_panel_open = false; });
  CHECK_FALSE(panel.open());
  CHECK(changes == 2);
}

TEST_CASE("the drawer opens as the stored settings left it",
          "[app][side_panel]") {
  mov::view::UserSettings stored;
  stored.remembered.side_panel_open = true;
  mov::app::SettingsStore settings{stored};
  const mov::app::SidePanelState panel{settings};
  CHECK(panel.open());
}
