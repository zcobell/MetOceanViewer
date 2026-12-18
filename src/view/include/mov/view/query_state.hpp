// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_query.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/usgs_series_menu.hpp"

/// The Query tab's state (docs/gui-design.md sections 4.2, 4.7): the time
/// range, what is asked of the selected station, and how the answer is
/// shown. The app's Query holds one QueryState and edits it only through
/// the functions here, each of which says what it changed (EditEffect).
///
/// A state is not a request: edited_request turns it into the request a
/// fetch sends, or says why there is none. Every product, datum and series
/// it holds is one its menu offers, so a request is refused only for its
/// range (or, for USGS, when the site has nothing to ask).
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

/// A CO-OPS station the CO-OPS catalog in use does not list (none is
/// installed yet, or a refresh dropped it), or lists offering nothing.
/// Its menus come from the catalog, so there are none until a catalog
/// lists it (relist).
struct CoopsUnlisted {
  core::StationId<core::provider::Coops> station;
  friend bool operator==(const CoopsUnlisted&, const CoopsUnlisted&) = default;
};

/// A USGS site: its series menu once the selection's fetch has the site's
/// series (adopt_series), nullopt until then. The catalog holds only the
/// map's series (decision 33), so it cannot fill the menu.
struct UsgsQuery {
  core::StationId<core::provider::Usgs> station;
  std::optional<UsgsSeriesMenu> series;
  friend bool operator==(const UsgsQuery&, const UsgsQuery&) = default;
};

/// An NDBC station. Every column comes in one request; `column` is the
/// one the user picked from ndbc_column_menu, and until they pick one the
/// series shown is core::ndbc::default_column of the result (the details
/// panel's rule). A display choice: picking a column fetches nothing.
struct NdbcQuery {
  core::StationId<core::provider::Ndbc> station;
  std::optional<core::Quantity> column;
  friend bool operator==(const NdbcQuery&, const NdbcQuery&) = default;
};

/// What is asked of the selected station.
using StationQuery = std::variant<NoStation, ProjectStation, CoopsUnlisted,
                                  CoopsQuery, UsgsQuery, NdbcQuery>;

/// The range a session starts at: the latest 24 hours (the first preset;
/// v4 started at the last day).
inline constexpr core::QueryRange default_range =
    range_of(RangePreset::last_24_hours);

/// The Query tab's state. The range and the display choice carry over
/// from one station to the next; the station's choice is made anew for
/// each (start_query).
struct QueryState {
  core::QueryRange range = default_range;
  StationQuery station = NoStation{};
  DisplayChoice display{};
  friend bool operator==(const QueryState&, const QueryState&) = default;
};

// ---- the station's choice ---------------------------------------------------

/// The choice a newly selected station starts at (section 4.7): CO-OPS at
/// CoopsQuery::start's defaults (CoopsUnlisted when `coops`, the CO-OPS
/// catalog in use or null before one is installed, does not list it), a
/// USGS site waiting for its series, an NDBC station showing its default
/// column, a project station, or NoStation.
[[nodiscard]] StationQuery start_query(
    const std::optional<StationRef>& selected, const io::CoopsCatalog* coops);

/// `current` under a newly installed CO-OPS catalog: a CO-OPS station's
/// menus from its new entry, keeping its choice where the entry still
/// offers it (CoopsQuery::relisted), or CoopsUnlisted when the catalog
/// does not list it; any other choice as it is.
[[nodiscard]] StationQuery relist(const StationQuery& current,
                                  const io::CoopsCatalog& coops);

/// `current` with the series of USGS site `station` known (the app's
/// Query::adopt): its menu built from `site`, with `chosen` (the series
/// the fetch chose, or nullopt when it found nothing to ask) chosen.
/// nullopt when `current` is not that site's choice: the series arrived
/// for a station no longer selected.
[[nodiscard]] std::optional<StationQuery> adopt_series(
    const StationQuery& current,
    const core::StationId<core::provider::Usgs>& station,
    core::usgs::SiteSeries site,
    const std::optional<core::usgs::ByParameter>& chosen);

// ---- edits
// --------------------------------------------------------------------

/// Chooses row `row` of the range menu (range_row: the presets, then
/// Custom). Custom fixes the range the current one covers at `now`, so the
/// start and end fields show it; request_edited, unchanged, or
/// no_such_row (also when the current range does not fit at `now`).
EditEffect choose_range_row(QueryState& state, std::size_t row, core::Time now);

/// Sets the range: request_edited, or unchanged when it is the range.
EditEffect set_range(QueryState& state, const core::QueryRange& range);

/// Chooses row `row` of the product menu (product_menu): a CO-OPS product
/// or a USGS series (request_edited), an NDBC column (display_changed);
/// no_such_row when there is no such row (no menu, or a USGS site whose
/// series are not known yet).
EditEffect choose_product(QueryState& state, std::size_t row);

/// Chooses row `row` of the CO-OPS datum menu: request_edited, unchanged,
/// or no_such_row (also for any other station).
EditEffect choose_datum(QueryState& state, std::size_t row);

/// display_changed, or unchanged.
EditEffect set_units(QueryState& state, core::UnitSystem units);
/// display_changed, or unchanged.
EditEffect set_zone(QueryState& state, const DisplayZone& zone);

// ---- what the menus show
// ------------------------------------------------------

/// A menu as the Query tab lists it: a label and a detail line per row
/// (the detail may be empty), and the chosen row if any.
struct MenuLabels {
  std::vector<std::string> labels;
  std::vector<std::string> details;
  std::optional<std::size_t> chosen;
  friend bool operator==(const MenuLabels&, const MenuLabels&) = default;
};

/// The product menu: CO-OPS products, USGS series (empty until known),
/// NDBC columns (nothing chosen until the user picks one); empty for any
/// other choice.
[[nodiscard]] MenuLabels product_menu(const StationQuery& station);

/// The CO-OPS datum menu, with each datum's name as its detail; empty for
/// any other choice.
[[nodiscard]] MenuLabels datum_menu(const StationQuery& station);

/// Whether the chosen CO-OPS product takes the datum (CoopsQuery::
/// datum_applies); false for any other choice.
[[nodiscard]] bool datum_applies(const StationQuery& station);

/// Whether the menu waits for the USGS site's series (no adopt_series
/// yet).
[[nodiscard]] bool series_pending(const StationQuery& station);

// ---- custom range
// -------------------------------------------------------------

enum class CustomRangeError : std::uint8_t {
  out_of_bounds,      ///< a bound beyond +-core::max_abs_time_ms
  empty_or_inverted,  ///< the start is not before the end
};

/// The Custom range from the date fields, in milliseconds since the epoch.
[[nodiscard]] std::expected<core::Between, CustomRangeError> custom_range(
    std::int64_t begin_ms, std::int64_t end_ms);

// ---- the edited request
// -------------------------------------------------------

/// No station is selected, or a project station: nothing to fetch.
struct NothingToFetch {
  friend constexpr bool operator==(NothingToFetch, NothingToFetch) = default;
};

/// A USGS site whose series are not known yet: the fetch asks for them
/// first, then for the data of the series core::usgs::default_series
/// chooses, and hands the series to the app's Query::adopt
/// (docs/gui-design.md section 4.3). Once they are adopted, the state asks
/// its chosen series directly.
struct SeriesFirst {
  core::StationId<core::provider::Usgs> station;
  friend bool operator==(const SeriesFirst&, const SeriesFirst&) = default;
};

/// What the state asks at `now`: nothing, a CO-OPS station no catalog lists
/// yet, the USGS series first, a request to send, or why there is none (a
/// QueryProblem: shown, never sent).
using EditedRequest = std::variant<NothingToFetch, CoopsUnlisted, SeriesFirst,
                                   core::ProviderRequest, core::QueryProblem>;

/// The request the state makes at `now`: make_request of the station's
/// query. A USGS site with known series asks its chosen series directly
/// (usgs::NotOffered::parameter when none is chosen).
[[nodiscard]] EditedRequest edited_request(const QueryState& state,
                                           core::Time now);

}  // namespace mov::view
