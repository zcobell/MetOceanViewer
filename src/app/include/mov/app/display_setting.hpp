// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <optional>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/display.hpp"

namespace mov::app {

/// The units and the display time zone (docs/gui-design.md §4.7, §4.10,
/// decision 120): the user's one setting, which only this object reads
/// from the settings and writes there. Settings › Units & time and the
/// quick menu on the chart's units line edit it; Details, the Range
/// field's texts, the map's scale and the search read it.
///
/// A stored zone the platform does not know (`zones.time_zone` has none)
/// shows as the system's everywhere, Settings included. It is logged once
/// and stays in the file until the user picks another.
///
/// QML picks rows by index, checked here: an index that is no row is logged
/// and changes nothing. Registered for QML by ui as the uncreatable type
/// `DisplaySetting`. GUI thread. Not final: QML's registration derives from
/// it.
class DisplaySetting : public QObject {
  Q_OBJECT
  /// The units menu (Metric, English) and the setting's row.
  Q_PROPERTY(QStringList unitNames READ unitNames CONSTANT FINAL)
  Q_PROPERTY(int unitIndex READ unitIndex NOTIFY unitsChanged FINAL)
  /// The platform's zones, the system's first; until the platform's list
  /// is built (off the GUI thread) only the system's and the setting's.
  /// Several hundred rows: notified only when they change.
  Q_PROPERTY(QStringList zoneNames READ zoneNames NOTIFY zoneNamesChanged FINAL)
  /// The setting's row of zoneNames.
  Q_PROPERTY(int zoneIndex READ zoneIndex NOTIFY zoneIndexChanged FINAL)
  /// The quick menu's zones: the system's, UTC, and the named one set last
  /// in this session, if any, so the user can go back to it.
  /// Notified only when they change: a choice in the menu never remakes the
  /// menu's own rows.
  Q_PROPERTY(QStringList quickZoneNames READ quickZoneNames NOTIFY
                 quickZoneNamesChanged FINAL)
  Q_PROPERTY(int quickZoneIndex READ quickZoneIndex NOTIFY zoneChanged FINAL)
  /// The zone's label: "UTC", "System (America/Chicago)".
  Q_PROPERTY(QString zoneName READ zoneName NOTIFY zoneChanged FINAL)
  /// What its clocks are called now (clock_name): "UTC", "CST", "UTC−03:00".
  Q_PROPERTY(
      QString zoneAbbreviation READ zoneAbbreviation NOTIFY zoneChanged FINAL)
  /// "Times in CST (America/Chicago)": the Range popover's zone line.
  Q_PROPERTY(QString zoneNote READ zoneNote NOTIFY zoneChanged FINAL)

 public:
  /// Each reference outlives this object.
  DisplaySetting(SettingsStore& settings, const ZoneSource& zones,
                 const Clock& clock, QObject* parent = nullptr);
  DisplaySetting(const DisplaySetting&) = delete;
  DisplaySetting& operator=(const DisplaySetting&) = delete;
  DisplaySetting(DisplaySetting&&) = delete;
  DisplaySetting& operator=(DisplaySetting&&) = delete;
  ~DisplaySetting() override;

  /// Sets the units to a row of unitNames.
  Q_INVOKABLE void chooseUnits(int row);
  /// Sets the zone to a row of zoneNames, or of quickZoneNames.
  Q_INVOKABLE void chooseZone(int row);
  Q_INVOKABLE void chooseQuickZone(int row);

  /// The units and the zone in use: the setting's, an unknown zone replaced
  /// by the system's.
  [[nodiscard]] const view::DisplayChoice& choice() const noexcept {
    return choice_;
  }
  [[nodiscard]] core::UnitSystem units() const noexcept {
    return choice_.units;
  }
  /// The zone, for display only (§4.2): the system's is
  /// QTimeZone::LocalTime, so it follows the system during the session.
  [[nodiscard]] QTimeZone time_zone() const;

  [[nodiscard]] static QStringList unitNames();
  [[nodiscard]] int unitIndex() const;
  [[nodiscard]] QStringList zoneNames() const;
  [[nodiscard]] int zoneIndex() const;
  [[nodiscard]] QStringList quickZoneNames() const;
  [[nodiscard]] int quickZoneIndex() const;
  [[nodiscard]] QString zoneName() const;
  [[nodiscard]] QString zoneAbbreviation() const;
  [[nodiscard]] QString zoneNote() const;

 Q_SIGNALS:
  /// The units or the zone in use changed: what is shown is shown again.
  /// Emitted once per change, after unitsChanged and zoneChanged.
  void changed();
  void unitsChanged();
  void zoneChanged();
  void quickZoneNamesChanged();
  void zoneNamesChanged();
  void zoneIndexChanged();

 private:
  /// `set` with an unknown zone replaced by the system's.
  [[nodiscard]] view::DisplayChoice resolved(view::DisplayChoice set) const;
  void on_settings_changed();
  void install_zones(std::vector<view::DisplayZone> zones);
  /// Adds the zone in use to the zone menu when it lacks it; whether it
  /// did.
  bool list_zone();
  /// Keeps a named zone in use for the quick menu; whether it is a new one.
  bool remember_zone();
  void choose_zone(const view::DisplayZone& zone);
  [[nodiscard]] std::vector<view::DisplayZone> quick_zones() const;
  [[nodiscard]] QStringList labels(
      const std::vector<view::DisplayZone>& zones) const;

  SettingsStore* settings_;
  const ZoneSource* zones_;
  const Clock* clock_;
  /// The setting as stored, to tell its change from another setting's.
  view::DisplayChoice stored_;
  view::DisplayChoice choice_;
  /// The system zone first; the zone in use always in it.
  std::vector<view::DisplayZone> zone_menu_{view::SystemZone{}};
  /// The named zone, other than UTC, in use last in this session.
  std::optional<view::ZoneId> last_named_;
};

}  // namespace mov::app
