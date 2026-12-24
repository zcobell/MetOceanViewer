// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The units and time zone (mov/app/display_setting.hpp; docs/gui-design.md
// §4.7, §4.10): the setting's menus for Settings and the quick menu on the
// chart's units line, what each change emits, and a stored zone the platform
// does not know.

#include <QtCore/qlogging.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QtCore/QtGlobal>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string_view>

#include "catalog_test_support.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/display.hpp"
#include "mov/view/settings.hpp"

namespace {

using mov::app::DisplaySetting;
using mov::core::UnitSystem;
namespace view = mov::view;
using namespace std::chrono_literals;

view::ZoneId zone(std::string_view id) {
  auto z = view::ZoneId::make(id);
  REQUIRE(z.has_value());
  return *z;
}

/// The settings with `choice` as the units and zone.
view::UserSettings settings_with(const view::DisplayChoice& choice) {
  view::UserSettings settings;
  settings.preferences.display = choice;
  return settings;
}

/// The setting over a platform whose system zone is America/Chicago.
struct Rig {
  explicit Rig(const view::DisplayChoice& choice = {})
      : settings{settings_with(choice)} {}

  void set(const view::DisplayChoice& choice) {
    settings.update(
        [&choice](view::UserSettings& s) { s.preferences.display = choice; });
  }
  [[nodiscard]] const view::DisplayChoice& stored() const {
    return settings.current().preferences.display;
  }
  /// Lets the platform's list of zones arrive.
  void list_zones() {
    zones.release();
    REQUIRE(mov::test::drive_until(
        [this] { return display.zoneNames().size() > 3; }, 10s));
  }

  mov::test::ManualTime time{mov::test::app::mid_november()};
  mov::test::FakeZones zones{{"UTC", "America/Chicago", "Etc/GMT+5"}};
  mov::app::SettingsStore settings;
  DisplaySetting display{settings, zones, time};
};

/// Counts a DisplaySetting's signals.
struct Signals {
  explicit Signals(const DisplaySetting& display) {
    const auto count = [&display](auto signal, int& n) {
      QObject::connect(&display, signal, [&n] { ++n; });
    };
    count(&DisplaySetting::changed, changed);
    count(&DisplaySetting::unitsChanged, units);
    count(&DisplaySetting::zoneChanged, zone);
    count(&DisplaySetting::zoneNamesChanged, zone_names);
    count(&DisplaySetting::quickZoneNamesChanged, quick_names);
  }
  int changed = 0;
  int units = 0;
  int zone = 0;
  int zone_names = 0;
  int quick_names = 0;
};

/// The warnings logged, while it lives. One at a time.
class Warnings {
 public:
  Warnings() : previous_{qInstallMessageHandler(&Warnings::handle)} {}
  Warnings(const Warnings&) = delete;
  Warnings& operator=(const Warnings&) = delete;
  Warnings(Warnings&&) = delete;
  Warnings& operator=(Warnings&&) = delete;
  ~Warnings() { qInstallMessageHandler(previous_); }

  [[nodiscard]] static int count() { return count_; }

 private:
  static void handle(QtMsgType type, const QMessageLogContext& /*context*/,
                     const QString& /*text*/) {
    if (type == QtWarningMsg) {
      ++count_;
    }
  }
  static inline int count_ = 0;
  QtMessageHandler previous_;
};

}  // namespace

TEST_CASE("the units are chosen from the menu", "[app][display_setting]") {
  Rig rig;
  const Signals s{rig.display};
  CHECK(DisplaySetting::unitNames() == QStringList{"Metric", "English"});
  CHECK(rig.display.unitIndex() == 0);
  rig.display.chooseUnits(1);
  CHECK(rig.display.unitIndex() == 1);
  CHECK(rig.display.units() == UnitSystem::english);
  CHECK(rig.stored().units == UnitSystem::english);
  CHECK(s.changed == 1);
  CHECK(s.units == 1);
  CHECK(s.zone == 0);
  rig.display.chooseUnits(1);  // chosen already
  rig.display.chooseUnits(2);  // no rows
  rig.display.chooseUnits(-1);
  CHECK(s.changed == 1);
}

TEST_CASE("the zone is chosen from the platform's zones",
          "[app][display_setting]") {
  Rig rig;
  CHECK(rig.display.zoneIndex() == 0);  // the system's, alone at first
  CHECK(rig.display.zoneNames().size() == 1);
  rig.list_zones();
  const auto chicago =
      static_cast<int>(rig.display.zoneNames().indexOf("America/Chicago"));
  REQUIRE(chicago > 0);
  const Signals s{rig.display};
  rig.display.chooseZone(chicago);
  CHECK(rig.stored().zone == view::DisplayZone{zone("America/Chicago")});
  CHECK(rig.display.zoneIndex() == chicago);
  CHECK(s.zone == 1);
  CHECK(s.changed == 1);
  CHECK(s.zone_names == 0);  // listed: the menu is not made again
  rig.display.chooseZone(-1);
  CHECK(rig.display.zoneIndex() == chicago);
}

TEST_CASE("the zone from the quick menu", "[app][display_setting]") {
  Rig rig;
  DisplaySetting& d = rig.display;
  CHECK(d.quickZoneNames() == QStringList{"System (America/Chicago)", "UTC"});
  CHECK(d.quickZoneIndex() == 0);
  CHECK(d.zoneName() == "System (America/Chicago)");
  const Signals s{d};
  d.chooseQuickZone(1);
  CHECK(d.quickZoneIndex() == 1);
  CHECK(d.zoneName() == "UTC");
  CHECK(d.zoneNote() == "Times in UTC");
  CHECK(d.time_zone().id() == "UTC");
  CHECK(rig.stored().zone == view::DisplayZone{zone("UTC")});
  CHECK(s.changed == 1);
  CHECK(s.zone == 1);
  CHECK(s.quick_names == 0);  // the menu's own rows stay
  d.chooseQuickZone(1);
  d.chooseQuickZone(2);  // no row yet
  d.chooseQuickZone(-1);
  CHECK(s.changed == 1);
  d.chooseQuickZone(0);
  CHECK(d.time_zone() == QTimeZone{QTimeZone::LocalTime});
  CHECK(s.changed == 2);
}

TEST_CASE("a named zone stays in the quick menu for the session",
          "[app][display_setting]") {
  Rig rig{{.zone = zone("Etc/GMT+5")}};
  DisplaySetting& d = rig.display;
  const QStringList three{"System (America/Chicago)", "UTC", "Etc/GMT+5"};
  CHECK(d.quickZoneNames() == three);
  CHECK(d.quickZoneIndex() == 2);
  d.chooseQuickZone(1);
  CHECK(d.quickZoneNames() == three);
  d.chooseQuickZone(2);
  CHECK(d.zoneName() == "Etc/GMT+5");
  CHECK(d.time_zone().id() == "Etc/GMT+5");
}

TEST_CASE("a change in Settings is shown at once", "[app][display_setting]") {
  Rig rig;
  const Signals s{rig.display};
  rig.set({.units = UnitSystem::english, .zone = zone("Etc/GMT+5")});
  CHECK(rig.display.unitIndex() == 1);
  CHECK(rig.display.zoneName() == "Etc/GMT+5");
  CHECK(s.changed == 1);  // once for both
  CHECK(s.units == 1);
  CHECK(s.zone == 1);
  // Another setting: nothing here.
  rig.settings.update(
      [](view::UserSettings& u) { u.preferences.updates_enabled = false; });
  CHECK(s.changed == 1);
}

TEST_CASE("the zone's note has the abbreviation the platform gives",
          "[app][display_setting]") {
  const Rig rig{{.zone = zone("America/Chicago")}};
  // "CST" on most platforms, "GMT-6" on some.
  const QString abbreviation = rig.display.zoneAbbreviation();
  CHECK_FALSE(abbreviation.isEmpty());
  CHECK(rig.display.zoneNote() ==
        QStringLiteral("Times in %1 (America/Chicago)").arg(abbreviation));
}

TEST_CASE("a stored zone the platform does not know shows as the system's",
          "[app][display_setting]") {
  const Warnings warnings;
  const int before = Warnings::count();
  Rig rig{{.units = UnitSystem::english, .zone = zone("Nowhere/Land")}};
  DisplaySetting& d = rig.display;
  CHECK(d.choice() == view::DisplayChoice{.units = UnitSystem::english,
                                          .zone = view::SystemZone{}});
  CHECK(d.time_zone() == QTimeZone{QTimeZone::LocalTime});
  // In Settings as in the quick menu.
  CHECK(d.zoneIndex() == 0);
  CHECK(d.quickZoneIndex() == 0);
  CHECK_FALSE(d.zoneNames().contains("Nowhere/Land"));
  CHECK(Warnings::count() == before + 1);
  // Other settings do not warn again, and the file keeps the zone.
  d.chooseUnits(0);
  rig.settings.update(
      [](view::UserSettings& u) { u.preferences.updates_enabled = false; });
  CHECK(Warnings::count() == before + 1);
  CHECK(rig.stored().zone == view::DisplayZone{zone("Nowhere/Land")});
  // Picking the system's row settles it.
  d.chooseZone(0);
  CHECK(rig.stored().zone == view::DisplayZone{view::SystemZone{}});
}
