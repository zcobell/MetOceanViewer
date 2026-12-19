// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// FirstRun (docs/gui-design.md §6.6, decision 76): the first-run card shows
// until dismissed, the dismissal is kept in the settings, and the card's
// update note follows `updates/enabled`.

#include <QObject>
#include <catch2/catch_test_macros.hpp>

#include "mov/app/first_run.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::FirstRun;
using mov::app::SettingsStore;
using mov::view::UserSettings;

/// Counts a FirstRun's change signals.
struct SignalCounts {
  explicit SignalCounts(const FirstRun& first_run) {
    QObject::connect(&first_run, &FirstRun::shownChanged,
                     [this] { ++shown_changes; });
    QObject::connect(&first_run, &FirstRun::updateCheckOnChanged,
                     [this] { ++update_check_changes; });
  }
  int shown_changes = 0;
  int update_check_changes = 0;
};

}  // namespace

TEST_CASE("the first-run card shows on a first run, with the check on",
          "[app][first_run]") {
  SettingsStore store{UserSettings{}};
  const FirstRun first_run{store};
  CHECK(first_run.shown());
  CHECK(first_run.updateCheckOn());
}

TEST_CASE("dismissing the first-run card is stored in the settings",
          "[app][first_run]") {
  SettingsStore store{UserSettings{}};
  FirstRun first_run{store};
  const SignalCounts counts{first_run};
  int store_changes = 0;
  QObject::connect(&store, &SettingsStore::changed,
                   [&store_changes] { ++store_changes; });
  first_run.dismiss();

  SECTION("once: hidden, stored, one signal each") {
    CHECK_FALSE(first_run.shown());
    CHECK(store.current().remembered.first_run_dismissed);
    CHECK(counts.shown_changes == 1);
    CHECK(store_changes == 1);
    CHECK(counts.update_check_changes == 0);
  }

  SECTION("again: nothing more happens") {
    first_run.dismiss();
    CHECK_FALSE(first_run.shown());
    CHECK(counts.shown_changes == 1);
    CHECK(store_changes == 1);
  }
}

TEST_CASE("a dismissal read from the settings keeps the card hidden",
          "[app][first_run]") {
  SettingsStore store{UserSettings{
      .preferences = {},
      .remembered = {
          .first_run_dismissed = true, .favorites = {}, .recents = {}}}};
  const FirstRun first_run{store};
  CHECK_FALSE(first_run.shown());
}

TEST_CASE("the first-run card's update note follows the setting",
          "[app][first_run]") {
  SettingsStore store{UserSettings{}};
  const FirstRun first_run{store};
  const SignalCounts counts{first_run};

  SECTION("the check turned off: the note goes, the card stays") {
    store.update([](UserSettings& settings) {
      settings.preferences.updates_enabled = false;
    });
    CHECK_FALSE(first_run.updateCheckOn());
    CHECK(first_run.shown());
    CHECK(counts.update_check_changes == 1);
    CHECK(counts.shown_changes == 0);
  }

  SECTION("a change elsewhere in the settings says nothing") {
    store.update([](UserSettings& settings) {
      settings.preferences.theme = mov::view::ThemePreference::dark;
    });
    CHECK(first_run.updateCheckOn());
    CHECK(counts.update_check_changes == 0);
    CHECK(counts.shown_changes == 0);
  }
}
