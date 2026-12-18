// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QStringList>
#include <QTimeZone>
#include <QtCore/QtTypes>
#include <optional>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/zone_source.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// The Query tab (docs/gui-design.md §4.7): what is asked of the selected
/// station and how the answer is shown, as one view::QueryState. The
/// rules are view's (mov/view/query_state.hpp); this object holds the
/// state, takes QML's edits by row, and says what changed. The menus are
/// computed from the state when read.
///
/// - The selection's change starts the station's choice at its defaults
///   (view::start_choice); the range and the display choice carry over.
///   Nothing is emitted for it but the menus' NOTIFYs: SelectionFetch
///   hears Selection::changed itself.
/// - requestEdited(): the user edited the range, product, datum or USGS
///   series, or a newly installed CO-OPS catalog changed the selected
///   station's choice. SelectionFetch then compares requests
///   (view::edited_request) to decide whether to fetch.
/// - displayChanged(): the units, the display zone or the NDBC column
///   changed. Details shows what it holds again; nothing is fetched.
/// - A datum chosen while the product takes none emits only choiceChanged.
/// - adopt() installs a USGS site's series menu and emits neither signal
///   (only the menus' NOTIFYs), so no edge leads back to SelectionFetch
///   (§4.1 ★).
///
/// QML picks rows by index, validated here; an index that is no row is
/// logged and changes nothing. An index property is -1 when no row is
/// chosen (QML's currentIndex convention). The units and the zone start at
/// the user's defaults (`defaults/units`, `defaults/displayZone`; decision
/// 73) and stay with the session; the defaults are edited in Settings.
/// The zone menu comes from the ZoneSource once; until it arrives it holds
/// the system zone and the current one. Registered for QML by ui as the
/// uncreatable type `Query`. GUI thread. Not final: QML's registration
/// derives from it.
class Query : public QObject {
  Q_OBJECT
  /// The range menu: the presets, then Custom.
  Q_PROPERTY(QStringList rangeNames READ rangeNames CONSTANT FINAL)
  Q_PROPERTY(int rangeIndex READ rangeIndex NOTIFY rangeChanged FINAL)
  /// Whether the range covers instants at the clock's now (always, at a
  /// real clock); rangeStartMs and rangeEndMs are 0 when it does not.
  Q_PROPERTY(bool rangeFits READ rangeFits NOTIFY rangeChanged FINAL)
  /// The instants the range covers when read, in milliseconds since the
  /// epoch: a preset's move with the clock, and the property is not
  /// re-notified for that.
  Q_PROPERTY(qint64 rangeStartMs READ rangeStartMs NOTIFY rangeChanged FINAL)
  Q_PROPERTY(qint64 rangeEndMs READ rangeEndMs NOTIFY rangeChanged FINAL)
  /// The product menu: CO-OPS products, USGS series, NDBC columns; empty
  /// with nothing selected, for a project station, for a CO-OPS station
  /// without menus, and for a USGS site until its series are known.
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
  /// What setCustomRange did.
  enum class RangeOutcome : quint8 {
    accepted,           ///< the range is the Custom range
    out_of_bounds,      ///< a bound is beyond the times a range can hold
    empty_or_inverted,  ///< the start is not before the end
  };
  Q_ENUM(RangeOutcome)

  /// `selection`, `layers`, `clock` and `zones` must outlive the object.
  /// `defaults` seeds the units and the zone: a zone `zones` does not know
  /// is logged and replaced by the system's.
  Query(const Selection& selection, const StationLayers& layers,
        const Clock& clock, const ZoneSource& zones,
        const view::DisplayChoice& defaults, QObject* parent = nullptr);
  Query(const Query&) = delete;
  Query& operator=(const Query&) = delete;
  Query(Query&&) = delete;
  Query& operator=(Query&&) = delete;
  ~Query() override;

  /// Chooses a row of rangeNames; Custom fixes the range the current one
  /// covers now.
  Q_INVOKABLE void chooseRange(int row);
  /// Sets the Custom range; nothing changes unless accepted.
  Q_INVOKABLE mov::app::Query::RangeOutcome setCustomRange(qint64 startMs,
                                                           qint64 endMs);
  Q_INVOKABLE void chooseProduct(int row);
  Q_INVOKABLE void chooseDatum(int row);
  Q_INVOKABLE void chooseUnits(int row);
  Q_INVOKABLE void chooseZone(int row);

  /// The state: SelectionFetch makes view::edited_request(state().request,
  /// now); Details reads the display choice and the NDBC column.
  [[nodiscard]] const view::QueryState& state() const noexcept {
    return state_;
  }
  [[nodiscard]] core::UnitSystem unit_system() const noexcept {
    return state_.display.units;
  }
  /// The display zone, for display only (§4.2): the system zone is
  /// QTimeZone::LocalTime, so it follows the system during the session.
  [[nodiscard]] QTimeZone display_zone() const;

  /// Installs USGS site `station`'s series (the selection's fetch has
  /// them: SeriesFirst). Ignored unless `station` is the selected site.
  /// Emits neither requestEdited nor displayChanged.
  void adopt(const core::StationId<core::provider::Usgs>& station,
             core::usgs::SiteSeries site);

  [[nodiscard]] static QStringList rangeNames();
  [[nodiscard]] int rangeIndex() const;
  [[nodiscard]] bool rangeFits() const;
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
  /// `defaults` with a zone `zones` does not know replaced by the
  /// system's.
  [[nodiscard]] static view::DisplayChoice resolve_default_zone(
      view::DisplayChoice defaults, const ZoneSource& zones);
  /// Asks the ZoneSource for the zone menu; install_zones takes it.
  void request_zone_menu();
  void install_zones(std::vector<view::DisplayZone> zones);

  /// Replaces the station's choice (not a user edit) and notifies the
  /// menus.
  void set_station(view::StationChoice station);
  void on_selection_changed();
  void on_catalog_installed(core::DataSource source);

  /// Emits what `effect` says; `notify` is the edited property's NOTIFY.
  void announce(view::EditEffect effect, void (Query::*notify)(),
                const char* what);

  /// The range's instants at the clock's now.
  [[nodiscard]] std::optional<core::TimeRange> covered() const;

  const Selection* selection_;
  const StationLayers* layers_;
  const Clock* clock_;
  const ZoneSource* zones_;
  view::QueryState state_;
  /// The zone menu's rows: the system zone (and the current zone) until
  /// the ZoneSource's menu arrives.
  std::vector<view::DisplayZone> zone_menu_;
};

}  // namespace mov::app
