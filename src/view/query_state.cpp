// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/query_state.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_product_menu.hpp"
#include "mov/view/coops_query.hpp"
#include "mov/view/display.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/usgs_series_menu.hpp"

namespace mov::view {

namespace {

using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// The CO-OPS station's choice under `coops`.
[[nodiscard]] StationQuery coops_choice(const core::StationId<Coops>& station,
                                        const io::CoopsCatalog* coops) {
  const io::CoopsCatalog::Entry* entry =
      coops == nullptr ? nullptr : coops->find(station);
  if (entry == nullptr) {
    return CoopsUnlisted{.station = station};
  }
  if (auto query = CoopsQuery::start(station, entry->caps)) {
    return *std::move(query);
  }
  return CoopsUnlisted{.station = station};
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

/// A menu of static rows with a label and no detail.
template <class Rows, class Label>
[[nodiscard]] MenuLabels labels_of(const Rows& rows, Label label,
                                   std::optional<std::size_t> chosen) {
  return MenuLabels{
      .labels =
          core::to_vector(rows | std::views::transform([&](const auto& r) {
                            return std::string{std::invoke(label, r)};
                          })),
      .details = std::vector<std::string>(std::ranges::size(rows)),
      .chosen = chosen};
}

}  // namespace

StationQuery start_query(const std::optional<StationRef>& selected,
                         const io::CoopsCatalog* coops) {
  if (not selected) {
    return NoStation{};
  }
  return std::visit(
      core::Overloaded{
          [coops](const CatalogRef<Coops>& ref) {
            return coops_choice(ref.id, coops);
          },
          [](const CatalogRef<Usgs>& ref) -> StationQuery {
            return UsgsQuery{.station = ref.id, .series = std::nullopt};
          },
          [](const CatalogRef<Ndbc>& ref) -> StationQuery {
            return NdbcQuery{.station = ref.id, .column = std::nullopt};
          },
          [](const ProjectStationRef& ref) -> StationQuery {
            return ProjectStation{.ref = ref};
          }},
      *selected);
}

StationQuery relist(const StationQuery& current,
                    const io::CoopsCatalog& coops) {
  return std::visit(
      core::Overloaded{[&coops](const CoopsUnlisted& unlisted) {
                         return coops_choice(unlisted.station, &coops);
                       },
                       [&coops](const CoopsQuery& query) -> StationQuery {
                         const io::CoopsCatalog::Entry* entry =
                             coops.find(query.station());
                         if (entry == nullptr) {
                           return CoopsUnlisted{.station = query.station()};
                         }
                         if (auto relisted = query.relisted(entry->caps)) {
                           return *std::move(relisted);
                         }
                         return CoopsUnlisted{.station = query.station()};
                       },
                       [](const auto& other) -> StationQuery { return other; }},
      current);
}

std::optional<StationQuery> adopt_series(
    const StationQuery& current, const core::StationId<Usgs>& station,
    core::usgs::SiteSeries site,
    const std::optional<core::usgs::ByParameter>& chosen) {
  const auto* usgs = std::get_if<UsgsQuery>(&current);
  if (usgs == nullptr or usgs->station != station) {
    return std::nullopt;
  }
  return UsgsQuery{.station = station,
                   .series = UsgsSeriesMenu::adopt(std::move(site), chosen)};
}

EditEffect choose_range_row(QueryState& state, std::size_t row,
                            core::Time now) {
  if (row < range_preset_table.size()) {
    return set_range(state, range_of(range_preset_table[row].preset));
  }
  if (row != custom_range_row) {
    return EditEffect::no_such_row;
  }
  if (std::holds_alternative<core::Between>(state.range)) {
    return EditEffect::unchanged;
  }
  const auto covered = core::range_at(state.range, now);
  if (not covered) {
    return EditEffect::no_such_row;
  }
  return set_range(state, core::Between{.range = *covered});
}

EditEffect set_range(QueryState& state, const core::QueryRange& range) {
  return replace(state.range, range, EditEffect::request_edited);
}

EditEffect choose_product(QueryState& state, std::size_t row) {
  return std::visit(
      core::Overloaded{
          [row](CoopsQuery& query) { return query.choose_product(row); },
          [row](UsgsQuery& query) {
            if (not query.series) {
              return EditEffect::no_such_row;
            }
            return query.series->choose(row);
          },
          [row](NdbcQuery& query) {
            if (row >= ndbc_column_menu.size()) {
              return EditEffect::no_such_row;
            }
            return replace(query.column,
                           std::optional{ndbc_column_menu[row].column},
                           EditEffect::display_changed);
          },
          [](const auto&) { return EditEffect::no_such_row; }},
      state.station);
}

EditEffect choose_datum(QueryState& state, std::size_t row) {
  auto* coops = std::get_if<CoopsQuery>(&state.station);
  if (coops == nullptr) {
    return EditEffect::no_such_row;
  }
  return coops->choose_datum(row);
}

EditEffect set_units(QueryState& state, core::UnitSystem units) {
  return replace(state.display.units, units, EditEffect::display_changed);
}

EditEffect set_zone(QueryState& state, const DisplayZone& zone) {
  return replace(state.display.zone, zone, EditEffect::display_changed);
}

MenuLabels product_menu(const StationQuery& station) {
  return std::visit(
      core::Overloaded{
          [](const CoopsQuery& query) {
            return labels_of(query.product_rows(), &CoopsMenuRow::label,
                             query.product_index());
          },
          [](const UsgsQuery& query) {
            if (not query.series) {
              return MenuLabels{};
            }
            const auto rows = query.series->rows();
            return MenuLabels{
                .labels = core::to_vector(
                    rows | std::views::transform(&UsgsSeriesRow::label)),
                .details = core::to_vector(
                    rows | std::views::transform(&UsgsSeriesRow::detail)),
                .chosen = query.series->index()};
          },
          [](const NdbcQuery& query) {
            const auto chosen = query.column.and_then(
                [](core::Quantity column) -> std::optional<std::size_t> {
                  const auto found = std::ranges::find(ndbc_column_menu, column,
                                                       &NdbcColumnRow::column);
                  if (found == ndbc_column_menu.end()) {
                    return std::nullopt;
                  }
                  return static_cast<std::size_t>(found -
                                                  ndbc_column_menu.begin());
                });
            return labels_of(ndbc_column_menu, &NdbcColumnRow::label, chosen);
          },
          [](const auto&) { return MenuLabels{}; }},
      station);
}

MenuLabels datum_menu(const StationQuery& station) {
  const auto* coops = std::get_if<CoopsQuery>(&station);
  if (coops == nullptr) {
    return MenuLabels{};
  }
  const auto rows = coops->datum_rows();
  return MenuLabels{
      .labels = core::to_vector(
          rows | std::views::transform([](const CoopsDatumRow& r) {
            return std::string{r.label};
          })),
      .details = core::to_vector(
          rows | std::views::transform([](const CoopsDatumRow& r) {
            return std::string{r.detail};
          })),
      .chosen = coops->datum_index()};
}

bool datum_applies(const StationQuery& station) {
  const auto* coops = std::get_if<CoopsQuery>(&station);
  return coops != nullptr and coops->datum_applies();
}

bool series_pending(const StationQuery& station) {
  const auto* usgs = std::get_if<UsgsQuery>(&station);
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

EditedRequest edited_request(const QueryState& state, core::Time now) {
  // Each make_request's error widened to a QueryProblem, its request to a
  // ProviderRequest.
  const auto sent = [](auto made) -> EditedRequest {
    if (not made) {
      return core::to_query_problem(made.error());
    }
    return core::ProviderRequest{*std::move(made)};
  };
  return std::visit(
      core::Overloaded{
          [](const NoStation&) -> EditedRequest { return NothingToFetch{}; },
          [](const ProjectStation&) -> EditedRequest {
            return NothingToFetch{};
          },
          [](const CoopsUnlisted& unlisted) -> EditedRequest {
            return unlisted;
          },
          [&](const CoopsQuery& query) -> EditedRequest {
            return sent(core::make_request(query.station(), query.caps(),
                                           query.query(state.range), now));
          },
          [&](const UsgsQuery& query) -> EditedRequest {
            if (not query.series) {
              return SeriesFirst{.station = query.station};
            }
            const auto chosen = query.series->chosen();
            if (not chosen) {
              return core::QueryProblem{core::usgs::NotOffered::parameter};
            }
            return sent(core::make_request(
                query.station, query.series->site(),
                core::usgs::Query{.range = state.range, .series = *chosen},
                now));
          },
          [&](const NdbcQuery& query) -> EditedRequest {
            return sent(core::make_request(
                query.station, core::ndbc::Query{.range = state.range}, now));
          }},
      state.station);
}

}  // namespace mov::view
