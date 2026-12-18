// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/station.hpp"
#include "mov/view/coops_product_menu.hpp"
#include "mov/view/edit_effect.hpp"

namespace mov::view {

/// The Query tab's choice for a CO-OPS station (docs/gui-design.md section
/// 4.7): the product and datum menus its capabilities offer, and one row
/// of each, chosen.
///
/// Invariant: both menus are non-empty, and each chosen row is one of its
/// menu's. Every product row is offered at every datum row (the datum
/// menu lists only datums the station serves, and core::offered asks the
/// product without its datum), so the query it makes is always one the
/// station offers: make_request can refuse it only for its range. Built
/// only by start and relisted; edited only by row.
class CoopsQuery {
 public:
  /// The choice a newly selected station starts at: core's default product
  /// and datum (core::coops::default_query): observed against predicted at
  /// 6 minutes for a gauge, its first met product or air gap for a met or
  /// air-gap station, predictions at 6 minutes for a prediction-only one;
  /// MLLW if served, else the next of core::coops::default_datum_order.
  /// nullopt when the station offers nothing (no catalog keeps such a
  /// station, decision 91).
  [[nodiscard]] static std::optional<CoopsQuery> start(
      core::StationId<core::provider::Coops> station,
      const core::Capabilities<core::provider::Coops>& caps);

  /// The same station's choice under `caps` (a refreshed catalog's): the
  /// menus `caps` offer, the chosen product and datum where they still
  /// offer them, else the defaults. nullopt when `caps` offer nothing.
  [[nodiscard]] std::optional<CoopsQuery> relisted(
      const core::Capabilities<core::provider::Coops>& caps) const;

  [[nodiscard]] const core::StationId<core::provider::Coops>& station()
      const& noexcept {
    return station_;
  }
  const core::StationId<core::provider::Coops>& station() const&& = delete;

  /// The capabilities the menus were built from (the catalog entry's).
  [[nodiscard]] const core::Capabilities<core::provider::Coops>& caps()
      const& noexcept {
    return caps_;
  }
  const core::Capabilities<core::provider::Coops>& caps() const&& = delete;

  [[nodiscard]] std::span<const CoopsMenuRow> product_rows() const& noexcept {
    return products_;
  }
  std::span<const CoopsMenuRow> product_rows() const&& = delete;
  [[nodiscard]] std::span<const CoopsDatumRow> datum_rows() const& noexcept {
    return datums_;
  }
  std::span<const CoopsDatumRow> datum_rows() const&& = delete;

  [[nodiscard]] std::size_t product_index() const noexcept { return product_; }
  [[nodiscard]] std::size_t datum_index() const noexcept { return datum_; }
  [[nodiscard]] const CoopsMenuRow& product() const& noexcept {
    return products_[product_];
  }
  const CoopsMenuRow& product() const&& = delete;
  [[nodiscard]] const CoopsDatumRow& datum() const& noexcept {
    return datums_[datum_];
  }
  const CoopsDatumRow& datum() const&& = delete;

  /// Whether the chosen product is water level, which the datum applies
  /// to. A met product or air gap has none; the chosen datum is kept for
  /// when water level is chosen again.
  [[nodiscard]] bool datum_applies() const noexcept;

  /// Chooses product row `row`: request_edited, unchanged, or no_such_row.
  EditEffect choose_product(std::size_t row) noexcept;
  /// Chooses datum row `row`: request_edited, unchanged, or no_such_row.
  /// A datum is a request edit even while it does not apply: the request
  /// compares equal then, and the fetch is not repeated (§4.2).
  EditEffect choose_datum(std::size_t row) noexcept;

  /// The core query of the choice over `range`.
  [[nodiscard]] core::coops::Query query(const core::QueryRange& range) const;

  friend bool operator==(const CoopsQuery&, const CoopsQuery&) = default;

 private:
  /// The menus of `caps` with `product` and `datum` chosen where the menus
  /// offer them, else core's defaults; nullopt when `caps` offer nothing.
  [[nodiscard]] static std::optional<CoopsQuery> choose_in(
      core::StationId<core::provider::Coops> station,
      const core::Capabilities<core::provider::Coops>& caps,
      const std::optional<core::coops::ProductChoice>& product,
      const std::optional<core::coops::Datum>& datum);

  CoopsQuery(core::StationId<core::provider::Coops> station,
             core::Capabilities<core::provider::Coops> caps,
             std::vector<CoopsMenuRow> products,
             std::vector<CoopsDatumRow> datums, std::size_t product,
             std::size_t datum) noexcept;

  core::StationId<core::provider::Coops> station_;
  core::Capabilities<core::provider::Coops> caps_;
  std::vector<CoopsMenuRow> products_;
  std::vector<CoopsDatumRow> datums_;
  std::size_t product_;
  std::size_t datum_;
};

}  // namespace mov::view
