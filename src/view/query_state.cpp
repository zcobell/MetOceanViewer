// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/query_state.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/usgs_series_menu.hpp"

namespace mov::view {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// The CO-OPS station's choice under `coops`: `previous` relisted where
/// the entry still offers it (nullptr: a newly selected station, at the
/// defaults), or CoopsUnlisted saying why there are no menus.
[[nodiscard]] StationChoice coops_choice(const core::StationId<Coops>& station,
                                         const io::CoopsCatalog* coops,
                                         const CoopsChoice* previous) {
  if (coops == nullptr) {
    return CoopsUnlisted{.station = station,
                         .reason = UnlistedReason::no_catalog};
  }
  const io::CoopsCatalog::Entry* entry = coops->find(station);
  if (entry == nullptr) {
    return CoopsUnlisted{.station = station,
                         .reason = UnlistedReason::not_in_catalog};
  }
  auto choice = previous == nullptr ? CoopsChoice::start(station, entry->caps)
                                    : previous->relisted(entry->caps);
  if (not choice) {
    return CoopsUnlisted{.station = station,
                         .reason = UnlistedReason::offers_nothing};
  }
  return *std::move(choice);
}

/// `value` replaces `held` when it differs: `effect`, else unchanged.
template <class T>
EditEffect replace(T& held, const T& value, EditEffect effect) {
  if (held == value) {
    return EditEffect::unchanged;
  }
  held = value;
  return effect;
}

/// A make_request result as what the state asks: the request, or its
/// problem widened to a QueryProblem.
template <class Made>
[[nodiscard]] EditedRequest as_edited_request(Made made) {
  if (not made) {
    return core::to_query_problem(made.error());
  }
  return core::ProviderRequest{*std::move(made)};
}

}  // namespace

StationChoice start_choice(const std::optional<StationRef>& selected,
                           const io::CoopsCatalog* coops) {
  if (not selected) {
    return NoStation{};
  }
  return std::visit(
      core::Overloaded{
          [coops](const CatalogRef<Coops>& ref) {
            return coops_choice(ref.id, coops, nullptr);
          },
          [](const CatalogRef<Usgs>& ref) -> StationChoice {
            return UsgsChoice{.station = ref.id, .series = std::nullopt};
          },
          [](const CatalogRef<Ndbc>& ref) -> StationChoice {
            return NdbcChoice{.station = ref.id, .column = std::nullopt};
          },
          [](const ProjectStationRef& ref) -> StationChoice {
            return ProjectStation{.ref = ref};
          }},
      *selected);
}

StationChoice relist(const StationChoice& current,
                     const io::CoopsCatalog& coops) {
  return std::visit(
      core::Overloaded{
          [&coops](const CoopsUnlisted& unlisted) {
            return coops_choice(unlisted.station, &coops, nullptr);
          },
          [&coops](const CoopsChoice& choice) {
            return coops_choice(choice.station(), &coops, &choice);
          },
          [](const NoStation& c) -> StationChoice { return c; },
          [](const ProjectStation& c) -> StationChoice { return c; },
          [](const UsgsChoice& c) -> StationChoice { return c; },
          [](const NdbcChoice& c) -> StationChoice { return c; }},
      current);
}

std::optional<StationChoice> adopt_series(const StationChoice& current,
                                          const core::StationId<Usgs>& station,
                                          core::usgs::SiteSeries site,
                                          std::chrono::sys_days today) {
  const auto* usgs = std::get_if<UsgsChoice>(&current);
  if (usgs == nullptr or usgs->station != station) {
    return std::nullopt;
  }
  const auto keep = usgs->series.and_then(&UsgsSeriesMenu::chosen_series);
  return UsgsChoice{
      .station = station,
      .series = UsgsSeriesMenu::adopt(std::move(site), keep, today)};
}

EditEffect choose_range_row(RequestState& request, std::size_t row,
                            core::Time now) {
  if (row < range_preset_table.size()) {
    return set_range(request, range_of(range_preset_table[row].preset));
  }
  if (row != custom_range_row) {
    return EditEffect::no_such_row;
  }
  if (std::holds_alternative<core::Between>(request.range)) {
    return EditEffect::unchanged;
  }
  const auto covered = core::range_at(request.range, now);
  if (not covered) {
    return EditEffect::range_does_not_fit;
  }
  return set_range(request, core::Between{.range = *covered});
}

EditEffect set_range(RequestState& request, const core::QueryRange& range) {
  return replace(request.range, range, EditEffect::request_edited);
}

EditEffect choose_product(RequestState& request, std::size_t row) {
  return std::visit(
      core::Overloaded{
          [row](CoopsChoice& choice) { return choice.choose_product(row); },
          [row](UsgsChoice& choice) {
            if (not choice.series) {
              return EditEffect::no_such_row;
            }
            return choice.series->choose(row);
          },
          [row](NdbcChoice& choice) {
            if (row >= ndbc_column_menu.size()) {
              return EditEffect::no_such_row;
            }
            return replace(choice.column,
                           std::optional{ndbc_column_menu[row].column},
                           EditEffect::display_changed);
          },
          [](const NoStation&) { return EditEffect::no_such_row; },
          [](const ProjectStation&) { return EditEffect::no_such_row; },
          [](const CoopsUnlisted&) { return EditEffect::no_such_row; }},
      request.station);
}

EditEffect choose_datum(RequestState& request, std::size_t row) {
  auto* coops = std::get_if<CoopsChoice>(&request.station);
  if (coops == nullptr) {
    return EditEffect::no_such_row;
  }
  return coops->choose_datum(row);
}

EditEffect choose_units(DisplayChoice& display, std::size_t row) {
  if (row >= unit_system_menu.size()) {
    return EditEffect::no_such_row;
  }
  return replace(display.units, unit_system_menu[row].system,
                 EditEffect::display_changed);
}

EditEffect set_zone(DisplayChoice& display, const DisplayZone& zone) {
  return replace(display.zone, zone, EditEffect::display_changed);
}

Menu product_menu(const StationChoice& station) {
  return std::visit(
      core::Overloaded{
          [](const CoopsChoice& choice) {
            return menu_of(choice.product_rows(), &CoopsProductRow::label,
                           no_detail, &CoopsProductRow::group,
                           choice.product_index());
          },
          [](const UsgsChoice& choice) {
            if (not choice.series) {
              return Menu{};
            }
            return Menu{.rows = core::to_vector(
                            choice.series->rows() |
                            std::views::transform([](const UsgsSeriesRow& row) {
                              return MenuRow{.label = row.label,
                                             .detail = row.detail,
                                             .group = std::string{row.group},
                                             .dormant = row.dormant};
                            })),
                        .chosen = choice.series->chosen_row()};
          },
          [](const NdbcChoice& choice) {
            return menu_of(
                ndbc_column_menu, &NdbcColumnRow::label, no_detail,
                &NdbcColumnRow::group,
                choice.column.transform([](NdbcColumn c) {
                  return static_cast<std::size_t>(std::to_underlying(c));
                }));
          },
          [](const NoStation&) { return Menu{}; },
          [](const ProjectStation&) { return Menu{}; },
          [](const CoopsUnlisted&) { return Menu{}; }},
      station);
}

Menu datum_menu(const StationChoice& station) {
  const auto* coops = std::get_if<CoopsChoice>(&station);
  if (coops == nullptr) {
    return Menu{};
  }
  return menu_of(coops->datum_rows(), &CoopsDatumRow::label,
                 &CoopsDatumRow::detail, &CoopsDatumRow::group,
                 coops->datum_index());
}

bool datum_applies(const StationChoice& station) {
  const auto* coops = std::get_if<CoopsChoice>(&station);
  return coops != nullptr and coops->datum_applies();
}

std::optional<core::DataSource> source_of(const StationChoice& station) {
  return std::visit(
      core::Overloaded{
          [](const CoopsChoice&) -> std::optional<core::DataSource> {
            return core::DataSource::noaa_coops;
          },
          [](const CoopsUnlisted&) -> std::optional<core::DataSource> {
            return core::DataSource::noaa_coops;
          },
          [](const UsgsChoice&) -> std::optional<core::DataSource> {
            return core::DataSource::usgs;
          },
          [](const NdbcChoice&) -> std::optional<core::DataSource> {
            return core::DataSource::ndbc;
          },
          [](const NoStation&) -> std::optional<core::DataSource> {
            return std::nullopt;
          },
          [](const ProjectStation&) -> std::optional<core::DataSource> {
            return std::nullopt;
          }},
      station);
}

bool series_pending(const StationChoice& station) {
  const auto* usgs = std::get_if<UsgsChoice>(&station);
  return usgs != nullptr and not usgs->series;
}

std::expected<core::Between, CustomRangeError> custom_range(
    std::int64_t begin_ms, std::int64_t end_ms) {
  constexpr std::chrono::milliseconds one_ms{1};
  const auto begin = core::checked_time(begin_ms, one_ms, core::Time{});
  const auto end = core::checked_time(end_ms, one_ms, core::Time{});
  if (not begin or not end) {
    return std::unexpected{CustomRangeError::out_of_bounds};
  }
  const auto range = core::TimeRange::make(*begin, *end);
  if (not range) {
    return std::unexpected{CustomRangeError::empty_or_inverted};
  }
  return core::Between{.range = *range};
}

EditedRequest edited_request(const RequestState& request, core::Time now) {
  return std::visit(
      core::Overloaded{
          [](const NoStation&) -> EditedRequest { return NothingToFetch{}; },
          [](const ProjectStation& p) -> EditedRequest {
            return InMemory{.station = p.ref};
          },
          [](const CoopsUnlisted& unlisted) -> EditedRequest {
            return unlisted;
          },
          [&](const CoopsChoice& choice) {
            return as_edited_request(
                core::make_request(choice.station(), choice.caps(),
                                   choice.core_query(request.range), now));
          },
          [&](const UsgsChoice& choice) -> EditedRequest {
            if (not choice.series) {
              return SeriesFirst{.station = choice.station};
            }
            const auto chosen = choice.series->chosen_series();
            if (not chosen) {
              return core::QueryProblem{core::usgs::NotOffered::parameter};
            }
            return as_edited_request(core::make_request(
                choice.station, choice.series->site(),
                core::usgs::Query{.range = request.range, .series = *chosen},
                now));
          },
          [&](const NdbcChoice& choice) {
            return as_edited_request(core::make_request(
                choice.station, core::ndbc::Query{.range = request.range},
                now));
          }},
      request.station);
}

}  // namespace mov::view
