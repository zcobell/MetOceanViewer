// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/observed_choice.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/core/filter_map.hpp"
#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/provider/usgs.hpp"
#include "mov/core/quantity.hpp"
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

/// The product that `caps` offer for `quantity`, the first of the table.
[[nodiscard]] std::optional<core::coops::ProductChoice> coops_product_for(
    const core::Capabilities<Coops>& caps, core::Quantity quantity) {
  const auto row = std::ranges::find_if(
      coops_observed_table, [&](const CoopsObservedRow& r) {
        return r.quantity == quantity and
               core::offered(caps, r.product).has_value();
      });
  return row != coops_observed_table.end() ? std::optional{row->product}
                                           : std::nullopt;
}

struct ChosenDatum {
  core::coops::Datum datum;
  DatumBy by;
};

[[nodiscard]] ChosenDatum datum_for(const core::Capabilities<Coops>& caps,
                                    const WantedDatum& wanted) {
  const auto if_served = [&caps](DatumBy by) {
    return [&caps, by](core::coops::Datum datum) {
      return core::serves(caps, datum)
                 ? std::optional{ChosenDatum{.datum = datum, .by = by}}
                 : std::nullopt;
    };
  };
  return wanted.picked.and_then(if_served(DatumBy::user))
      .or_else([&] {
        return wanted.run.and_then(core::coops::from_vertical)
            .and_then(if_served(DatumBy::follows_run));
      })
      .value_or(ChosenDatum{.datum = core::coops::default_datum(caps),
                            .by = DatumBy::by_default});
}

/// A series of a site that measures the quantity, and its datum.
struct UsgsObserved {
  usgs::ByParameter series;
  std::optional<core::VerticalDatum> datum;
};

/// What `parameter` is of `quantity` at a site, when the catalog lists it.
[[nodiscard]] std::optional<UsgsObserved> usgs_series_of(
    const core::Capabilities<Usgs>& caps, core::Quantity quantity,
    const usgs::ParameterCode& parameter) {
  const auto mapping = usgs::registry_quantity(parameter);
  if (not mapping or mapping->quantity != quantity) {
    return std::nullopt;
  }
  return usgs::map_default(caps.series, parameter,
                           usgs::StatisticId::instantaneous())
      .transform([&](const usgs::SeriesKey& key) {
        return UsgsObserved{.series = {.parameter = key.parameter,
                                       .sublocation = key.sublocation},
                            .datum = mapping->datum};
      });
}

}  // namespace

Offer ObservedOf<Coops>::offer(const core::Capabilities<Coops>& caps,
                               core::Quantity quantity) {
  return coops_product_for(caps, quantity) ? Offer::yes : Offer::no;
}

std::optional<MemberChoice> ObservedOf<Coops>::choice(
    const io::CatalogEntry<Coops>& gauge, core::Quantity quantity,
    const WantedDatum& wanted) {
  return coops_product_for(gauge.caps, quantity)
      .and_then([&](const core::coops::ProductChoice& product) {
        const ChosenDatum datum = datum_for(gauge.caps, wanted);
        return CoopsChoice::wished(gauge.station.id, gauge.caps,
                                   CoopsWish{.product = product,
                                             .datum = datum.datum,
                                             .datum_by = datum.by});
      })
      .transform(
          [](CoopsChoice choice) { return MemberChoice{std::move(choice)}; });
}

Offer ObservedOf<Usgs>::offer(const core::Capabilities<Usgs>& caps,
                              core::Quantity quantity) {
  return std::ranges::any_of(
             usgs::default_parameter_order,
             [&](const usgs::ParameterCode& parameter) {
               return usgs_series_of(caps, quantity, parameter).has_value();
             })
             ? Offer::yes
             : Offer::no;
}

std::optional<MemberChoice> ObservedOf<Usgs>::choice(
    const io::CatalogEntry<Usgs>& gauge, core::Quantity quantity,
    const WantedDatum& wanted) {
  const std::vector<UsgsObserved> offered = core::filter_map(
      usgs::default_parameter_order, [&](const usgs::ParameterCode& parameter) {
        return usgs_series_of(gauge.caps, quantity, parameter);
      });
  if (offered.empty()) {
    return std::nullopt;
  }
  const auto of_run =
      wanted.run ? std::ranges::find(offered, wanted.run, &UsgsObserved::datum)
                 : offered.end();
  const bool follows = of_run != offered.end();
  return UsgsChoice{
      .station = gauge.station.id,
      .series = UsgsPending{.wish = follows ? of_run->series
                                            : offered.front().series},
      .datum_by = follows ? DatumBy::follows_run : DatumBy::by_default};
}

Offer ObservedOf<Ndbc>::offer(const core::Capabilities<Ndbc>& /*caps*/,
                              core::Quantity quantity) {
  return has(quantity) ? Offer::maybe : Offer::no;
}

std::optional<MemberChoice> ObservedOf<Ndbc>::choice(
    const io::CatalogEntry<Ndbc>& gauge, core::Quantity quantity,
    const WantedDatum& /*wanted*/) {
  return row_of(ndbc_column_menu, quantity, &NdbcColumnRow::quantity)
      .transform([&gauge](std::size_t row) {
        return MemberChoice{NdbcChoice{.station = gauge.station.id,
                                       .column = ndbc_column_menu[row].column}};
      });
}

}  // namespace mov::view
