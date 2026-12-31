// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/display_setting.hpp"

#include <QDateTime>
#include <QFuture>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QtCore/QtLogging>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/display.hpp"
#include "mov/view/settings.hpp"

namespace mov::app {

namespace {

/// `row` of a menu of `size` rows, or nullopt (logged) when it is none.
[[nodiscard]] std::optional<std::size_t> checked_row(int row, std::size_t size,
                                                     const char* what) {
  if (row < 0 or std::cmp_greater_equal(row, size)) {
    qWarning("display: no such %s row (%d); nothing changed", what, row);
    return std::nullopt;
  }
  return static_cast<std::size_t>(row);
}

[[nodiscard]] int qml_index_of(const std::optional<std::size_t>& row) {
  return row ? static_cast<int>(*row) : -1;
}

}  // namespace

DisplaySetting::DisplaySetting(SettingsStore& settings, const ZoneSource& zones,
                               const Clock& clock, QObject* parent)
    : QObject{parent},
      settings_{&settings},
      zones_{&zones},
      clock_{&clock},
      stored_{settings.current().preferences.display},
      choice_{resolved(stored_)} {
  remember_zone();
  list_zone();
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &DisplaySetting::on_settings_changed);
  zones_->zone_menu().then(
      this, [this](QFuture<std::vector<view::DisplayZone>> menu) {
        install_zones(providers::take_finished(menu));
      });
}

DisplaySetting::~DisplaySetting() = default;

view::DisplayChoice DisplaySetting::resolved(view::DisplayChoice set) const {
  const auto* id = std::get_if<view::ZoneId>(&set.zone);
  if (id != nullptr and not zones_->time_zone(*id)) {
    qWarning("display: the time zone %s is not a zone here; using the system's",
             std::string{id->view()}.c_str());
    set.zone = view::SystemZone{};
  }
  return set;
}

void DisplaySetting::on_settings_changed() {
  const view::DisplayChoice& set = settings_->current().preferences.display;
  if (set == stored_) {
    return;  // another setting
  }
  // The same zone is not resolved again: an unknown one would warn again.
  const view::DisplayChoice next =
      set.zone == stored_.zone
          ? view::DisplayChoice{.units = set.units, .zone = choice_.zone}
          : resolved(set);
  stored_ = set;
  const view::DisplayChoice before = std::exchange(choice_, next);
  if (choice_ == before) {
    return;
  }
  if (choice_.units != before.units) {
    Q_EMIT unitsChanged();
  }
  if (choice_.zone != before.zone) {
    if (remember_zone()) {
      Q_EMIT quickZoneNamesChanged();
    }
    if (list_zone()) {
      Q_EMIT zoneNamesChanged();
    }
    Q_EMIT zoneIndexChanged();
    Q_EMIT zoneChanged();
  }
  Q_EMIT changed();
}

void DisplaySetting::install_zones(std::vector<view::DisplayZone> zones) {
  if (zones.empty()) {
    qWarning("display: the zone list was not built; the system's zone only");
    zones.emplace_back(view::SystemZone{});
  }
  zone_menu_ = std::move(zones);
  list_zone();
  Q_EMIT zoneNamesChanged();
  Q_EMIT zoneIndexChanged();
}

bool DisplaySetting::list_zone() {
  if (view::zone_row(zone_menu_, choice_.zone)) {
    return false;
  }
  zone_menu_.insert(std::next(zone_menu_.begin()), choice_.zone);
  return true;
}

bool DisplaySetting::remember_zone() {
  const auto* id = std::get_if<view::ZoneId>(&choice_.zone);
  if (id == nullptr or id->view() == "UTC" or last_named_ == *id) {
    return false;
  }
  last_named_ = *id;
  return true;
}

void DisplaySetting::chooseUnits(int row) {
  const auto r = checked_row(row, view::unit_system_menu.size(), "units");
  if (not r) {
    return;
  }
  settings_->update(
      [units = view::unit_system_menu[*r].system](view::UserSettings& s) {
        s.preferences.display.units = units;
      });
}

void DisplaySetting::chooseZone(int row) {
  if (const auto r = checked_row(row, zone_menu_.size(), "zone")) {
    choose_zone(zone_menu_[*r]);
  }
}

void DisplaySetting::chooseQuickZone(int row) {
  const std::vector<view::DisplayZone> zones = quick_zones();
  if (const auto r = checked_row(row, zones.size(), "quick zone")) {
    choose_zone(zones[*r]);
  }
}

void DisplaySetting::choose_zone(const view::DisplayZone& zone) {
  // By value: the update changes the menu `zone` may be a row of.
  settings_->update(
      [zone](view::UserSettings& s) { s.preferences.display.zone = zone; });
}

QTimeZone DisplaySetting::time_zone() const {
  if (const auto* id = std::get_if<view::ZoneId>(&choice_.zone)) {
    if (auto zone = zones_->time_zone(*id)) {
      return *std::move(zone);
    }
  }
  return QTimeZone{QTimeZone::LocalTime};
}

QStringList DisplaySetting::unitNames() {
  return to_list(view::unit_system_menu |
                 std::views::transform([](const view::UnitSystemRow& row) {
                   return to_qstring(row.label);
                 }));
}

int DisplaySetting::unitIndex() const {
  return static_cast<int>(view::unit_row(choice_.units));
}

QStringList DisplaySetting::labels(
    const std::vector<view::DisplayZone>& zones) const {
  const std::string system_id = zones_->system_zone_id();
  return to_list(zones |
                 std::views::transform([&](const view::DisplayZone& zone) {
                   return to_qstring(view::zone_label(zone, system_id));
                 }));
}

QStringList DisplaySetting::zoneNames() const { return labels(zone_menu_); }

int DisplaySetting::zoneIndex() const {
  return qml_index_of(view::zone_row(zone_menu_, choice_.zone));
}

std::vector<view::DisplayZone> DisplaySetting::quick_zones() const {
  std::vector<view::DisplayZone> zones{view::SystemZone{}};
  if (const auto utc = view::ZoneId::make("UTC")) {
    zones.emplace_back(*utc);
  }
  if (last_named_) {
    zones.emplace_back(*last_named_);
  }
  return zones;
}

QStringList DisplaySetting::quickZoneNames() const {
  return labels(quick_zones());
}

int DisplaySetting::quickZoneIndex() const {
  return qml_index_of(view::zone_row(quick_zones(), choice_.zone));
}

QString DisplaySetting::zoneName() const {
  return QString::fromStdString(
      view::zone_label(choice_.zone, zones_->system_zone_id()));
}

QString DisplaySetting::zoneAbbreviation() const {
  const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
      clock_->now().time_since_epoch());
  return clock_name(QDateTime::fromMSecsSinceEpoch(now.count(), time_zone()));
}

QString DisplaySetting::zoneNote() const {
  const QString abbreviation = zoneAbbreviation();
  const QString id = std::holds_alternative<view::SystemZone>(choice_.zone)
                         ? QString::fromStdString(zones_->system_zone_id())
                         : zoneName();
  if (abbreviation == id) {
    return QStringLiteral("Times in %1").arg(id);
  }
  return QStringLiteral("Times in %1 (%2)").arg(abbreviation, id);
}

}  // namespace mov::app
