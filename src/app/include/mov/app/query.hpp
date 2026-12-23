// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <QVariant>
#include <QtCore/QtTypes>
#include <chrono>
#include <optional>
#include <vector>

#include "mov/app/clock.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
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

/// The query (docs/gui-design.md §4.7): what is asked of the selected
/// station and how the answer is shown, as one view::QueryState. The
/// Details bar's Parameter, Datum and Range fields edit what is asked; the
/// units and the display zone are the user's setting (Settings › Units &
/// time, and the quick menu on the chart's units line; decision 115),
/// which this object mirrors. The rules are view's
/// (mov/view/query_state.hpp); this object holds the state, takes QML's
/// edits by row, and says what changed. The menus are computed from the
/// state when read.
///
/// - The selection's change starts the station's choice at its defaults
///   (view::start_choice); the range carries over. Nothing is emitted for
///   it but the menus' NOTIFYs: SelectionFetch hears Selection::changed
///   itself.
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
/// chosen (QML's currentIndex convention). The range's texts are in the
/// display zone; days for the calendar are counted from 1970-01-01 on the
/// display zone's calendar. Registered for QML by ui as the uncreatable
/// type `Query`. GUI thread. Not final: QML's registration derives from it.
class Query : public QObject {
  Q_OBJECT
  /// The range menu: the presets ("Last 3 days"), then Custom.
  Q_PROPERTY(QStringList rangeNames READ rangeNames CONSTANT FINAL)
  Q_PROPERTY(int rangeIndex READ rangeIndex NOTIFY rangeChanged FINAL)
  /// The Range field's text: the preset's name, or a Custom range's
  /// bounds ("Dec 19, 21:12 – Dec 22, 21:12").
  Q_PROPERTY(QString rangeText READ rangeText NOTIFY rangeChanged FINAL)
  /// What screen readers hear after the field's name: the range, its
  /// bounds and the zone ("Last 3 days, Dec 19, 21:12 to Dec 22, 21:12
  /// UTC").
  Q_PROPERTY(
      QString rangeDescription READ rangeDescription NOTIFY rangeChanged FINAL)
  /// Whether the range covers instants at the clock's now (always, at a
  /// real clock); rangeStartMs and rangeEndMs are 0 when it does not.
  Q_PROPERTY(bool rangeFits READ rangeFits NOTIFY rangeChanged FINAL)
  /// The instants the range covers when read, in milliseconds since the
  /// epoch: a preset's move with the clock, and the property is not
  /// re-notified for that.
  Q_PROPERTY(qint64 rangeStartMs READ rangeStartMs NOTIFY rangeChanged FINAL)
  Q_PROPERTY(qint64 rangeEndMs READ rangeEndMs NOTIFY rangeChanged FINAL)
  /// Whether the station's data are fetched over the range: false with
  /// nothing selected and for a project station (its file's span).
  Q_PROPERTY(bool rangeApplies READ rangeApplies NOTIFY menusChanged FINAL)
  /// The first day the calendar offers (a day number), from the provider's
  /// history limit (view::history_table); undefined when every day is.
  Q_PROPERTY(QVariant earliestDay READ earliestDay NOTIFY menusChanged FINAL)
  /// Why the days before earliestDay are off ("NDBC data begin in 1970").
  Q_PROPERTY(QString historyNote READ historyNote NOTIFY menusChanged FINAL)

  /// The product menu: CO-OPS products, USGS series, NDBC columns; empty
  /// with nothing selected, for a project station, for a CO-OPS station
  /// without menus, and for a USGS site until its series are known.
  Q_PROPERTY(
      mov::app::MenuListModel* productMenu READ productMenu CONSTANT FINAL)
  Q_PROPERTY(int productIndex READ productIndex NOTIFY choiceChanged FINAL)
  /// A USGS site whose series are not known yet: the menu is loading.
  Q_PROPERTY(bool seriesPending READ seriesPending NOTIFY menusChanged FINAL)
  /// What the Parameter field says when it has no menu: the series
  /// loading, a project station's series, or why a CO-OPS station has
  /// none; empty when it has a menu or nothing is selected.
  Q_PROPERTY(QString parameterNote READ parameterNote NOTIFY menusChanged FINAL)
  /// The CO-OPS datum menu; empty for any other station.
  Q_PROPERTY(mov::app::MenuListModel* datumMenu READ datumMenu CONSTANT FINAL)
  Q_PROPERTY(int datumIndex READ datumIndex NOTIFY choiceChanged FINAL)
  /// Whether the chosen product takes the datum (CO-OPS water level).
  Q_PROPERTY(bool datumApplies READ datumApplies NOTIFY choiceChanged FINAL)
  /// Why the Datum field is off while the product takes none ("Wind takes
  /// no datum"); empty while it takes one.
  Q_PROPERTY(QString datumNote READ datumNote NOTIFY choiceChanged FINAL)

  /// The units menu (Metric, English) and the setting's row.
  Q_PROPERTY(QStringList unitNames READ unitNames CONSTANT FINAL)
  Q_PROPERTY(int unitIndex READ unitIndex NOTIFY unitsChanged FINAL)
  /// The display zone's label: "UTC", "System (America/Chicago)".
  Q_PROPERTY(QString zoneName READ zoneName NOTIFY zonesChanged FINAL)
  /// The display zone's abbreviation now: "UTC", "CST"; the units line
  /// shows it, as it has room for no more.
  Q_PROPERTY(
      QString zoneAbbreviation READ zoneAbbreviation NOTIFY zonesChanged FINAL)
  /// "Times in CST (America/Chicago)": the Range popover's zone line.
  Q_PROPERTY(QString zoneNote READ zoneNote NOTIFY zonesChanged FINAL)
  /// The quick menu's zones: the system's, UTC, and the setting's when it
  /// is neither; Settings lists every zone.
  Q_PROPERTY(
      QStringList quickZoneNames READ quickZoneNames NOTIFY zonesChanged FINAL)
  Q_PROPERTY(int quickZoneIndex READ quickZoneIndex NOTIFY zonesChanged FINAL)

 public:
  /// What setCustomRange did. Capitalized, as QML reads enum keys.
  enum class RangeOutcome : quint8 {
    Accepted,         ///< the range is the Custom range
    OutOfBounds,      ///< a bound is beyond the times a range can hold
    EmptyOrInverted,  ///< the start is not before the end
  };
  Q_ENUM(RangeOutcome)

  /// `selection`, `layers`, `clock`, `zones` and `settings` must outlive
  /// the object. The units and the zone are `settings`' (a zone `zones`
  /// does not know is logged and shown as the system's).
  Query(const Selection& selection, const StationLayers& layers,
        const Clock& clock, const ZoneSource& zones, SettingsStore& settings,
        QObject* parent = nullptr);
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
  /// Chooses a row of productMenu or datumMenu (its `row` role).
  Q_INVOKABLE void chooseProduct(int row);
  Q_INVOKABLE void chooseDatum(int row);
  /// Sets the units setting to a row of unitNames.
  Q_INVOKABLE void chooseUnits(int row);
  /// Sets the zone setting to a row of quickZoneNames.
  Q_INVOKABLE void chooseQuickZone(int row);

  /// Each preset's span at the clock's now, in rangeNames' order (Custom
  /// has none): "Dec 21, 21:12 – now".
  Q_INVOKABLE [[nodiscard]] QStringList presetSpans() const;
  /// The instant typed in a date field (view::parse_civil_time), in the
  /// display zone, in milliseconds since the epoch; undefined when the
  /// text is no time.
  Q_INVOKABLE [[nodiscard]] QVariant parseInstant(const QString& text) const;
  /// An instant as a date field shows it, in the display zone: "Dec 19,
  /// 2026 21:12".
  Q_INVOKABLE [[nodiscard]] QString formatInstant(qint64 ms) const;
  /// The day of `ms` in the display zone (days since 1970-01-01).
  Q_INVOKABLE [[nodiscard]] int dayOfInstant(qint64 ms) const;
  /// The instant on day `day` at the time of day `like` has, in the
  /// display zone.
  Q_INVOKABLE [[nodiscard]] qint64 instantOnDay(int day, qint64 like) const;
  /// Today, in the display zone.
  Q_INVOKABLE [[nodiscard]] int today() const;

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
  [[nodiscard]] QString rangeText() const;
  [[nodiscard]] QString rangeDescription() const;
  [[nodiscard]] bool rangeFits() const;
  [[nodiscard]] qint64 rangeStartMs() const;
  [[nodiscard]] qint64 rangeEndMs() const;
  [[nodiscard]] bool rangeApplies() const;
  [[nodiscard]] QVariant earliestDay() const;
  [[nodiscard]] QString historyNote() const;
  [[nodiscard]] MenuListModel* productMenu() noexcept { return &products_; }
  [[nodiscard]] int productIndex() const;
  [[nodiscard]] bool seriesPending() const;
  [[nodiscard]] QString parameterNote() const;
  [[nodiscard]] MenuListModel* datumMenu() noexcept { return &datums_; }
  [[nodiscard]] int datumIndex() const;
  [[nodiscard]] bool datumApplies() const;
  [[nodiscard]] QString datumNote() const;
  [[nodiscard]] static QStringList unitNames();
  [[nodiscard]] int unitIndex() const;
  [[nodiscard]] QString zoneName() const;
  [[nodiscard]] QString zoneAbbreviation() const;
  [[nodiscard]] QString zoneNote() const;
  [[nodiscard]] QStringList quickZoneNames() const;
  [[nodiscard]] int quickZoneIndex() const;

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
  /// The settings' display choice, with a zone `zones_` does not know
  /// replaced by the system's.
  [[nodiscard]] view::DisplayChoice display_of_settings() const;
  void on_settings_changed();

  /// Replaces the station's choice (not a user edit) and notifies the
  /// menus.
  void set_station(view::StationChoice station);
  void on_selection_changed();
  void on_catalog_installed(core::DataSource source);
  /// Gives the menu models the state's menus.
  void refresh_menus();

  /// Emits what `effect` says; `notify` is the edited property's NOTIFY.
  void announce(view::EditEffect effect, void (Query::*notify)(),
                const char* what);

  /// The range's instants at the clock's now.
  [[nodiscard]] std::optional<core::TimeRange> covered() const;
  /// The day of the clock's now, in UTC.
  [[nodiscard]] std::chrono::sys_days utc_today() const;
  /// The quick menu's zones.
  [[nodiscard]] std::vector<view::DisplayZone> quick_zones() const;

  const Selection* selection_;
  const StationLayers* layers_;
  const Clock* clock_;
  const ZoneSource* zones_;
  SettingsStore* settings_;
  view::QueryState state_;
  MenuListModel products_;
  MenuListModel datums_;
};

}  // namespace mov::app
