// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/query.hpp"

#include <QByteArray>
#include <QFuture>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QTimeZone>
#include <QtCore/QtLogging>
#include <QtCore/QtTypes>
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
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/providers/guarded.hpp"
#include "mov/providers/take_finished.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/range_preset.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QString text_of(std::string_view s) {
  return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

[[nodiscard]] QStringList list_of(const std::vector<std::string>& strings) {
  QStringList out;
  out.reserve(static_cast<qsizetype>(strings.size()));
  for (const std::string& s : strings) {
    out.push_back(text_of(s));
  }
  return out;
}

/// A chosen row as QML's index: -1 for none.
[[nodiscard]] int index_of(const std::optional<std::size_t>& row) {
  return row ? static_cast<int>(*row) : -1;
}

/// A QML index as a row; nullopt for a negative one.
[[nodiscard]] std::optional<std::size_t> row_of(int index) {
  if (index < 0) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(index);
}

/// The platform's zone of `zone`; nullopt for an id it does not know.
[[nodiscard]] std::optional<QTimeZone> time_zone_of(
    const view::DisplayZone& zone) {
  const auto* id = std::get_if<view::ZoneId>(&zone);
  if (id == nullptr) {
    return QTimeZone::systemTimeZone();
  }
  QTimeZone named{
      QByteArray{id->view().data(), static_cast<qsizetype>(id->view().size())}};
  if (not named.isValid()) {
    return std::nullopt;
  }
  return named;
}

/// The zone menu from the platform's ids: CPU and file work, on a worker.
[[nodiscard]] std::vector<view::DisplayZone> build_zone_menu() {
  const QList<QByteArray> ids = QTimeZone::availableTimeZoneIds();
  std::vector<std::string> available;
  available.reserve(static_cast<std::size_t>(ids.size()));
  for (const QByteArray& id : ids) {
    available.push_back(id.toStdString());
  }
  return view::zone_menu(available);
}

/// `menu` (the system zone first) with `zone` in it: inserted after the
/// system zone when missing (a zone the platform knows by an id it does
/// not list).
[[nodiscard]] std::vector<view::DisplayZone> with_zone(
    std::vector<view::DisplayZone> menu, const view::DisplayZone& zone) {
  if (not view::zone_row(menu, zone)) {
    menu.insert(std::next(menu.begin()), zone);
  }
  return menu;
}

}  // namespace

Query::Query(const Selection& selection, const StationLayers& layers,
             const Clock& clock, const view::DisplayChoice& defaults,
             QObject* parent)
    : QObject{parent},
      selection_{&selection},
      layers_{&layers},
      clock_{&clock},
      state_{.display = defaults},
      system_zone_id_{QTimeZone::systemTimeZoneId()} {
  if (auto zone = time_zone_of(state_.display.zone)) {
    zone_ = *std::move(zone);
  } else {
    qWarning(
        "query: the default display zone %s is not a zone here; using "
        "the system's",
        view::zone_label(state_.display.zone, {}).c_str());
    state_.display.zone = view::SystemZone{};
    zone_ = QTimeZone::systemTimeZone();
  }
  zones_ = with_zone({view::SystemZone{}}, state_.display.zone);
  start_station();

  QObject::connect(selection_, &Selection::changed, this,
                   &Query::on_selection_changed);
  QObject::connect(layers_, &StationLayers::installed, this,
                   &Query::on_catalog_installed);
  // A pool task, never cancelled: if the Query goes first, the context's
  // destruction drops the continuation (§3.4 rules 1-3).
  providers::run_guarded(
      *QThreadPool::globalInstance(), [] { return build_zone_menu(); },
      // No allocation here: the task may have run out of memory. An empty
      // list is the system zone alone (install_zones).
      [](fetch::Thrown /*thrown*/) noexcept {
        return std::vector<view::DisplayZone>{};
      })
      .then(this, [this](QFuture<std::vector<view::DisplayZone>> built) {
        install_zones(providers::take_finished(built));
      });
}

Query::~Query() = default;

void Query::start_station() {
  const io::CoopsCatalog* coops = nullptr;
  if (const auto& layer = layers_->layer<core::provider::Coops>()) {
    coops = layer->catalog.get();
  }
  state_.station = view::start_query(selection_->current(), coops);
  products_ = view::product_menu(state_.station);
  datums_ = view::datum_menu(state_.station);
}

void Query::on_selection_changed() {
  start_station();
  Q_EMIT menusChanged();
  Q_EMIT choiceChanged();
}

void Query::on_catalog_installed(core::DataSource source) {
  if (source != core::DataSource::noaa_coops) {
    return;
  }
  const auto& layer = layers_->layer<core::provider::Coops>();
  view::StationQuery relisted = view::relist(state_.station, *layer->catalog);
  if (relisted == state_.station) {
    return;
  }
  state_.station = std::move(relisted);
  products_ = view::product_menu(state_.station);
  datums_ = view::datum_menu(state_.station);
  Q_EMIT menusChanged();
  Q_EMIT choiceChanged();
  Q_EMIT requestEdited();
}

void Query::adopt(const core::StationId<core::provider::Usgs>& station,
                  core::usgs::SiteSeries site,
                  const std::optional<core::usgs::ByParameter>& chosen) {
  auto adopted =
      view::adopt_series(state_.station, station, std::move(site), chosen);
  if (not adopted) {
    return;  // the series of a site no longer selected
  }
  state_.station = *std::move(adopted);
  products_ = view::product_menu(state_.station);
  Q_EMIT menusChanged();
  Q_EMIT choiceChanged();
}

void Query::apply(view::EditEffect effect, void (Query::*notify)(),
                  const char* what) {
  switch (effect) {
    case view::EditEffect::request_edited:
      products_ = view::product_menu(state_.station);
      datums_ = view::datum_menu(state_.station);
      Q_EMIT(this->*notify)();
      Q_EMIT requestEdited();
      return;
    case view::EditEffect::display_changed:
      products_ = view::product_menu(state_.station);
      Q_EMIT(this->*notify)();
      Q_EMIT displayChanged();
      return;
    case view::EditEffect::no_such_row:
      qWarning("query: no such %s row; nothing changed", what);
      return;
    case view::EditEffect::unchanged:
      break;
  }
}

void Query::chooseRange(int row) {
  const auto r = row_of(row);
  apply(r ? view::choose_range_row(state_, *r, clock_->now())
          : view::EditEffect::no_such_row,
        &Query::rangeChanged, "range");
}

bool Query::setCustomRange(qint64 startMs, qint64 endMs) {
  const auto range = view::custom_range(startMs, endMs);
  if (not range) {
    qWarning("query: %lld to %lld is not a range; nothing changed",
             static_cast<long long>(startMs), static_cast<long long>(endMs));
    return false;
  }
  apply(view::set_range(state_, *range), &Query::rangeChanged, "range");
  return true;
}

void Query::chooseProduct(int row) {
  const auto r = row_of(row);
  apply(r ? view::choose_product(state_, *r) : view::EditEffect::no_such_row,
        &Query::choiceChanged, "product");
}

void Query::chooseDatum(int row) {
  const auto r = row_of(row);
  apply(r ? view::choose_datum(state_, *r) : view::EditEffect::no_such_row,
        &Query::choiceChanged, "datum");
}

void Query::chooseUnits(int row) {
  const auto r = row_of(row);
  apply(r and *r < view::unit_system_menu.size()
            ? view::set_units(state_, view::unit_system_menu[*r].system)
            : view::EditEffect::no_such_row,
        &Query::unitsChanged, "units");
}

void Query::chooseZone(int row) {
  const auto r = row_of(row);
  if (not r or *r >= zones_.size()) {
    apply(view::EditEffect::no_such_row, &Query::zonesChanged, "zone");
    return;
  }
  const view::DisplayZone& zone = zones_[*r];
  auto time_zone = time_zone_of(zone);
  if (not time_zone) {
    // Listed by the platform yet not a zone: the change is refused.
    qWarning("query: %s is not a zone here; nothing changed",
             view::zone_label(zone, {}).c_str());
    return;
  }
  const view::EditEffect effect = view::set_zone(state_, zone);
  if (effect == view::EditEffect::display_changed) {
    zone_ = *std::move(time_zone);
  }
  apply(effect, &Query::zonesChanged, "zone");
}

void Query::install_zones(std::vector<view::DisplayZone> zones) {
  if (zones.empty()) {
    qWarning("query: the zone list was not built; the system's zone only");
    zones.emplace_back(view::SystemZone{});
  }
  zones_ = with_zone(std::move(zones), state_.display.zone);
  zones_built_ = true;
  Q_EMIT zonesChanged();
}

QStringList Query::rangeNames() const {
  QStringList names;
  for (const view::RangePresetInfo& preset : view::range_preset_table) {
    names.push_back(text_of(preset.label));
  }
  names.push_back(text_of(view::custom_range_label));
  return names;
}

int Query::rangeIndex() const {
  return static_cast<int>(view::range_row(state_.range));
}

qint64 Query::rangeStartMs() const {
  return core::range_at(state_.range, clock_->now())
      .transform([](const core::TimeRange& r) {
        return static_cast<qint64>(r.begin().time_since_epoch().count());
      })
      .value_or(0);
}

qint64 Query::rangeEndMs() const {
  return core::range_at(state_.range, clock_->now())
      .transform([](const core::TimeRange& r) {
        return static_cast<qint64>(r.end().time_since_epoch().count());
      })
      .value_or(0);
}

QStringList Query::productNames() const { return list_of(products_.labels); }
QStringList Query::productDetails() const { return list_of(products_.details); }
int Query::productIndex() const { return index_of(products_.chosen); }
bool Query::seriesPending() const {
  return view::series_pending(state_.station);
}
QStringList Query::datumNames() const { return list_of(datums_.labels); }
QStringList Query::datumDetails() const { return list_of(datums_.details); }
int Query::datumIndex() const { return index_of(datums_.chosen); }
bool Query::datumApplies() const { return view::datum_applies(state_.station); }

QStringList Query::unitNames() const {
  QStringList names;
  for (const view::UnitSystemRow& row : view::unit_system_menu) {
    names.push_back(text_of(row.label));
  }
  return names;
}

int Query::unitIndex() const {
  return static_cast<int>(std::to_underlying(state_.display.units));
}

QStringList Query::zoneNames() const {
  const std::string system_id = system_zone_id_.toStdString();
  QStringList names;
  names.reserve(static_cast<qsizetype>(zones_.size()));
  for (const view::DisplayZone& zone : zones_) {
    names.push_back(QString::fromStdString(view::zone_label(zone, system_id)));
  }
  return names;
}

int Query::zoneIndex() const {
  return index_of(view::zone_row(zones_, state_.display.zone));
}

}  // namespace mov::app
