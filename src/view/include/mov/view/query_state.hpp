// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <variant>

#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/usgs_series_menu.hpp"

/// The query's state (docs/gui-design.md sections 4.2, 4.7): what is asked
/// of the selected station over which range (RequestState). The app's Query
/// holds one and edits it only through the functions here, each of which
/// says what it changed (EditEffect); the Details bar shows and edits it.
/// How the answer is shown (DisplayChoice: units and zone) is the user's
/// setting, not the query's.
///
/// A state is not a request: edited_request turns it into the request a
/// fetch sends, or says why there is none. No unit or zone is in it, so
/// changing one can never change a request. CoopsChoice and
/// UsgsSeriesMenu hold only products, datums and series their menus offer,
/// and NdbcChoice only a row of ndbc_column_menu, so a request is refused
/// only for its range (or, for USGS, when the site has nothing to ask).
namespace mov::view {

/// Nothing is selected.
struct NoStation {
  friend constexpr bool operator==(NoStation, NoStation) = default;
};

/// A station of a project layer: its series are in memory, so nothing is
/// asked of a provider and there are no menus.
struct ProjectStation {
  ProjectStationRef ref;
  friend constexpr bool operator==(const ProjectStation&,
                                   const ProjectStation&) = default;
};

/// Why a selected CO-OPS station has no menus.
enum class UnlistedReason : std::uint8_t {
  no_catalog,      ///< no CO-OPS catalog is installed yet
  not_in_catalog,  ///< the installed catalog does not list it (a refresh
                   ///< dropped it, or a favorite of an older catalog)
  offers_nothing,  ///< listed, but it offers no product
};

/// A CO-OPS station without menus: the menus come from the catalog's
/// entry, so there are none until a catalog lists it with a product
/// (relist). `reason` says which case it is, for the Parameter field's
/// words.
struct CoopsUnlisted {
  core::StationId<core::provider::Coops> station;
  UnlistedReason reason;
  /// What to choose once it is listed: what a session or an earlier catalog
  /// left it at. nullopt for a station that nobody has chosen anything of.
  std::optional<CoopsWish> wish;
  friend bool operator==(const CoopsUnlisted&, const CoopsUnlisted&) = default;
};

/// The series of a USGS site are not known yet.
struct UsgsPending {
  /// What to choose once they are (a session's); nullopt for the default.
  std::optional<core::usgs::ByParameter> wish;
  friend bool operator==(const UsgsPending&, const UsgsPending&) = default;
};

/// A USGS site: its series menu once the selection's fetch has the site's
/// series (adopt_series). The catalog holds only the map's series (decision
/// 33), so it cannot fill the menu.
struct UsgsChoice {
  core::StationId<core::provider::Usgs> station;
  std::variant<UsgsPending, UsgsSeriesMenu> series;
  /// Who chose the series, and with it the datum: at USGS a datum is a
  /// parameter's. Of the wish while the series are not known.
  DatumBy datum_by = DatumBy::by_default;
  friend bool operator==(const UsgsChoice&, const UsgsChoice&) = default;
};

/// An NDBC station. Every column comes in one request, so `column` (the
/// row of ndbc_column_menu the user picked; nullopt until they pick one)
/// changes what is shown, not the request: edited_request ignores it. It
/// is held here, not in DisplayChoice, because it belongs to the station
/// and starts anew with each one. Details shows shown_column.
struct NdbcChoice {
  core::StationId<core::provider::Ndbc> station;
  std::optional<NdbcColumn> column;
  friend bool operator==(const NdbcChoice&, const NdbcChoice&) = default;
};

/// What is asked of the selected station.
using StationChoice = std::variant<NoStation, ProjectStation, CoopsUnlisted,
                                   CoopsChoice, UsgsChoice, NdbcChoice>;

namespace detail {

template <class Choice>
struct WithoutNoStation;
template <class... T>
struct WithoutNoStation<std::variant<NoStation, T...>> {
  using type = std::variant<T...>;
};

}  // namespace detail

/// What is asked of a member of the compare set (docs/chart-design.md section
/// 6.3): a StationChoice that names a station. A member keeps no StationRef
/// beside it (station_of), so the two cannot disagree.
using MemberChoice = detail::WithoutNoStation<StationChoice>::type;

/// The choice as a member's; nullopt for NoStation alone. For the query's
/// choice of the selected station when it joins the set.
[[nodiscard]] std::optional<MemberChoice> as_member(
    const StationChoice& choice);

/// The member's choice as a query's: to put it in a RequestState.
[[nodiscard]] StationChoice station_choice(const MemberChoice& member);

/// The station the member is.
[[nodiscard]] StationRef station_of(const MemberChoice& member);

/// Whether the member's data are asked of its network, over the set's range.
/// False for a project station alone: its data are its file's, all of them.
/// The member's station decides it, so it holds for the whole of its stay.
[[nodiscard]] bool is_fetched(const MemberChoice& member);

/// The range a session starts at: the latest 3 days (decision 150).
inline constexpr core::QueryRange default_range =
    range_of(RangePreset::last_3_days);

/// What a request is made of: the range and the station's choice. The
/// range carries over from one station to the next; the station's choice
/// is made anew for each (start_choice), at the datum the user picked last.
struct RequestState {
  core::QueryRange range = default_range;
  StationChoice station = NoStation{};
  friend bool operator==(const RequestState&, const RequestState&) = default;
};

// ---- The station's choice ----

/// The choice a newly selected station starts at (section 4.7): CO-OPS at
/// CoopsChoice::start's defaults (CoopsUnlisted when `coops`, the CO-OPS
/// catalog in use or null before one is installed, has no menus for it),
/// a USGS site waiting for its series, an NDBC station showing its default
/// column, a project station, or NoStation. A CO-OPS station starts at
/// `datum`, the one the user picked last, where it serves it (decision 153).
[[nodiscard]] StationChoice start_choice(
    const std::optional<StationRef>& selected, const io::CoopsCatalog* coops,
    const std::optional<core::coops::Datum>& datum = std::nullopt);

/// start_choice of a station, which is always one. A name of its own: a
/// StationRef makes start_choice's optional too.
[[nodiscard]] MemberChoice start_member(
    const StationRef& station, const io::CoopsCatalog* coops,
    const std::optional<core::coops::Datum>& datum = std::nullopt);

/// What a newly installed catalog does not offer of a choice: its product, or
/// else its datum.
using NoLongerOffered =
    std::variant<core::coops::ProductChoice, core::coops::Datum>;

/// A Choice (StationChoice or MemberChoice) under another catalog, and what had
/// to be replaced in it: one value, so that whoever takes the choice has the
/// loss to tell of in hand.
template <class Choice>
struct Relisted {
  Choice choice;
  /// What was chosen, or wished for, and is not offered; nullopt when all that
  /// is asked for is as it was, and for a station that is not listed.
  std::optional<NoLongerOffered> gone;
  friend bool operator==(const Relisted&, const Relisted&) = default;
};

/// `current` under a newly installed CO-OPS catalog: a CO-OPS station's
/// menus from its new entry, keeping its choice where the entry still
/// offers it (CoopsChoice::relisted), or CoopsUnlisted with that choice as
/// its wish; any other choice as it is. A station that had no menus gets its
/// wish, or else starts, at `datum` as in start_choice.
[[nodiscard]] Relisted<StationChoice> relist(
    const StationChoice& current, const io::CoopsCatalog& coops,
    const std::optional<core::coops::Datum>& datum = std::nullopt);
[[nodiscard]] Relisted<MemberChoice> relist_member(
    const MemberChoice& current, const io::CoopsCatalog& coops,
    const std::optional<core::coops::Datum>& datum = std::nullopt);

/// `current` with the series of USGS site `station` known: its menu built
/// from `site` as of `today` (UsgsSeriesMenu::adopt). The series chosen is
/// the one `current` had chosen when the new menu has it (the site's
/// series fetched again: a Retry or refresh of the fetch), or its wish, else
/// core::usgs::default_series's, which nobody chose (UsgsChoice::datum_by).
/// nullopt when `current` is not that site's choice: the series arrived for a
/// station no longer selected.
[[nodiscard]] std::optional<StationChoice> adopt_series(
    const StationChoice& current,
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries site, std::chrono::sys_days today);
/// The same for a member; nullopt when it is not that site.
[[nodiscard]] std::optional<MemberChoice> adopt_member(
    const MemberChoice& current,
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries site, std::chrono::sys_days today);

/// The CO-OPS product that is chosen, or wished for while there are no menus;
/// nullopt for any other choice, and without a wish.
[[nodiscard]] std::optional<core::coops::ProductChoice> coops_product(
    const StationChoice& station);

// ---- Edits ----

/// Sets the range: request_edited, or unchanged when it is the range.
EditEffect set_range(RequestState& request, const core::QueryRange& range);

/// Chooses row `row` of the product menu (product_menu): a CO-OPS product
/// or a USGS series (request_edited; choice_changed when the user makes the one
/// that is chosen their own), an NDBC column (display_changed);
/// no_such_row when there is no such row (no menu, or a USGS site whose
/// series are not known yet).
EditEffect choose_product(RequestState& request, std::size_t row);

/// Chooses row `row` of the CO-OPS datum menu (CoopsChoice::choose_datum);
/// no_such_row for any other station.
EditEffect choose_datum(RequestState& request, std::size_t row);

/// The datum chosen at a CO-OPS station, applied or not; nullopt for any
/// other choice.
[[nodiscard]] std::optional<core::coops::Datum> chosen_datum(
    const StationChoice& station);

// ---- What the menus show ----

/// The product menu: CO-OPS products, USGS series (empty until known),
/// NDBC columns (nothing chosen until the user picks one); empty for any
/// other choice.
[[nodiscard]] Menu product_menu(const StationChoice& station);

/// The CO-OPS datum menu, with each datum's name as its detail; empty for
/// any other choice.
[[nodiscard]] Menu datum_menu(const StationChoice& station);

/// Whether the chosen CO-OPS product takes the datum (CoopsChoice::
/// datum_applies); false for any other choice.
[[nodiscard]] bool datum_applies(const StationChoice& station);

/// The provider the station's choice asks: nullopt with nothing
/// selected and for a project station, which asks none.
[[nodiscard]] std::optional<core::DataSource> source_of(
    const StationChoice& station);

/// The days a range may touch at the station, as of `today`: its network's
/// history_limit, and the Horizon of its chosen product.
[[nodiscard]] DayLimits day_limits(const StationChoice& station,
                                   std::chrono::sys_days today);

/// Whether a range whose last day is `last` goes on after `today`, where the
/// station has no data: it has no predictions. Never a project station's: its
/// data end where they end.
[[nodiscard]] bool cut_at_today(const StationChoice& station,
                                std::chrono::sys_days last,
                                std::chrono::sys_days today);

/// When the observations of the chosen product are published: at once, but
/// for the CO-OPS rows that say otherwise.
[[nodiscard]] Published published(const StationChoice& station);

/// Whether the menu waits for the USGS site's series (no adopt_series
/// yet).
[[nodiscard]] bool series_pending(const StationChoice& station);

/// The column Details shows of an NDBC result whose columns `has` tells:
/// the user's column (shown even when the result lacks it, as having no
/// values), else core::ndbc::default_column of the result.
template <std::predicate<core::Quantity> Has>
[[nodiscard]] constexpr std::optional<core::Quantity> shown_column(
    const NdbcChoice& choice, Has has) {
  if (choice.column) {
    return quantity_of(*choice.column);
  }
  return core::ndbc::default_column(has);
}

// ---- The Custom range ----

enum class CustomRangeError : std::uint8_t {
  out_of_bounds,      ///< a bound beyond +-core::max_abs_time_ms
  empty_or_inverted,  ///< the start is not before the end
  before_history,     ///< a bound's day is DayProblem::before_history
  after_today,        ///< a bound's day is DayProblem::after_today
  after_predictions,  ///< a bound's day is DayProblem::after_predictions
};

/// One end of a Custom range: its instant, in milliseconds since the epoch,
/// and its day on the display zone's calendar, which the app knows.
struct RangeBound {
  std::int64_t ms;
  std::chrono::sys_days day;
};

/// The Custom range from `begin` to `end`, whose days must be within
/// `limits`: nothing typed is cut short in silence.
[[nodiscard]] std::expected<core::Between, CustomRangeError> custom_range(
    const RangeBound& begin, const RangeBound& end, const DayLimits& limits);

/// The longest range that a session of MetOceanViewer 4 sets by itself. One
/// year mistyped makes a longer one, and a provider would be asked for hundreds
/// of pieces of it.
inline constexpr std::chrono::days max_imported_range{366};
struct RangeTooLong {
  friend constexpr bool operator==(RangeTooLong, RangeTooLong) = default;
};
/// Why the range of a session, from the day `first` to the day `last` of the
/// display zone's calendar, is not taken: as a typed one, but for the length.
/// nullopt when it is.
[[nodiscard]] std::optional<std::variant<RangeTooLong, DayProblem>>
imported_range_problem(std::chrono::sys_days first, std::chrono::sys_days last,
                       const DayLimits& limits);

// ---- The edited request ----

/// No station is selected: nothing to fetch.
struct NothingToFetch {
  friend constexpr bool operator==(NothingToFetch, NothingToFetch) = default;
};

/// A project station: its series are in memory, read from its file;
/// nothing is fetched, and they are shown as they are.
struct InMemory {
  ProjectStationRef station;
  friend constexpr bool operator==(const InMemory&, const InMemory&) = default;
};

/// A USGS site whose series are not known yet: the fetch asks for them
/// first and hands them, with the site's id, to the app's Query::adopt;
/// edited_request then makes the data request of the series adopted
/// (docs/gui-design.md section 4.3).
struct SeriesFirst {
  core::StationId<core::provider::Usgs> station;
  friend bool operator==(const SeriesFirst&, const SeriesFirst&) = default;
};

/// What the request state asks: nothing, a project station's series from
/// memory, nothing yet of a CO-OPS station without menus (CoopsUnlisted says
/// why), the USGS series first, a request to send, or why there is none (a
/// QueryProblem: shown, never sent).
using EditedRequest =
    std::variant<NothingToFetch, InMemory, CoopsUnlisted, SeriesFirst,
                 core::ProviderRequest, core::QueryProblem>;

/// The request `request` makes at `now`: make_request of the station's
/// query. A USGS site with known series asks its chosen series directly
/// (usgs::NotOffered::parameter when none is chosen).
///
/// A Latest range resolves at `now` floored to the minute, so two requests
/// compare equal only when made at the same `now`: to decide whether an
/// edit needs a fetch, make the request again at the `now` of the request
/// sent and compare.
[[nodiscard]] EditedRequest edited_request(const RequestState& request,
                                           core::Time now);

}  // namespace mov::view
