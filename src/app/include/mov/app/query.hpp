// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QtCore/QtTypes>
#include <chrono>
#include <optional>

#include "mov/app/clock.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/menu_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// The query (docs/gui-design.md §4.7): what is asked of the selected
/// station, as one view::RequestState, which the Details bar's Parameter,
/// Datum and Range fields edit. How the answer is shown is DisplaySetting's
/// (the units and zone). The rules are view's (mov/view/query_state.hpp);
/// this object holds the state, takes QML's edits by row, and says what
/// changed. The Parameter and Datum menus are list models that every
/// change of the state refreshes.
///
/// - The selection's change starts the station's choice at its defaults
///   (view::start_choice); the range carries over. SelectionFetch hears
///   Selection::changed itself; here only the menus' NOTIFYs and
///   stationChanged() (the bar's popups close) are emitted.
/// - requestEdited(): the user edited the range, product, datum or USGS
///   series, or a newly installed CO-OPS catalog changed the selected
///   station's choice. SelectionFetch then compares requests
///   (view::edited_request) to decide whether to fetch.
/// - fetchAsked(): the user pressed "Fetch range". SelectionFetch fetches
///   again when the request it sent has no data to show.
/// - displayChanged(): the NDBC column changed. Details shows what it holds
///   again; nothing is fetched.
/// - A datum chosen while the product takes none emits only choiceChanged.
/// - adopt() installs a USGS site's series menu and emits none of these
///   (only the menus' NOTIFYs), so no edge leads back to SelectionFetch
///   (§4.1 ★).
///
/// QML picks rows by index, validated here; an index that is no row is
/// logged and changes nothing. The range's texts are in the display zone;
/// days for the calendar are counted from 1970-01-01 on the display zone's
/// calendar, so the days before are negative, and an instant or a day there
/// is none of is undefined. Registered for QML by ui as the uncreatable type
/// `Query`. GUI thread. Not final: QML's registration derives from it.
class Query : public QObject {
  Q_OBJECT
  /// The range menu: the presets ("Last 3 days"), then Custom.
  Q_PROPERTY(QStringList rangeNames READ rangeNames CONSTANT FINAL)
  /// The range's row; Custom's is the last.
  Q_PROPERTY(int rangeIndex READ rangeIndex NOTIFY rangeChanged FINAL)
  /// The Range field's text: the preset's name, or the days a Custom
  /// range touches ("Nov 28 – Dec 4", "Dec 19 – 25" within one month,
  /// "Dec 19"; one that ends at midnight ends the day before). Unless both
  /// are in the current year, the last has its year, and the first too when
  /// they differ ("Aug 25 – 31, 2005", "Dec 19, 2025 – Jan 25, 2026").
  /// rangeDescription has the times.
  Q_PROPERTY(QString rangeText READ rangeText NOTIFY rangeChanged FINAL)
  /// The range in full, for the field's tooltip and screen readers: a
  /// preset's name and that it ends now, or a Custom range's bounds with
  /// their times, years and zone.
  Q_PROPERTY(
      QString rangeDescription READ rangeDescription NOTIFY rangeChanged FINAL)
  /// The instants the range covers when read, in milliseconds since the
  /// epoch (undefined when it covers none at the clock's now, which a real
  /// clock never reaches). A preset's move with the clock, and the
  /// properties are not re-notified for that: read them when needed.
  Q_PROPERTY(QVariant rangeStartMs READ rangeStartMs NOTIFY rangeChanged FINAL)
  Q_PROPERTY(QVariant rangeEndMs READ rangeEndMs NOTIFY rangeChanged FINAL)
  /// Whether the station's data are fetched over the range: false with
  /// nothing selected and for a project station (its file's span).
  Q_PROPERTY(bool rangeApplies READ rangeApplies NOTIFY menusChanged FINAL)
  /// Why the Range field is off for a project station; empty while it is
  /// not.
  Q_PROPERTY(QString rangeNote READ rangeNote NOTIFY menusChanged FINAL)
  /// Why some days of the range, one carried over from another station or
  /// parameter, have no data here: the provider's history limit ("NDBC data
  /// begin in 1970"), or "No data after today" when the parameter has no
  /// predictions, or their reach. Empty when the range is within both.
  Q_PROPERTY(QString rangeLimitNote READ rangeLimitNote NOTIFY
                 rangeLimitNoteChanged FINAL)
  /// Why the days before earliestDay() are off ("NDBC data begin in 1970").
  Q_PROPERTY(QString historyNote READ historyNote NOTIFY menusChanged FINAL)
  /// Why the days after latestDay() are off ("After today", "Predictions
  /// reach 2 years ahead").
  Q_PROPERTY(
      QString futureNote READ futureNote NOTIFY rangeLimitNoteChanged FINAL)

  /// The product menu: CO-OPS products, USGS series, NDBC columns; empty
  /// with nothing selected, for a project station, for a CO-OPS station
  /// without menus, and for a USGS site until its series are known.
  Q_PROPERTY(
      mov::app::MenuListModel* productMenu READ productMenu CONSTANT FINAL)
  /// A USGS site whose series are not known yet: the menu is loading.
  Q_PROPERTY(bool seriesPending READ seriesPending NOTIFY menusChanged FINAL)
  /// What the Parameter field says when it has no menu: the series
  /// loading, a project station's series, or why a CO-OPS station has
  /// none; empty when it has a menu or nothing is selected.
  Q_PROPERTY(QString parameterNote READ parameterNote NOTIFY menusChanged FINAL)
  /// The CO-OPS datum menu; empty for any other station.
  Q_PROPERTY(mov::app::MenuListModel* datumMenu READ datumMenu CONSTANT FINAL)
  /// Whether the chosen product takes the datum (CO-OPS water level).
  Q_PROPERTY(bool datumApplies READ datumApplies NOTIFY choiceChanged FINAL)
  /// Why the Datum field is off while the product takes none ("Wind takes
  /// no datum"); empty while it takes one.
  Q_PROPERTY(QString datumNote READ datumNote NOTIFY choiceChanged FINAL)

 public:
  /// What setCustomRange did. Capitalized, as QML reads enum keys.
  enum class RangeOutcome : quint8 {
    Accepted,          ///< the range is the Custom range
    OutOfBounds,       ///< a bound is beyond the times a range can hold
    EmptyOrInverted,   ///< the start is not before the end
    BeforeHistory,     ///< the start is before the provider's data
    AfterToday,        ///< the end is after today, with no predictions
    AfterPredictions,  ///< the end is too far ahead for predictions
  };
  Q_ENUM(RangeOutcome)

  /// Each reference must outlive the object. `display` gives the zone of
  /// the range's texts and days.
  Query(const Selection& selection, const StationLayers& layers,
        const Clock& clock, const DisplaySetting& display,
        QObject* parent = nullptr);
  Query(const Query&) = delete;
  Query& operator=(const Query&) = delete;
  Query(Query&&) = delete;
  Query& operator=(Query&&) = delete;
  ~Query() override;

  /// Chooses a preset, by its row of rangeNames. Custom's row is no edit:
  /// setCustomRange makes one.
  Q_INVOKABLE void chooseRange(int row);
  /// "Fetch range": sets the Custom range and asks for its data
  /// (fetchAsked), even when it is the range already. Nothing changes
  /// unless accepted.
  Q_INVOKABLE mov::app::Query::RangeOutcome setCustomRange(qint64 startMs,
                                                           qint64 endMs);
  /// Chooses a row of productMenu or datumMenu (its `row` role).
  Q_INVOKABLE void chooseProduct(int row);
  Q_INVOKABLE void chooseDatum(int row);
  /// Each preset's span at the clock's now, in rangeNames' order (Custom
  /// has none): "Dec 21, 21:12 – now".
  Q_INVOKABLE [[nodiscard]] QStringList presetSpans() const;
  /// The instant typed in a date field (view::parse_civil_time), in the
  /// display zone, in milliseconds since the epoch; undefined when
  /// textProblem has something to say. A time that the clocks pass twice (the
  /// hour repeated in autumn) is the first of the two.
  Q_INVOKABLE [[nodiscard]] QVariant parseInstant(const QString& text) const;
  /// Why `text` gives no instant: it is no date and time, or a time the
  /// clocks skip in spring; empty when it does.
  Q_INVOKABLE [[nodiscard]] QString textProblem(const QString& text) const;
  /// Why no range at the station may start or end at `ms`: before the
  /// provider's data, or after today; empty when one may.
  Q_INVOKABLE [[nodiscard]] QString boundProblem(qint64 ms) const;
  /// An instant as a date field shows it, in the display zone: "Dec 19,
  /// 2026 21:12".
  Q_INVOKABLE [[nodiscard]] QString formatInstant(qint64 ms) const;
  /// The day of `ms` in the display zone (days since 1970-01-01).
  Q_INVOKABLE [[nodiscard]] int dayOfInstant(qint64 ms) const;
  /// The instant on day `day` at the time of day `like` has, in the
  /// display zone.
  Q_INVOKABLE [[nodiscard]] qint64 instantOnDay(int day, qint64 like) const;
  /// 00:00 and 23:59 on `day`, in the display zone.
  Q_INVOKABLE [[nodiscard]] qint64 startOfDay(int day) const;
  Q_INVOKABLE [[nodiscard]] qint64 endOfDay(int day) const;
  /// Today, in the display zone; it moves with the clock, so read it when
  /// it is needed, never in a binding.
  Q_INVOKABLE [[nodiscard]] int today() const;
  /// The first day the calendar offers, as of today, from the provider's
  /// history limit (view::history_table); undefined when every day is. As
  /// today(), never in a binding.
  Q_INVOKABLE [[nodiscard]] QVariant earliestDay() const;
  /// The last day the calendar offers (view::latest_day): today, or later
  /// when the parameter includes predictions (decision 121). As today(),
  /// never in a binding.
  Q_INVOKABLE [[nodiscard]] int latestDay() const;

  /// What is asked: SelectionFetch makes view::edited_request of it;
  /// Details reads the NDBC column.
  [[nodiscard]] const view::RequestState& request() const noexcept {
    return request_;
  }

  /// Installs USGS site `station`'s series (the selection's fetch has
  /// them: SeriesFirst). Ignored unless `station` is the selected site.
  /// Emits only the menus' NOTIFYs.
  void adopt(const core::StationId<core::provider::Usgs>& station,
             core::usgs::SiteSeries site);

  [[nodiscard]] static QStringList rangeNames();
  [[nodiscard]] int rangeIndex() const;
  [[nodiscard]] QString rangeText() const;
  [[nodiscard]] QString rangeDescription() const;
  [[nodiscard]] QVariant rangeStartMs() const;
  [[nodiscard]] QVariant rangeEndMs() const;
  [[nodiscard]] bool rangeApplies() const;
  [[nodiscard]] QString rangeNote() const;
  [[nodiscard]] QString rangeLimitNote() const;
  [[nodiscard]] QString historyNote() const;
  [[nodiscard]] QString futureNote() const;
  [[nodiscard]] MenuListModel* productMenu() noexcept { return &products_; }
  [[nodiscard]] bool seriesPending() const;
  [[nodiscard]] QString parameterNote() const;
  [[nodiscard]] MenuListModel* datumMenu() noexcept { return &datums_; }
  [[nodiscard]] bool datumApplies() const;
  [[nodiscard]] QString datumNote() const;

 Q_SIGNALS:
  /// The request may differ: SelectionFetch fetches when it does.
  void requestEdited();
  /// "Fetch range" was pressed for the range set (after requestEdited, if
  /// it changed): fetch it unless its data are here or on their way.
  void fetchAsked();
  /// The NDBC column changed: show again, fetch nothing.
  void displayChanged();
  /// Another station is selected, or none.
  void stationChanged();
  // QML's NOTIFYs.
  void rangeChanged();
  void rangeLimitNoteChanged();
  void menusChanged();
  void choiceChanged();

 private:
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
  /// `ms` in the display zone, and its day on that zone's calendar.
  [[nodiscard]] QDateTime zoned(qint64 ms) const;
  [[nodiscard]] std::chrono::sys_days day_at(qint64 ms) const;
  /// "Dec 19, 21:12", or with its year.
  /// Why a day with `problem` cannot be asked.
  [[nodiscard]] QString note_of(view::DayProblem problem) const;
  [[nodiscard]] QString bound_text(core::Time t, bool with_year) const;
  /// The network the station's choice asks.
  [[nodiscard]] std::optional<view::Network> network() const;
  /// The days a range at the station may touch, as of now.
  [[nodiscard]] view::DayLimits day_limits() const;

  const Selection* selection_;
  const StationLayers* layers_;
  const Clock* clock_;
  const DisplaySetting* display_;
  view::RequestState request_;
  MenuListModel products_;
  MenuListModel datums_;
};

}  // namespace mov::app
