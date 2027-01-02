// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/observed_choice.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/coops_choice.hpp"
#include "mov/view/menu_rows.hpp"
#include "mov/view/ndbc_column_menu.hpp"
#include "mov/view/query_state.hpp"

namespace mov::view {

namespace {

namespace usgs = core::usgs;
using core::provider::Coops;
using core::provider::Ndbc;
using core::provider::Usgs;

/// The products that `caps` offer for `series`, in the table's order.
[[nodiscard]] std::vector<core::coops::ProductChoice> coops_products_for(
    const core::Capabilities<Coops>& caps, const GaugeSeries& series) {
  return core::filter_map(coops_observed_table, [&](const CoopsObservedRow& r) {
    return r.series == series and core::offered(caps, r.product).has_value()
               ? std::optional{r.product}
               : std::nullopt;
  });
}

/// The series of observed levels that a product has.
[[nodiscard]] std::optional<core::coops::Observed> levels_of(
    const core::coops::ProductChoice& product) {
  using Out = std::optional<core::coops::Observed>;
  return std::visit(
      core::Overloaded{
          [](core::coops::ObservedLevel o) -> Out { return o.series; },
          [](core::coops::ObservedVsPredicted p) -> Out {
            return core::coops::observed(p.grid);
          },
          [](const auto& /*other*/) -> Out { return std::nullopt; }},
      product);
}

struct ChosenDatum {
  core::coops::Datum datum;
  DatumBy by;
};

/// `datum` as CO-OPS names it, where the station has it.
[[nodiscard]] std::optional<core::coops::Datum> served(
    const core::Capabilities<Coops>& caps, RunDatum datum) {
  return core::coops::from_vertical(datum.value())
      .and_then([&caps](core::coops::Datum named) {
        return core::serves(caps, named) ? std::optional{named} : std::nullopt;
      });
}

[[nodiscard]] ChosenDatum datum_for(const core::Capabilities<Coops>& caps,
                                    const WantedDatum& wanted) {
  if (wanted.picked and core::serves(caps, *wanted.picked)) {
    return {.datum = *wanted.picked, .by = DatumBy::user};
  }
  return core::find_map(wanted.runs,
                        [&caps](RunDatum datum) { return served(caps, datum); })
      .transform([](core::coops::Datum datum) {
        return ChosenDatum{.datum = datum, .by = DatumBy::follows_run};
      })
      .value_or(ChosenDatum{.datum = core::coops::default_datum(caps),
                            .by = DatumBy::by_default});
}

/// What a parameter measures, if it is `series` and the station catalog
/// lists it.
[[nodiscard]] std::optional<usgs::QuantityMapping> mapping_to(
    const GaugeSeries& series, const usgs::ParameterCode& parameter) {
  const std::optional<usgs::QuantityMapping> mapping =
      usgs::registry_quantity(parameter);
  const bool listed =
      mapping and GaugeSeries{mapping->quantity} == series and
      std::ranges::contains(usgs::default_parameter_order, parameter);
  return listed ? mapping : std::nullopt;
}

/// The days of a series of the catalog, without the last where it reports
/// still.
[[nodiscard]] core::ValidRange days_of(const usgs::SeriesInfo& series,
                                       core::Time listed) {
  const std::chrono::sys_days oldest =
      std::chrono::floor<std::chrono::days>(listed) - core::usgs_current_within;
  const core::ValidRange& days = series.validity;
  return days.last() and *days.last() >= oldest
             ? core::ValidRange::make(
                   {.first = days.first(), .last = std::nullopt})
                   .value()
             : days;
}

[[nodiscard]] bool meets(const core::ValidRange& days, const TimeAsked& time) {
  return not time.range or usgs::sub_range(days, *time.range).has_value();
}

/// How long lies between `days` and `range`; zero where they meet.
[[nodiscard]] core::Time::duration apart(const core::ValidRange& days,
                                         const core::TimeRange& range) {
  constexpr auto none = core::Time::duration::zero();
  return std::max({none, days.first() ? *days.first() - range.end() : none,
                   days.last() ? range.begin() - *days.last() : none});
}

/// A series of a site that measures what is asked for, and its datum.
struct UsgsObserved {
  usgs::ByParameter series;
  std::optional<core::VerticalDatum> datum;
};

/// The series of a site that measure `wanted` and have data at `time`, one of
/// each parameter: of its sublocations the one whose data reach latest.
[[nodiscard]] std::vector<UsgsObserved> usgs_series_for(
    const core::Capabilities<Usgs>& caps, const GaugeSeries& wanted,
    const TimeAsked& time) {
  const auto has_then = [&](const usgs::SeriesKey& key) {
    return std::ranges::any_of(
        caps.series.epochs(key), [&time](const usgs::SeriesInfo& epoch) {
          return meets(days_of(epoch, time.listed), time);
        });
  };
  return core::filter_map(
      usgs::default_parameter_order,
      [&](const usgs::ParameterCode& parameter) -> std::optional<UsgsObserved> {
        const auto mapping = mapping_to(wanted, parameter);
        if (not mapping) {
          return std::nullopt;
        }
        const std::vector<usgs::SeriesKey> keys = usgs::keys_by_reach(
            caps.series, parameter, usgs::StatisticId::instantaneous());
        const auto key = std::ranges::find_if(keys, has_then);
        return key != keys.end()
                   ? std::optional{UsgsObserved{
                         .series = {.parameter = key->parameter,
                                    .sublocation = key->sublocation},
                         .datum = mapping->datum}}
                   : std::nullopt;
      });
}

/// The one of `series` that is on `datum`; null without one.
[[nodiscard]] const UsgsObserved* on_datum(
    const std::vector<UsgsObserved>& series, RunDatum datum) {
  const auto found = std::ranges::find(series, std::optional{datum.value()},
                                       &UsgsObserved::datum);
  return found != series.end() ? &*found : nullptr;
}

[[nodiscard]] MemberChoice level_alone(const MemberChoice& choice) {
  const auto* const coops = std::get_if<CoopsChoice>(&choice);
  if (coops == nullptr) {
    return choice;
  }
  CoopsWish wish = coops->wish();
  const auto* const both =
      std::get_if<core::coops::ObservedVsPredicted>(&wish.product);
  if (both == nullptr) {
    return choice;
  }
  wish.product =
      core::coops::ObservedLevel{.series = core::coops::observed(both->grid)};
  return CoopsChoice::wished(coops->station(), coops->caps(), wish)
      .transform(
          [](CoopsChoice alone) { return MemberChoice{std::move(alone)}; })
      .value_or(choice);
}

}  // namespace

ObservedChoice measured_alone(const ObservedChoice& choice) {
  return {.first = level_alone(choice.first),
          .if_none = choice.if_none.transform(
              [](const MemberChoice& then) { return level_alone(then); })};
}

Offer ObservedOf<Coops>::offer(const core::Capabilities<Coops>& caps,
                               const GaugeSeries& series,
                               const TimeAsked& /*time*/) {
  return std::ranges::any_of(
             coops_observed_table,
             [&](const CoopsObservedRow& row) {
               return row.series == series and
                      core::offered(caps, row.product).has_value();
             })
             ? Offer{Offered{}}
             : Offer{NotOffered{}};
}

bool ObservedOf<Coops>::has_datum(const core::Capabilities<Coops>& caps,
                                  const GaugeSeries& series,
                                  const TimeAsked& /*time*/, RunDatum datum) {
  const auto* const measured = std::get_if<core::Quantity>(&series);
  return (measured == nullptr or core::datum_applicable(*measured)) and
         served(caps, datum).has_value();
}

std::optional<ObservedChoice> ObservedOf<Coops>::choice(
    const io::CatalogEntry<Coops>& gauge, const GaugeSeries& series,
    const TimeAsked& /*time*/, const WantedDatum& wanted) {
  const std::vector<core::coops::ProductChoice> products =
      coops_products_for(gauge.caps, series);
  if (products.empty()) {
    return std::nullopt;
  }
  const ChosenDatum datum = datum_for(gauge.caps, wanted);
  const auto asking = [&](const core::coops::ProductChoice& product) {
    return CoopsChoice::wished(gauge.station.id, gauge.caps,
                               CoopsWish{.product = product,
                                         .datum = datum.datum,
                                         .datum_by = datum.by})
        .transform(
            [](CoopsChoice choice) { return MemberChoice{std::move(choice)}; });
  };
  const auto hourly =
      levels_of(products.front()) == core::coops::Observed::six_minute
          ? std::ranges::find(products,
                              std::optional{core::coops::Observed::hourly},
                              levels_of)
          : products.end();
  return asking(products.front()).transform([&](MemberChoice first) {
    return ObservedChoice{
        .first = std::move(first),
        .if_none = hourly != products.end() ? asking(*hourly) : std::nullopt};
  });
}

Offer ObservedOf<Usgs>::offer(const core::Capabilities<Usgs>& caps,
                              const GaugeSeries& series,
                              const TimeAsked& time) {
  const std::vector<core::ValidRange> days = core::filter_map(
      caps.series.items(),
      [&](const usgs::SeriesInfo& s) -> std::optional<core::ValidRange> {
        return s.primary and
                       s.statistic == usgs::StatisticId::instantaneous() and
                       mapping_to(series, s.parameter)
                   ? std::optional{days_of(s, time.listed)}
                   : std::nullopt;
      });
  if (days.empty()) {
    return NotOffered{};
  }
  if (not time.range or
      std::ranges::any_of(days, [&time](const core::ValidRange& of) {
        return meets(of, time);
      })) {
    return Offered{};
  }
  const auto from_then = [&range = *time.range](const core::ValidRange& of) {
    return apart(of, range);
  };
  return NotThen{.days = *std::ranges::min_element(days, {}, from_then)};
}

bool ObservedOf<Usgs>::has_datum(const core::Capabilities<Usgs>& caps,
                                 const GaugeSeries& series,
                                 const TimeAsked& time, RunDatum datum) {
  return on_datum(usgs_series_for(caps, series, time), datum) != nullptr;
}

std::optional<ObservedChoice> ObservedOf<Usgs>::choice(
    const io::CatalogEntry<Usgs>& gauge, const GaugeSeries& series,
    const TimeAsked& time, const WantedDatum& wanted) {
  const std::vector<UsgsObserved> then =
      usgs_series_for(gauge.caps, series, time);
  const std::vector<UsgsObserved> all =
      not then.empty()
          ? then
          : usgs_series_for(gauge.caps, series,
                            {.range = std::nullopt, .listed = time.listed});
  if (all.empty()) {
    return std::nullopt;
  }
  const auto asking = [&gauge](const UsgsObserved& of, DatumBy by) {
    return ObservedChoice{
        .first = UsgsChoice{.station = gauge.station.id,
                            .series = UsgsPending{.wish = of.series},
                            .datum_by = by}};
  };
  return core::find_map(wanted.runs,
                        [&](RunDatum datum) -> std::optional<ObservedChoice> {
                          const UsgsObserved* const on = on_datum(all, datum);
                          return on != nullptr ? std::optional{asking(
                                                     *on, DatumBy::follows_run)}
                                               : std::nullopt;
                        })
      .value_or(asking(all.front(), DatumBy::by_default));
}

Offer ObservedOf<Ndbc>::offer(const core::Capabilities<Ndbc>& /*caps*/,
                              const GaugeSeries& series,
                              const TimeAsked& /*time*/) {
  return has(series) ? Offer{Offered{}} : Offer{NotOffered{}};
}

bool ObservedOf<Ndbc>::has_datum(const core::Capabilities<Ndbc>& /*caps*/,
                                 const GaugeSeries& series,
                                 const TimeAsked& /*time*/, RunDatum datum) {
  return series == GaugeSeries{core::Quantity::water_level} and
         datum.value() == core::VerticalDatum::mllw;
}

std::optional<ObservedChoice> ObservedOf<Ndbc>::choice(
    const io::CatalogEntry<Ndbc>& gauge, const GaugeSeries& series,
    const TimeAsked& /*time*/, const WantedDatum& /*wanted*/) {
  const auto* const measured = std::get_if<core::Quantity>(&series);
  if (measured == nullptr) {
    return std::nullopt;
  }
  return row_of(ndbc_column_menu, *measured, &NdbcColumnRow::quantity)
      .transform([&gauge](std::size_t row) {
        return ObservedChoice{
            .first = NdbcChoice{.station = gauge.station.id,
                                .column = ndbc_column_menu[row].column}};
      });
}

}  // namespace mov::view
