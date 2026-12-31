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
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/station.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/history_limit.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/network_table.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/usgs_series_menu.hpp"

namespace mov::view {

namespace {

using core::coops::Datum;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// The CO-OPS station's choice under `coops`: `wish` where the entry offers it
/// (nullopt: a newly selected station, at `datum` where it serves it and else
/// at the defaults), or CoopsUnlisted saying why there are no menus, which
/// keeps the wish.
[[nodiscard]] MemberChoice coops_choice(const core::StationId<Coops>& station,
                                        const io::CoopsCatalog* coops,
                                        const std::optional<CoopsWish>& wish,
                                        const std::optional<Datum>& datum) {
  const auto unlisted = [&](UnlistedReason reason) {
    return CoopsUnlisted{.station = station, .reason = reason, .wish = wish};
  };
  if (coops == nullptr) {
    return unlisted(UnlistedReason::no_catalog);
  }
  const io::CoopsCatalog::Entry* entry = coops->find(station);
  if (entry == nullptr) {
    return unlisted(UnlistedReason::not_in_catalog);
  }
  auto choice = wish ? CoopsChoice::wished(station, entry->caps, *wish)
                     : CoopsChoice::start(station, entry->caps, datum);
  if (not choice) {
    return unlisted(UnlistedReason::offers_nothing);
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

std::optional<MemberChoice> as_member(const StationChoice& choice) {
  return std::visit(
      core::Overloaded{[](const NoStation&) -> std::optional<MemberChoice> {
                         return std::nullopt;
                       },
                       [](const auto& station) -> std::optional<MemberChoice> {
                         return MemberChoice{station};
                       }},
      choice);
}

StationChoice station_choice(const MemberChoice& member) {
  return std::visit([](const auto& c) { return StationChoice{c}; }, member);
}

StationRef station_of(const MemberChoice& member) {
  // The provider is in the id's type, so a new network's choice needs no line
  // here when its `station` is a member, and does not compile otherwise.
  const auto listed = []<core::Provider P>(const core::StationId<P>& id) {
    return StationRef{CatalogRef<P>{.id = id}};
  };
  return std::visit(
      core::Overloaded{
          [](const ProjectStation& c) { return StationRef{c.ref}; },
          [&](const CoopsChoice& c) { return listed(c.station()); },
          [&](const auto& c) { return listed(c.station); }},
      member);
}

bool is_fetched(const MemberChoice& member) {
  return not std::holds_alternative<ProjectStation>(member);
}

MemberChoice start_member(const StationRef& station,
                          const io::CoopsCatalog* coops,
                          const std::optional<core::coops::Datum>& datum) {
  return std::visit(
      core::Overloaded{
          [&](const CatalogRef<Coops>& ref) {
            return coops_choice(ref.id, coops, std::nullopt, datum);
          },
          [](const CatalogRef<Usgs>& ref) -> MemberChoice {
            return UsgsChoice{.station = ref.id,
                              .series = UsgsPending{.wish = std::nullopt}};
          },
          [](const CatalogRef<Ndbc>& ref) -> MemberChoice {
            return NdbcChoice{.station = ref.id, .column = std::nullopt};
          },
          [](const ProjectStationRef& ref) -> MemberChoice {
            return ProjectStation{.ref = ref};
          }},
      station);
}

StationChoice start_choice(const std::optional<StationRef>& selected,
                           const io::CoopsCatalog* coops,
                           const std::optional<core::coops::Datum>& datum) {
  return selected ? station_choice(start_member(*selected, coops, datum))
                  : StationChoice{NoStation{}};
}

namespace {

/// The wish of a CO-OPS station's choice; nullopt without one, and for any
/// other station.
[[nodiscard]] std::optional<CoopsWish> wish_of(const MemberChoice& choice) {
  if (const auto* const listed = std::get_if<CoopsChoice>(&choice)) {
    return listed->wish();
  }
  const auto* const unlisted = std::get_if<CoopsUnlisted>(&choice);
  return unlisted != nullptr ? unlisted->wish : std::nullopt;
}

/// What `before` chose, or wished for, that `after`, which it was relisted to,
/// had to replace.
[[nodiscard]] std::optional<NoLongerOffered> no_longer_offered(
    const MemberChoice& before, const MemberChoice& after) {
  const std::optional<CoopsWish> wish = wish_of(before);
  const auto* const now = std::get_if<CoopsChoice>(&after);
  if (not wish or now == nullptr) {
    return std::nullopt;
  }
  if (wish->product != now->product().choice) {
    return wish->product;
  }
  if (now->datum_applies() and wish->datum != now->datum().datum) {
    return wish->datum;
  }
  return std::nullopt;
}

}  // namespace

Relisted<MemberChoice> relist_member(
    const MemberChoice& current, const io::CoopsCatalog& coops,
    const std::optional<core::coops::Datum>& datum) {
  MemberChoice relisted = std::visit(
      core::Overloaded{
          [&](const CoopsUnlisted& unlisted) {
            return coops_choice(unlisted.station, &coops, unlisted.wish, datum);
          },
          [&](const CoopsChoice& choice) {
            return coops_choice(choice.station(), &coops, choice.wish(), datum);
          },
          [](const ProjectStation& c) -> MemberChoice { return c; },
          [](const UsgsChoice& c) -> MemberChoice { return c; },
          [](const NdbcChoice& c) -> MemberChoice { return c; }},
      current);
  const auto gone = no_longer_offered(current, relisted);
  return {.choice = std::move(relisted), .gone = gone};
}

Relisted<StationChoice> relist(const StationChoice& current,
                               const io::CoopsCatalog& coops,
                               const std::optional<core::coops::Datum>& datum) {
  const std::optional<MemberChoice> station = as_member(current);
  if (not station) {
    return {.choice = current, .gone = std::nullopt};
  }
  const Relisted<MemberChoice> listed = relist_member(*station, coops, datum);
  return {.choice = station_choice(listed.choice), .gone = listed.gone};
}

std::optional<MemberChoice> adopt_member(const MemberChoice& current,
                                         const core::StationId<Usgs>& station,
                                         core::usgs::SiteSeries site,
                                         std::chrono::sys_days today) {
  const auto* usgs = std::get_if<UsgsChoice>(&current);
  if (usgs == nullptr or usgs->station != station) {
    return std::nullopt;
  }
  const auto keep = std::visit(
      core::Overloaded{
          [](const UsgsPending& pending) { return pending.wish; },
          [](const UsgsSeriesMenu& menu) { return menu.chosen_series(); }},
      usgs->series);
  UsgsSeriesMenu menu = UsgsSeriesMenu::adopt(std::move(site), keep, today);
  const bool kept = keep and menu.chosen_series() == keep;
  return UsgsChoice{.station = station,
                    .series = std::move(menu),
                    .datum_by = kept ? usgs->datum_by : DatumBy::by_default};
}

std::optional<StationChoice> adopt_series(const StationChoice& current,
                                          const core::StationId<Usgs>& station,
                                          core::usgs::SiteSeries site,
                                          std::chrono::sys_days today) {
  return as_member(current)
      .and_then([&](const MemberChoice& member) {
        return adopt_member(member, station, std::move(site), today);
      })
      .transform(station_choice);
}

EditEffect set_range(RequestState& request, const core::QueryRange& range) {
  return replace(request.range, range, EditEffect::request_edited);
}

EditEffect choose_product(RequestState& request, std::size_t row) {
  return std::visit(
      core::Overloaded{
          [row](CoopsChoice& choice) { return choice.choose_product(row); },
          [row](UsgsChoice& choice) {
            auto* const menu = std::get_if<UsgsSeriesMenu>(&choice.series);
            return chosen_by_user(
                choice.datum_by,
                menu != nullptr ? menu->choose(row) : EditEffect::no_such_row);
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

std::optional<core::coops::Datum> chosen_datum(const StationChoice& station) {
  const auto* const coops = std::get_if<CoopsChoice>(&station);
  return coops == nullptr ? std::nullopt : std::optional{coops->datum().datum};
}

std::optional<core::coops::ProductChoice> coops_product(
    const StationChoice& station) {
  if (const auto* const coops = std::get_if<CoopsChoice>(&station)) {
    return coops->product().choice;
  }
  const auto* const unlisted = std::get_if<CoopsUnlisted>(&station);
  return unlisted != nullptr and unlisted->wish
             ? std::optional{unlisted->wish->product}
             : std::nullopt;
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
            const auto* const menu =
                std::get_if<UsgsSeriesMenu>(&choice.series);
            if (menu == nullptr) {
              return Menu{};
            }
            return Menu{.rows = core::to_vector(
                            menu->rows() |
                            std::views::transform([](const UsgsSeriesRow& row) {
                              return MenuRow{.label = row.label,
                                             .detail = row.detail,
                                             .group = std::string{row.group},
                                             .dormant = row.dormant};
                            })),
                        .chosen = menu->chosen_row()};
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

DayLimits day_limits(const StationChoice& station,
                     std::chrono::sys_days today) {
  const std::optional<core::coops::ProductChoice> product =
      coops_product(station);
  const bool predicted = product and includes_predictions(*product);
  return {.earliest = source_of(station)
                          .and_then(&network_index)
                          .and_then([today](Network n) {
                            return earliest_day(history_limit(n), today);
                          }),
          .today = today,
          .horizon = predicted ? Horizon::predictions : Horizon::today};
}

bool cut_at_today(const StationChoice& station, std::chrono::sys_days last,
                  std::chrono::sys_days today) {
  return source_of(station) and day_problem(last, day_limits(station, today)) ==
                                    DayProblem::after_today;
}

Published published(const StationChoice& station) {
  const auto row = coops_product(station).and_then(
      [](const core::coops::ProductChoice& product) {
        return row_of(coops_product_menu, product, &CoopsProductRow::choice);
      });
  return row ? coops_product_menu[*row].published : Published::at_once;
}

bool series_pending(const StationChoice& station) {
  const auto* usgs = std::get_if<UsgsChoice>(&station);
  return usgs != nullptr and std::holds_alternative<UsgsPending>(usgs->series);
}

std::expected<core::Between, CustomRangeError> custom_range(
    const RangeBound& begin, const RangeBound& end, const DayLimits& limits) {
  constexpr std::chrono::milliseconds one_ms{1};
  const auto from = core::checked_time(begin.ms, one_ms, core::Time{});
  const auto to = core::checked_time(end.ms, one_ms, core::Time{});
  if (not from or not to) {
    return std::unexpected{CustomRangeError::out_of_bounds};
  }
  const auto range = core::TimeRange::make(*from, *to);
  if (not range) {
    return std::unexpected{CustomRangeError::empty_or_inverted};
  }
  // In a range the start is the earlier day: only it can be before the
  // history alone, and only the end after the last day alone.
  if (day_problem(begin.day, limits) == DayProblem::before_history) {
    return std::unexpected{CustomRangeError::before_history};
  }
  if (const auto problem = day_problem(end.day, limits)) {
    switch (*problem) {
      case DayProblem::before_history:
        break;  // not here: the start is before it then, too
      case DayProblem::after_today:
        return std::unexpected{CustomRangeError::after_today};
      case DayProblem::after_predictions:
        return std::unexpected{CustomRangeError::after_predictions};
    }
  }
  return core::Between{.range = *range};
}

std::optional<std::variant<RangeTooLong, DayProblem>> imported_range_problem(
    std::chrono::sys_days first, std::chrono::sys_days last,
    const DayLimits& limits) {
  using Problem = std::variant<RangeTooLong, DayProblem>;
  if (last - first >= max_imported_range) {
    return Problem{RangeTooLong{}};
  }
  const auto problem_on = [&limits](std::chrono::sys_days day) {
    return day_problem(day, limits).transform([](DayProblem problem) {
      return Problem{problem};
    });
  };
  const auto at_first = problem_on(first);
  return at_first ? at_first : problem_on(last);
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
            const auto* const menu =
                std::get_if<UsgsSeriesMenu>(&choice.series);
            if (menu == nullptr) {
              return SeriesFirst{.station = choice.station};
            }
            const auto chosen = menu->chosen_series();
            if (not chosen) {
              return core::QueryProblem{core::usgs::NotOffered::parameter};
            }
            return as_edited_request(core::make_request(
                choice.station, menu->site(),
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
