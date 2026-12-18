// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <QTimeZone>
#include <QtCore/QtTypes>
#include <optional>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// The Query tab (docs/gui-design.md §4.7): what is asked of the selected
/// station and how the answer is shown, as one view::QueryState. The
/// rules are view's (mov/view/query_state.hpp); this object holds the
/// state, takes QML's edits by row, and says what changed.
///
/// - The selection's change starts the station's choice at its defaults
///   (view::start_query); the range and the display choice carry over.
///   Nothing is emitted for it but the menus' NOTIFYs: SelectionFetch
///   hears Selection::changed itself.
/// - requestEdited(): the user edited the range, product, datum or USGS
///   series, or a new CO-OPS catalog changed what the selected station
///   offers. SelectionFetch compares requests to decide whether to fetch.
/// - displayChanged(): the units, the display zone or the NDBC column
///   changed. Details shows what it holds again; nothing is fetched.
/// - adopt() installs a USGS site's series menu and emits neither of the
///   two (only the menus' NOTIFYs), so no edge leads back to SelectionFetch
///   (§4.1 ★).
///
/// QML picks rows by index, validated here; an index that is no row is
/// logged and changes nothing. An index property is -1 when no row is
/// chosen (QML's currentIndex convention). The units and the zone start at
/// the user's defaults (`defaults/units`, `defaults/displayZone`; decision
/// 73) and stay with the session; the defaults are edited in Settings.
/// The zone menu is built once on the global pool from the platform's
/// zone ids; until it arrives it holds the system zone and the current
/// one. Registered for QML by ui as the uncreatable type `Query`. GUI
/// thread. Not final: QML's registration derives from it.
class Query : public QObject {
  Q_OBJECT
  /// The range menu: the presets, then Custom.
  Q_PROPERTY(QStringList rangeNames READ rangeNames CONSTANT FINAL)
  Q_PROPERTY(int rangeIndex READ rangeIndex NOTIFY rangeChanged FINAL)
  /// The instants the range covers when read, in milliseconds since the
  /// epoch: a preset's moves with the clock, and the property is not
  /// re-notified for that. 0 for a range that does not fit (never at a
  /// real clock).
  Q_PROPERTY(qint64 rangeStartMs READ rangeStartMs NOTIFY rangeChanged FINAL)
  Q_PROPERTY(qint64 rangeEndMs READ rangeEndMs NOTIFY rangeChanged FINAL)
  /// The product menu: CO-OPS products, USGS series, NDBC columns; empty
  /// with nothing selected, for a project station, for a CO-OPS station
  /// no catalog lists, and for a USGS site until its series are known.
  Q_PROPERTY(
      QStringList productNames READ productNames NOTIFY menusChanged FINAL)
  Q_PROPERTY(
      QStringList productDetails READ productDetails NOTIFY menusChanged FINAL)
  Q_PROPERTY(int productIndex READ productIndex NOTIFY choiceChanged FINAL)
  /// A USGS site whose series are not known yet: the menu is loading.
  Q_PROPERTY(bool seriesPending READ seriesPending NOTIFY menusChanged FINAL)
  /// The CO-OPS datum menu; empty for any other station.
  Q_PROPERTY(QStringList datumNames READ datumNames NOTIFY menusChanged FINAL)
  Q_PROPERTY(
      QStringList datumDetails READ datumDetails NOTIFY menusChanged FINAL)
  Q_PROPERTY(int datumIndex READ datumIndex NOTIFY choiceChanged FINAL)
  /// Whether the chosen product takes the datum (CO-OPS water level).
  Q_PROPERTY(bool datumApplies READ datumApplies NOTIFY choiceChanged FINAL)
  Q_PROPERTY(QStringList unitNames READ unitNames CONSTANT FINAL)
  Q_PROPERTY(int unitIndex READ unitIndex NOTIFY unitsChanged FINAL)
  Q_PROPERTY(QStringList zoneNames READ zoneNames NOTIFY zonesChanged FINAL)
  Q_PROPERTY(int zoneIndex READ zoneIndex NOTIFY zonesChanged FINAL)

 public:
  /// `selection`, `layers` and `clock` must outlive the object.
  /// `defaults` seeds the units and the zone: a zone the platform does not
  /// know is logged and replaced by the system's.
  Query(const Selection& selection, const StationLayers& layers,
        const Clock& clock, const view::DisplayChoice& defaults,
        QObject* parent = nullptr);
  Query(const Query&) = delete;
  Query& operator=(const Query&) = delete;
  Query(Query&&) = delete;
  Query& operator=(Query&&) = delete;
  ~Query() override;

  /// Chooses a row of rangeNames; Custom fixes the range the current one
  /// covers now.
  Q_INVOKABLE void chooseRange(int row);
  /// Sets the Custom range; false (and nothing changes) when the start is
  /// not before the end or a bound is out of range.
  Q_INVOKABLE bool setCustomRange(qint64 startMs, qint64 endMs);
  Q_INVOKABLE void chooseProduct(int row);
  Q_INVOKABLE void chooseDatum(int row);
  Q_INVOKABLE void chooseUnits(int row);
  Q_INVOKABLE void chooseZone(int row);

  /// The state, for SelectionFetch (view::edited_request) and Details.
  [[nodiscard]] const view::QueryState& state() const noexcept {
    return state_;
  }
  [[nodiscard]] core::UnitSystem unit_system() const noexcept {
    return state_.display.units;
  }
  /// The display zone, for display only (§4.2).
  [[nodiscard]] const QTimeZone& display_zone() const noexcept { return zone_; }
  /// Whether the zone menu built on the pool has arrived.
  [[nodiscard]] bool zones_built() const noexcept { return zones_built_; }

  /// Installs USGS site `station`'s series (from the selection's fetch,
  /// seriesKnown) and the series the fetch chose (nullopt: nothing to ask).
  /// Ignored unless `station` is the selected site. Emits neither
  /// requestEdited nor displayChanged.
  void adopt(const core::StationId<core::provider::Usgs>& station,
             core::usgs::SiteSeries site,
             const std::optional<core::usgs::ByParameter>& chosen);

  [[nodiscard]] static QStringList rangeNames();
  [[nodiscard]] int rangeIndex() const;
  [[nodiscard]] qint64 rangeStartMs() const;
  [[nodiscard]] qint64 rangeEndMs() const;
  [[nodiscard]] QStringList productNames() const;
  [[nodiscard]] QStringList productDetails() const;
  [[nodiscard]] int productIndex() const;
  [[nodiscard]] bool seriesPending() const;
  [[nodiscard]] QStringList datumNames() const;
  [[nodiscard]] QStringList datumDetails() const;
  [[nodiscard]] int datumIndex() const;
  [[nodiscard]] bool datumApplies() const;
  [[nodiscard]] static QStringList unitNames();
  [[nodiscard]] int unitIndex() const;
  [[nodiscard]] QStringList zoneNames() const;
  [[nodiscard]] int zoneIndex() const;

 Q_SIGNALS:
  /// The request may differ: SelectionFetch fetches when it does.
  void requestEdited();
  /// The units, zone or NDBC column changed: show again, fetch nothing.
  void displayChanged();
  // QML's NOTIFYs.
  void rangeChanged();
  void menusChanged();
  void choiceChanged();
  void unitsChanged();
  void zonesChanged();

 private:
  /// The selected station's choice at its defaults, and its menus.
  void start_station();
  void on_selection_changed();
  void on_catalog_installed(core::DataSource source);
  /// Emits what `effect` says; `notify` is the property's NOTIFY.
  void apply(view::EditEffect effect, void (Query::*notify)(),
             const char* what);
  /// The zone menu's arrival from the pool.
  void install_zones(std::vector<view::DisplayZone> zones);

  const Selection* selection_;
  const StationLayers* layers_;
  const Clock* clock_;
  view::QueryState state_;
  view::MenuLabels products_;
  view::MenuLabels datums_;
  QTimeZone zone_;
  QByteArray system_zone_id_;
  std::vector<view::DisplayZone> zones_;
  bool zones_built_ = false;
};

}  // namespace mov::app
