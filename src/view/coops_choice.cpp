// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/coops_choice.hpp"

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/station.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/edit_effect.hpp"
#include "mov/view/menu_rows.hpp"

namespace mov::view {

namespace {

using Caps = core::Capabilities<core::provider::Coops>;

}  // namespace

std::optional<CoopsChoice> CoopsChoice::choose_in(
    core::StationId<core::provider::Coops> station, const Caps& caps,
    const std::optional<core::coops::ProductChoice>& product,
    const std::optional<core::coops::Datum>& datum) {
  std::vector<CoopsProductRow> products = offered_rows(caps);
  std::vector<CoopsDatumRow> datums = served_datum_rows(caps);
  const auto product_row = [&](const core::coops::ProductChoice& p) {
    return row_of(products, p, &CoopsProductRow::choice);
  };
  const auto datum_row = [&](core::coops::Datum d) {
    return row_of(datums, d, &CoopsDatumRow::datum);
  };
  const std::optional<std::size_t> chosen_product =
      product.and_then(product_row).or_else([&] {
        return core::coops::default_product(caps).and_then(product_row);
      });
  const std::optional<std::size_t> chosen_datum =
      datum.and_then(datum_row).or_else(
          [&] { return datum_row(core::coops::default_datum(caps)); });
  // The defaults are rows whenever the station offers a product:
  // default_product is a menu row (coops_product_menu holds every default)
  // offered at default_datum, a datum the station serves. So nullopt here
  // means `caps` offer nothing.
  if (not chosen_product or not chosen_datum) {
    return std::nullopt;
  }
  return CoopsChoice{std::move(station),  caps,
                     std::move(products), std::move(datums),
                     *chosen_product,     *chosen_datum};
}

CoopsChoice::CoopsChoice(core::StationId<core::provider::Coops> station,
                         Caps caps, std::vector<CoopsProductRow> products,
                         std::vector<CoopsDatumRow> datums, std::size_t product,
                         std::size_t datum) noexcept
    : station_{std::move(station)},
      caps_{caps},
      products_{std::move(products)},
      datums_{std::move(datums)},
      product_{product},
      datum_{datum} {}

std::optional<CoopsChoice> CoopsChoice::start(
    core::StationId<core::provider::Coops> station, const Caps& caps,
    const std::optional<core::coops::Datum>& datum) {
  return choose_in(std::move(station), caps, std::nullopt, datum);
}

std::optional<CoopsChoice> CoopsChoice::relisted(const Caps& caps) const {
  return choose_in(station_, caps, product().choice, datum().datum);
}

bool CoopsChoice::datum_applies() const noexcept {
  return core::coops::takes_datum(product().choice);
}

EditEffect CoopsChoice::choose_product(std::size_t row) noexcept {
  return choose_row(product_, row, products_.size(),
                    EditEffect::request_edited);
}

EditEffect CoopsChoice::choose_datum(std::size_t row) noexcept {
  return choose_row(datum_, row, datums_.size(),
                    datum_applies() ? EditEffect::request_edited
                                    : EditEffect::choice_changed);
}

core::coops::Query CoopsChoice::core_query(
    const core::QueryRange& range) const {
  return core::coops::Query{
      .range = range, .product = product().choice, .datum = datum().datum};
}

}  // namespace mov::view
