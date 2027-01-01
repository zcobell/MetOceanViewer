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
#include "mov/app/range_field.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/saved_answers.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/query_state.hpp"

namespace mov::app {

/// The query (docs/gui-design.md §4.7): what is asked of the selected
/// station, as one view::RequestState, which the Details bar's Parameter,
/// Datum and Range fields edit; the Range field's words are RangeField's. How
/// the answer is shown is DisplaySetting's (the units and zone). The rules are
/// view's (mov/view/query_state.hpp); this object holds the state, takes QML's
/// edits by row, and says what changed. The Parameter and Datum menus are list
/// models that every change of the state refreshes.
///
/// - The selection's change starts the station's choice at start_with's; or at
///   the one that the open session has of it (SavedAnswers::choice_of,
///   docs/phase6-design.md §5), with the datum picked since it was opened; or
///   at its defaults (view::start_choice). Its water level then starts on the
///   datum of the run that it stands beside (view::datum_beside), unless the
///   user has picked one: without a common datum there is nothing to compare. A
///   run that comes later changes no choice. The range carries over.
///   SelectionFetch hears Selection::changed itself; here only the menus'
///   NOTIFYs and stationChanged() (the bar's popups close) are emitted.
///   One that measures several things starts with what the runs beside it have,
///   where they do not have its default: a run of winds beside a tide gauge has
///   it start with its wind.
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
/// logged and changes nothing. Registered for QML by ui as the uncreatable type
/// `Query`. GUI thread. Not final: QML's registration derives from it.
class Query : public RangeField {
  Q_OBJECT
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
  /// What was chosen here and is not offered any more, so that something else
  /// is ("This station no longer offers Water level, hourly"); empty for
  /// nothing, and once the user chooses again.
  Q_PROPERTY(QString goneNote READ goneNote NOTIFY choiceChanged FINAL)

 public:
  /// Where a station's first choice comes from. Each must outlive the object.
  struct Sources {
    const StationLayers& layers;
    /// Which run a gauge stands beside.
    const RunPairs& pairs;
    /// The open session's answers.
    const SavedAnswers& saved;
  };
  /// Each reference must outlive the object. `display` gives the zone of the
  /// range's texts and days.
  Query(const Selection& selection, Sources sources, const Clock& clock,
        const DisplaySetting& display, QObject* parent = nullptr);
  Query(const Query&) = delete;
  Query& operator=(const Query&) = delete;
  Query(Query&&) = delete;
  Query& operator=(Query&&) = delete;
  ~Query() override;

  /// Chooses a row of productMenu or datumMenu (its `row` role).
  Q_INVOKABLE void chooseProduct(int row);
  Q_INVOKABLE void chooseDatum(int row);
  /// What is asked: SelectionFetch makes view::edited_request of it;
  /// Details reads the NDBC column.
  [[nodiscard]] const view::RequestState& request() const noexcept {
    return request_;
  }
  /// The datum the user picked last, at any CO-OPS station: where the next
  /// ones start if they serve it (decision 153). nullopt until one is picked;
  /// kept for the run, as the range is. A choice made elsewhere (start_with), a
  /// restored one included, is not a pick.
  [[nodiscard]] std::optional<core::coops::Datum> picked_datum()
      const noexcept {
    return picked_datum_;
  }
  /// `station` as the open session has it, and what is no longer offered of it;
  /// nullopt when it has none. A datum picked since the session was opened goes
  /// before the saved one, where the station serves it.
  [[nodiscard]] std::optional<view::Relisted<view::MemberChoice>>
  saved_choice_of(const view::StationRef& station) const;

  /// What `station` would start at, were it selected and the session without
  /// it: its defaults, led by `run`, shown or hidden, where that is beside it,
  /// and else by the first shown run that is.
  [[nodiscard]] view::MemberChoice first_choice_of(
      const view::StationRef& station, std::optional<view::LayerId> run) const;
  /// `choice` on the datum of `run`, shown or hidden, where that is beside the
  /// station and the user has not chosen another.
  [[nodiscard]] view::MemberChoice on_datum_of(
      view::LayerId run, const view::MemberChoice& choice) const;

  /// Installs USGS site `station`'s series (the selection's fetch has
  /// them: SeriesFirst). Ignored unless `station` is the selected site.
  /// Emits only the menus' NOTIFYs.
  void adopt(const core::StationId<core::provider::Usgs>& station,
             core::usgs::SiteSeries site);

  /// The user goes on with `choice`, made elsewhere (a compared station's,
  /// CompareSet; a session's, view::from_saved): the next selection starts with
  /// it when it is of that station, and one of another station forgets it. For
  /// the station selected already it is an edit, at once. One without its menus
  /// gets them from the catalog, if that is installed.
  void start_with(view::MemberChoice made);

  /// Takes the range and the last picked datum of a session, or of a new one,
  /// before its station is selected. The datum is none that the user has picked
  /// since the session was opened.
  void restore(const core::QueryRange& range,
               std::optional<core::coops::Datum> picked);

  /// Has heights shown on `datum`, as if the user had picked it: the selected
  /// station's, where it serves that, and those of a gauge beside a run.
  void show_on(core::coops::Datum datum);
  /// Shows `what` of the selected station, as it is asked for beside a run.
  /// Nothing changes where it does not have it.
  void show_compared(const view::ComparedWith& what);

  /// Why the Range field is off for a project station; empty while it is not.
  [[nodiscard]] QString rangeNote() const override;
  [[nodiscard]] QString historyNote() const override;
  [[nodiscard]] MenuListModel* productMenu() noexcept { return &products_; }
  [[nodiscard]] bool seriesPending() const;
  [[nodiscard]] QString parameterNote() const;
  [[nodiscard]] MenuListModel* datumMenu() noexcept { return &datums_; }
  [[nodiscard]] bool datumApplies() const;
  [[nodiscard]] QString datumNote() const;
  [[nodiscard]] QString goneNote() const;

 Q_SIGNALS:
  /// The request may differ: SelectionFetch fetches when it does.
  void requestEdited();
  /// "Fetch range" was pressed for the range set (after requestEdited, if
  /// it changed): fetch it unless its data are here or on their way.
  void fetchAsked();
  /// The NDBC column changed: show again, fetch nothing.
  void displayChanged();
  /// picked_datum() is another one.
  void datumPicked();
  /// Another station is selected, or none.
  void stationChanged();
  // QML's NOTIFYs.
  void menusChanged();
  void choiceChanged();

 protected:
  [[nodiscard]] bool of_files() const override;
  [[nodiscard]] core::QueryRange asked_range() const override;
  [[nodiscard]] view::DayLimits day_limits(
      std::chrono::sys_days today) const override;
  void choose(const core::QueryRange& range) override;
  /// Then fetchAsked().
  void fetch(const core::QueryRange& range) override;

 private:
  /// Replaces the station's choice (not a user edit) and what is gone of it,
  /// and notifies the menus; and the range's texts, when a file's station comes
  /// or goes.
  void set_station(view::Relisted<view::StationChoice> station);
  /// `choice` with the menus of the installed catalog, if there is one.
  [[nodiscard]] view::Relisted<view::StationChoice> listed(
      const view::StationChoice& choice) const;
  /// What station `selected` starts at, but for start_with.
  [[nodiscard]] view::Relisted<view::StationChoice> start_of(
      const std::optional<view::StationRef>& selected);
  struct BesideRun {
    view::StationChoice choice;
    /// The run is not known yet, and so not its datum.
    bool awaits_run = false;
  };
  /// `start`, a station's own defaults, as the run beside it leads it: with
  /// what the run has, where the defaults show something else, and on its
  /// datum.
  [[nodiscard]] BesideRun beside_run(view::StationChoice start,
                                     const view::PairingInputs& inputs) const;
  /// The same for the station shown: awaits_run_ is whether to come back to it.
  [[nodiscard]] view::StationChoice start_beside_run(view::StationChoice start);
  /// `start`, or what is asked for the first quantity of the runs beside the
  /// station when they do not have that of `start`.
  [[nodiscard]] view::StationChoice with_run_quantity(
      view::StationChoice start, const view::PairingInputs& inputs) const;
  /// What is asked of the selected station for `what`, in the range set;
  /// nullopt where it does not have it.
  [[nodiscard]] std::optional<view::MemberChoice> choice_for(
      const view::StationRef& station, const view::ComparedWith& what,
      const view::PairingInputs& inputs) const;
  /// The user picked `datum`.
  void pick_datum(std::optional<core::coops::Datum> datum);
  /// A station that awaits a run starts anew once that is known.
  void on_pairs_changed();
  /// The user chose, unless `effect` says that there was no such row: the note
  /// of what is gone goes.
  void forget_gone(view::EditEffect effect);
  void on_selection_changed();
  void on_catalog_installed(core::DataSource source);
  /// Gives the menu models the state's menus.
  void refresh_menus();

  /// Emits what `effect` says; `notify` is the edited property's NOTIFY.
  void announce(view::EditEffect effect, void (Query::*notify)(),
                const char* what);

  /// The network the station's choice asks.
  [[nodiscard]] std::optional<view::Network> network() const;

  const Selection* selection_;
  const StationLayers* layers_;
  const RunPairs* pairs_;
  const SavedAnswers* saved_;
  view::RequestState request_;
  std::optional<core::coops::Datum> picked_datum_;
  /// The station started on its own datum while a run near it had no pair yet.
  bool awaits_run_ = false;
  /// picked_datum_ was picked since the session was opened.
  bool picked_since_opening_ = false;
  std::optional<view::NoLongerOffered> gone_;
  /// start_with's, until the next selection.
  std::optional<view::MemberChoice> next_;
  MenuListModel products_;
  MenuListModel datums_;
};

}  // namespace mov::app
