// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/view/coops_query.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/coops.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/provider/query_defaults.hpp"
#include "mov/core/station.hpp"
#include "mov/view/coops_product_menu.hpp"
#include "mov/view/edit_effect.hpp"

namespace mov::view {

namespace {

using Caps = core::Capabilities<core::provider::Coops>;

/// The row of `rows` whose projection is `value`.
template <class Row, class T, class Proj>
[[nodiscard]] std::optional<std::size_t> row_of(std::span<const Row> rows,
                                                const T& value, Proj proj) {
  const auto found = std::ranges::find(rows, value, proj);
  if (found == rows.end()) {
    return std::nullopt;
  }
  return static_cast<std::size_t>(found - rows.begin());
}

/// The edit of a row index into a menu of `size` rows.
EditEffect choose_row(std::size_t& chosen, std::size_t row,
                      std::size_t size) noexcept {
  if (row >= size) {
    return EditEffect::no_such_row;
  }
  if (row == chosen) {
    return EditEffect::unchanged;
  }
  chosen = row;
  return EditEffect::request_edited;
}

}  // namespace

std::optional<CoopsQuery> CoopsQuery::choose_in(
    core::StationId<core::provider::Coops> station, const Caps& caps,
    const std::optional<core::coops::ProductChoice>& product,
    const std::optional<core::coops::Datum>& datum) {
  std::vector<CoopsMenuRow> products = offered_rows(caps);
  std::vector<CoopsDatumRow> datums = served_datum_rows(caps);
  const auto product_row = [&](const core::coops::ProductChoice& p) {
    return row_of<CoopsMenuRow>(products, p, &CoopsMenuRow::choice);
  };
  const auto datum_row = [&](core::coops::Datum d) {
    return row_of<CoopsDatumRow>(datums, d, &CoopsDatumRow::datum);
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
  return CoopsQuery{std::move(station),  caps,
                    std::move(products), std::move(datums),
                    *chosen_product,     *chosen_datum};
}

CoopsQuery::CoopsQuery(core::StationId<core::provider::Coops> station,
                       Caps caps, std::vector<CoopsMenuRow> products,
                       std::vector<CoopsDatumRow> datums, std::size_t product,
                       std::size_t datum) noexcept
    : station_{std::move(station)},
      caps_{std::move(caps)},
      products_{std::move(products)},
      datums_{std::move(datums)},
      product_{product},
      datum_{datum} {}

std::optional<CoopsQuery> CoopsQuery::start(
    core::StationId<core::provider::Coops> station, const Caps& caps) {
  return choose_in(std::move(station), caps, std::nullopt, std::nullopt);
}

std::optional<CoopsQuery> CoopsQuery::relisted(const Caps& caps) const {
  return choose_in(station_, caps, product().choice, datum().datum);
}

bool CoopsQuery::datum_applies() const noexcept {
  const core::coops::ProductChoice& choice = product().choice;
  return std::holds_alternative<core::coops::ObservedLevel>(choice) or
         std::holds_alternative<core::coops::PredictedLevel>(choice) or
         std::holds_alternative<core::coops::ObservedVsPredicted>(choice);
}

EditEffect CoopsQuery::choose_product(std::size_t row) noexcept {
  return choose_row(product_, row, products_.size());
}

EditEffect CoopsQuery::choose_datum(std::size_t row) noexcept {
  return choose_row(datum_, row, datums_.size());
}

core::coops::Query CoopsQuery::query(const core::QueryRange& range) const {
  return core::coops::Query{
      .range = range, .product = product().choice, .datum = datum().datum};
}

}  // namespace mov::view
