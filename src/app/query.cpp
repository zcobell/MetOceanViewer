// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/query.hpp"

#include <QDate>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTime>
#include <QTimeZone>
#include <QVariant>
#include <QtCore/QtLogging>
#include <QtCore/QtTypes>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/civil_time.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/network_rows.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString text_of(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

/// A chosen row as QML's index: -1 for none.
[[nodiscard]] int qml_index_of(const std::optional<std::size_t>& row) {
  return row ? static_cast<int>(*row) : -1;
}

/// A QML index as a row; nullopt for a negative one.
[[nodiscard]] std::optional<std::size_t> row_from_qml_index(int index) {
  if (index < 0) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(index);
}

void warn_no_such_row(const char* what) {
  qWarning("query: no such %s row; nothing changed", what);
}

[[nodiscard]] Query::RangeOutcome outcome_of(view::CustomRangeError error) {
  switch (error) {
    case view::CustomRangeError::out_of_bounds:
      return Query::RangeOutcome::OutOfBounds;
    case view::CustomRangeError::empty_or_inverted:
      return Query::RangeOutcome::EmptyOrInverted;
  }
  std::unreachable();  // the switch is total
}

[[nodiscard]] qint64 ms_of(core::Time t) {
  return static_cast<qint64>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          t.time_since_epoch())
          .count());
}

/// The calendar's day 0.
[[nodiscard]] QDate epoch_day() { return QDate{1970, 1, 1}; }

/// "Dec 19, 21:12": a range bound as the Range field shows it.
[[nodiscard]] QString bound_text(const QDateTime& t) {
  return t.toString(QStringLiteral("MMM d, HH:mm"));
}

/// Why a CO-OPS station has no menus, as the Parameter field says it.
[[nodiscard]] QString unlisted_note(view::UnlistedReason reason) {
  switch (reason) {
    case view::UnlistedReason::no_catalog:
      return QStringLiteral("Waiting for the CO-OPS station list");
    case view::UnlistedReason::not_in_catalog:
      return QStringLiteral("Not in the CO-OPS station list");
    case view::UnlistedReason::offers_nothing:
      return QStringLiteral("No products offered");
  }
  std::unreachable();  // the switch is total
}

}  // namespace

Query::Query(const Selection& selection, const StationLayers& layers,
             const Clock& clock, const ZoneSource& zones,
             SettingsStore& settings, QObject* parent)
    : QObject{parent},
      selection_{&selection},
      layers_{&layers},
      clock_{&clock},
      zones_{&zones},
      settings_{&settings},
      state_{.request = {}, .display = display_of_settings()} {
  on_selection_changed();
  QObject::connect(selection_, &Selection::changed, this,
                   &Query::on_selection_changed);
  QObject::connect(layers_, &StationLayers::installed, this,
                   &Query::on_catalog_installed);
  QObject::connect(settings_, &SettingsStore::changed, this,
                   &Query::on_settings_changed);
}

Query::~Query() = default;

view::DisplayChoice Query::display_of_settings() const {
  view::DisplayChoice display = settings_->current().preferences.display;
  const auto* id = std::get_if<view::ZoneId>(&display.zone);
  if (id != nullptr and not zones_->time_zone(*id)) {
    qWarning(
        "query: the display zone %s is not a zone here; using the system's",
        std::string{id->view()}.c_str());
    display.zone = view::SystemZone{};
  }
  return display;
}

void Query::on_settings_changed() {
  const view::DisplayChoice display = display_of_settings();
  if (display == state_.display) {
    return;
  }
  const bool units = display.units != state_.display.units;
  const bool zone = display.zone != state_.display.zone;
  state_.display = display;
  if (units) {
    Q_EMIT unitsChanged();
  }
  if (zone) {
    Q_EMIT zonesChanged();
    Q_EMIT rangeChanged();  // its texts are in the zone
  }
  Q_EMIT displayChanged();
}

void Query::refresh_menus() {
  products_.set_menu(view::product_menu(state_.request.station));
  datums_.set_menu(view::datum_menu(state_.request.station));
}

void Query::set_station(view::StationChoice station) {
  state_.request.station = std::move(station);
  refresh_menus();
  Q_EMIT menusChanged();
  Q_EMIT choiceChanged();
}

void Query::on_selection_changed() {
  const io::CoopsCatalog* coops = nullptr;
  if (const auto& layer = layers_->layer<core::provider::Coops>()) {
    coops = layer->catalog.get();
  }
  set_station(view::start_choice(selection_->current(), coops));
}

void Query::on_catalog_installed(core::DataSource source) {
  if (source != core::DataSource::noaa_coops) {
    return;
  }
  const auto& layer = layers_->layer<core::provider::Coops>();
  if (not layer or not layer->catalog) {
    return;  // installed() follows an install; nothing to relist without it
  }
  view::StationChoice relisted =
      view::relist(state_.request.station, *layer->catalog);
  if (relisted == state_.request.station) {
    return;
  }
  set_station(std::move(relisted));
  Q_EMIT requestEdited();
}

void Query::adopt(const core::StationId<core::provider::Usgs>& station,
                  core::usgs::SiteSeries site) {
  if (auto adopted = view::adopt_series(state_.request.station, station,
                                        std::move(site), utc_today())) {
    set_station(*std::move(adopted));
  }
}

void Query::announce(view::EditEffect effect, void (Query::*notify)(),
                     const char* what) {
  switch (effect) {
    case view::EditEffect::request_edited:
      refresh_menus();
      Q_EMIT(this->*notify)();
      Q_EMIT requestEdited();
      return;
    case view::EditEffect::display_changed:
      refresh_menus();
      Q_EMIT(this->*notify)();
      Q_EMIT displayChanged();
      return;
    case view::EditEffect::choice_changed:
      refresh_menus();
      Q_EMIT(this->*notify)();
      return;
    case view::EditEffect::no_such_row:
      warn_no_such_row(what);
      return;
    case view::EditEffect::range_does_not_fit:
      qWarning("query: the range does not fit at this time; nothing changed");
      return;
    case view::EditEffect::unchanged:
      return;
  }
}

void Query::chooseRange(int row) {
  const auto r = row_from_qml_index(row);
  announce(r ? view::choose_range_row(state_.request, *r, clock_->now())
             : view::EditEffect::no_such_row,
           &Query::rangeChanged, "range");
}

Query::RangeOutcome Query::setCustomRange(qint64 startMs, qint64 endMs) {
  const auto range = view::custom_range(startMs, endMs);
  if (not range) {
    return outcome_of(range.error());
  }
  announce(view::set_range(state_.request, *range), &Query::rangeChanged,
           "range");
  return RangeOutcome::Accepted;
}

void Query::chooseProduct(int row) {
  const auto r = row_from_qml_index(row);
  announce(r ? view::choose_product(state_.request, *r)
             : view::EditEffect::no_such_row,
           &Query::choiceChanged, "product");
}

void Query::chooseDatum(int row) {
  const auto r = row_from_qml_index(row);
  announce(r ? view::choose_datum(state_.request, *r)
             : view::EditEffect::no_such_row,
           &Query::choiceChanged, "datum");
}

void Query::chooseUnits(int row) {
  view::DisplayChoice display = state_.display;
  const auto r = row_from_qml_index(row);
  if ((r ? view::choose_units(display, *r) : view::EditEffect::no_such_row) ==
      view::EditEffect::no_such_row) {
    warn_no_such_row("units");
    return;
  }
  // The setting; on_settings_changed shows it.
  settings_->update([units = display.units](view::UserSettings& s) {
    s.preferences.display.units = units;
  });
}

void Query::chooseQuickZone(int row) {
  const std::vector<view::DisplayZone> zones = quick_zones();
  const auto r = row_from_qml_index(row);
  if (not r or *r >= zones.size()) {
    warn_no_such_row("zone");
    return;
  }
  settings_->update([&zone = zones[*r]](view::UserSettings& s) {
    s.preferences.display.zone = zone;
  });
}

QTimeZone Query::display_zone() const {
  if (const auto* id = std::get_if<view::ZoneId>(&state_.display.zone)) {
    if (auto zone = zones_->time_zone(*id)) {
      return *std::move(zone);
    }
  }
  return QTimeZone{QTimeZone::LocalTime};
}

std::optional<core::TimeRange> Query::covered() const {
  const auto range = core::range_at(state_.request.range, clock_->now());
  return range ? std::optional{*range} : std::nullopt;
}

std::chrono::sys_days Query::utc_today() const {
  return std::chrono::floor<std::chrono::days>(clock_->now());
}

QStringList Query::rangeNames() {
  QStringList names;
  for (const std::string_view label : view::range_menu_labels) {
    names.push_back(text_of(label));
  }
  return names;
}

int Query::rangeIndex() const {
  return static_cast<int>(view::range_row(state_.request.range));
}

QString Query::rangeText() const {
  if (const auto preset = view::preset_of(state_.request.range)) {
    return text_of(view::info(*preset).label);
  }
  const auto range = covered();
  if (not range) {
    return text_of(view::custom_range_label);
  }
  const QTimeZone zone = display_zone();
  return QStringLiteral("%1 – %2").arg(
      bound_text(QDateTime::fromMSecsSinceEpoch(ms_of(range->begin()), zone)),
      bound_text(QDateTime::fromMSecsSinceEpoch(ms_of(range->end()), zone)));
}

QString Query::rangeDescription() const {
  const auto range = covered();
  if (not range) {
    return rangeNames().at(rangeIndex());
  }
  const QString name = rangeNames().at(rangeIndex());
  const QTimeZone zone = display_zone();
  const QDateTime end =
      QDateTime::fromMSecsSinceEpoch(ms_of(range->end()), zone);
  return QStringLiteral("%1, %2 to %3 %4")
      .arg(name,
           bound_text(
               QDateTime::fromMSecsSinceEpoch(ms_of(range->begin()), zone)),
           bound_text(end), end.timeZoneAbbreviation());
}

bool Query::rangeFits() const { return covered().has_value(); }

qint64 Query::rangeStartMs() const {
  return covered()
      .transform([](const core::TimeRange& r) { return ms_of(r.begin()); })
      .value_or(0);
}

qint64 Query::rangeEndMs() const {
  return covered()
      .transform([](const core::TimeRange& r) { return ms_of(r.end()); })
      .value_or(0);
}

bool Query::rangeApplies() const {
  return view::source_of(state_.request.station).has_value();
}

QVariant Query::earliestDay() const {
  const auto limit =
      view::source_of(state_.request.station).and_then(&view::history_limit);
  if (not limit) {
    return {};
  }
  const auto first = view::earliest_day(*limit, utc_today());
  if (not first) {
    return {};
  }
  return static_cast<int>(first->time_since_epoch().count());
}

QString Query::historyNote() const {
  const auto source = view::source_of(state_.request.station);
  if (not source) {
    return {};
  }
  const auto network = view::network_index(*source);
  const auto limit = view::history_limit(*source);
  if (not network or not limit) {
    return {};
  }
  return QString::fromStdString(
      view::history_note(view::network_table[*network].label, *limit));
}

QStringList Query::presetSpans() const {
  const core::Time now = clock_->now();
  const QTimeZone zone = display_zone();
  QStringList spans;
  for (const view::RangePresetInfo& row : view::range_preset_table) {
    const auto range = core::range_at(view::range_of(row.preset), now);
    spans.push_back(range ? QStringLiteral("%1 – now")
                                .arg(bound_text(QDateTime::fromMSecsSinceEpoch(
                                    ms_of(range->begin()), zone)))
                          : QString{});
  }
  return spans;
}

QVariant Query::parseInstant(const QString& text) const {
  const auto civil = view::parse_civil_time(text.toStdString());
  if (not civil) {
    return {};
  }
  const auto minutes = civil->time_of_day.count();
  constexpr int minutes_per_hour = 60;
  const QDateTime t{
      QDate{static_cast<int>(civil->date.year()),
            static_cast<int>(static_cast<unsigned>(civil->date.month())),
            static_cast<int>(static_cast<unsigned>(civil->date.day()))},
      QTime{static_cast<int>(minutes / minutes_per_hour),
            static_cast<int>(minutes % minutes_per_hour)},
      display_zone()};
  if (not t.isValid()) {
    return {};
  }
  return t.toMSecsSinceEpoch();
}

QString Query::formatInstant(qint64 ms) const {
  const QDateTime t = QDateTime::fromMSecsSinceEpoch(ms, display_zone());
  const QDate d = t.date();
  const QTime time = t.time();
  return QString::fromStdString(view::format_civil_time(
      {.date = std::chrono::year{d.year()} /
               std::chrono::month{static_cast<unsigned>(d.month())} /
               std::chrono::day{static_cast<unsigned>(d.day())},
       .time_of_day = std::chrono::hours{time.hour()} +
                      std::chrono::minutes{time.minute()}}));
}

int Query::dayOfInstant(qint64 ms) const {
  return static_cast<int>(epoch_day().daysTo(
      QDateTime::fromMSecsSinceEpoch(ms, display_zone()).date()));
}

qint64 Query::instantOnDay(int day, qint64 like) const {
  const QTimeZone zone = display_zone();
  return QDateTime{epoch_day().addDays(day),
                   QDateTime::fromMSecsSinceEpoch(like, zone).time(), zone}
      .toMSecsSinceEpoch();
}

int Query::today() const { return dayOfInstant(ms_of(clock_->now())); }

int Query::productIndex() const {
  return qml_index_of(view::product_menu(state_.request.station).chosen);
}
bool Query::seriesPending() const {
  return view::series_pending(state_.request.station);
}

QString Query::parameterNote() const {
  const view::StationChoice& station = state_.request.station;
  if (view::series_pending(station)) {
    return QStringLiteral("Loading the site's series…");
  }
  if (const auto* unlisted = std::get_if<view::CoopsUnlisted>(&station)) {
    return unlisted_note(unlisted->reason);
  }
  if (std::holds_alternative<view::ProjectStation>(station)) {
    return QStringLiteral("Every series of the file");
  }
  return {};
}

int Query::datumIndex() const {
  return qml_index_of(view::datum_menu(state_.request.station).chosen);
}
bool Query::datumApplies() const {
  return view::datum_applies(state_.request.station);
}

QString Query::datumNote() const {
  if (datums_.total() == 0 or datumApplies()) {
    return {};
  }
  return QStringLiteral("%1 takes no datum").arg(products_.chosenLabel());
}

QStringList Query::unitNames() {
  QStringList names;
  for (const view::UnitSystemRow& row : view::unit_system_menu) {
    names.push_back(text_of(row.label));
  }
  return names;
}

int Query::unitIndex() const {
  return static_cast<int>(view::unit_row(state_.display.units));
}

QString Query::zoneName() const {
  return QString::fromStdString(
      view::zone_label(state_.display.zone, zones_->system_zone_id()));
}

QString Query::zoneAbbreviation() const {
  return QDateTime::fromMSecsSinceEpoch(ms_of(clock_->now()), display_zone())
      .timeZoneAbbreviation();
}

QString Query::zoneNote() const {
  const QString abbreviation = zoneAbbreviation();
  const QString id =
      std::holds_alternative<view::SystemZone>(state_.display.zone)
          ? QString::fromStdString(zones_->system_zone_id())
          : zoneName();
  if (abbreviation == id) {
    return QStringLiteral("Times in %1").arg(id);
  }
  return QStringLiteral("Times in %1 (%2)").arg(abbreviation, id);
}

std::vector<view::DisplayZone> Query::quick_zones() const {
  std::vector<view::DisplayZone> zones{view::SystemZone{}};
  if (const auto utc = view::ZoneId::make("UTC")) {
    zones.emplace_back(*utc);
  }
  if (not view::zone_row(zones, state_.display.zone)) {
    zones.push_back(state_.display.zone);
  }
  return zones;
}

QStringList Query::quickZoneNames() const {
  const std::string system_id = zones_->system_zone_id();
  QStringList names;
  for (const view::DisplayZone& zone : quick_zones()) {
    names.push_back(QString::fromStdString(view::zone_label(zone, system_id)));
  }
  return names;
}

int Query::quickZoneIndex() const {
  return qml_index_of(view::zone_row(quick_zones(), state_.display.zone));
}

}  // namespace mov::app
