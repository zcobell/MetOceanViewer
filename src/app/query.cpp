// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/query.hpp"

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
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString text_of(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

[[nodiscard]] QStringList labels_of(const view::Menu& menu) {
  QStringList out;
  out.reserve(static_cast<qsizetype>(menu.rows.size()));
  for (const view::MenuRow& row : menu.rows) {
    out.push_back(text_of(row.label));
  }
  return out;
}

[[nodiscard]] QStringList details_of(const view::Menu& menu) {
  QStringList out;
  out.reserve(static_cast<qsizetype>(menu.rows.size()));
  for (const view::MenuRow& row : menu.rows) {
    out.push_back(text_of(row.detail));
  }
  return out;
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

/// `menu` (the system zone first) with `zone` in it: inserted after the
/// system zone when missing (a zone the platform knows by an id it does
/// not list). Built afresh rather than by insert(): GCC 14 at -O2 inlines
/// the insert into the one-element menu of the constructor and reports a
/// false -Warray-bounds on the element shift (it cannot see the
/// reallocation).
[[nodiscard]] std::vector<view::DisplayZone> with_zone(
    std::vector<view::DisplayZone> menu, const view::DisplayZone& zone) {
  if (view::zone_row(menu, zone)) {
    return menu;
  }
  const auto rest = menu.empty() ? menu.begin() : std::next(menu.begin());
  std::vector<view::DisplayZone> out;
  out.reserve(menu.size() + 1);
  out.insert(out.end(), std::make_move_iterator(menu.begin()),
             std::make_move_iterator(rest));
  out.push_back(zone);
  out.insert(out.end(), std::make_move_iterator(rest),
             std::make_move_iterator(menu.end()));
  return out;
}

[[nodiscard]] Query::RangeOutcome outcome_of(view::CustomRangeError error) {
  switch (error) {
    case view::CustomRangeError::out_of_bounds:
      return Query::RangeOutcome::out_of_bounds;
    case view::CustomRangeError::empty_or_inverted:
      return Query::RangeOutcome::empty_or_inverted;
  }
  std::unreachable();  // the switch is total
}

[[nodiscard]] qint64 ms_of(core::Time t) {
  return static_cast<qint64>(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          t.time_since_epoch())
          .count());
}

}  // namespace

Query::Query(const Selection& selection, const StationLayers& layers,
             const Clock& clock, const ZoneSource& zones,
             const view::DisplayChoice& defaults, QObject* parent)
    : QObject{parent},
      selection_{&selection},
      layers_{&layers},
      clock_{&clock},
      zones_{&zones},
      state_{.request = {}, .display = resolve_default_zone(defaults, zones)},
      zone_menu_{with_zone({view::SystemZone{}}, state_.display.zone)} {
  on_selection_changed();
  QObject::connect(selection_, &Selection::changed, this,
                   &Query::on_selection_changed);
  QObject::connect(layers_, &StationLayers::installed, this,
                   &Query::on_catalog_installed);
  request_zone_menu();
}

Query::~Query() = default;

view::DisplayChoice Query::resolve_default_zone(view::DisplayChoice defaults,
                                                const ZoneSource& zones) {
  const auto* id = std::get_if<view::ZoneId>(&defaults.zone);
  if (id != nullptr and not zones.time_zone(*id)) {
    qWarning(
        "query: the default display zone %s is not a zone here; using "
        "the system's",
        std::string{id->view()}.c_str());
    defaults.zone = view::SystemZone{};
  }
  return defaults;
}

void Query::request_zone_menu() {
  // Never cancelled: if the Query goes first, the context's destruction
  // drops the continuation (§3.4 rules 1-3).
  zones_->zone_menu().then(
      this, [this](QFuture<std::vector<view::DisplayZone>> menu) {
        install_zones(providers::take_finished(menu));
      });
}

void Query::install_zones(std::vector<view::DisplayZone> zones) {
  if (zones.empty()) {
    qWarning("query: the zone list was not built; the system's zone only");
    zones.emplace_back(view::SystemZone{});
  }
  zone_menu_ = with_zone(std::move(zones), state_.display.zone);
  Q_EMIT zonesChanged();
}

void Query::set_station(view::StationChoice station) {
  state_.request.station = std::move(station);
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
                                        std::move(site))) {
    set_station(*std::move(adopted));
  }
}

void Query::announce(view::EditEffect effect, void (Query::*notify)(),
                     const char* what) {
  switch (effect) {
    case view::EditEffect::request_edited:
      Q_EMIT(this->*notify)();
      Q_EMIT requestEdited();
      return;
    case view::EditEffect::display_changed:
      Q_EMIT(this->*notify)();
      Q_EMIT displayChanged();
      return;
    case view::EditEffect::choice_changed:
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
  return RangeOutcome::accepted;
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
  const auto r = row_from_qml_index(row);
  announce(r ? view::choose_units(state_.display, *r)
             : view::EditEffect::no_such_row,
           &Query::unitsChanged, "units");
}

void Query::chooseZone(int row) {
  const auto r = row_from_qml_index(row);
  if (not r or *r >= zone_menu_.size()) {
    warn_no_such_row("zone");
    return;
  }
  const view::DisplayZone& zone = zone_menu_[*r];
  if (const auto* id = std::get_if<view::ZoneId>(&zone);
      id != nullptr and not zones_->time_zone(*id)) {
    // Listed by the platform yet not a zone: the change is refused.
    qWarning("query: %s is not a zone here; nothing changed",
             std::string{id->view()}.c_str());
    return;
  }
  announce(view::set_zone(state_.display, zone), &Query::zonesChanged, "zone");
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

QStringList Query::productNames() const {
  return labels_of(view::product_menu(state_.request.station));
}
QStringList Query::productDetails() const {
  return details_of(view::product_menu(state_.request.station));
}
int Query::productIndex() const {
  return qml_index_of(view::product_menu(state_.request.station).chosen);
}
bool Query::seriesPending() const {
  return view::series_pending(state_.request.station);
}
QStringList Query::datumNames() const {
  return labels_of(view::datum_menu(state_.request.station));
}
QStringList Query::datumDetails() const {
  return details_of(view::datum_menu(state_.request.station));
}
int Query::datumIndex() const {
  return qml_index_of(view::datum_menu(state_.request.station).chosen);
}
bool Query::datumApplies() const {
  return view::datum_applies(state_.request.station);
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

QStringList Query::zoneNames() const {
  const std::string system_id = zones_->system_zone_id();
  QStringList names;
  names.reserve(static_cast<qsizetype>(zone_menu_.size()));
  for (const view::DisplayZone& zone : zone_menu_) {
    names.push_back(QString::fromStdString(view::zone_label(zone, system_id)));
  }
  return names;
}

int Query::zoneIndex() const {
  return qml_index_of(view::zone_row(zone_menu_, state_.display.zone));
}

}  // namespace mov::app
