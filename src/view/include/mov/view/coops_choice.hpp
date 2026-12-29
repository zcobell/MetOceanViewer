// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "mov/core/provider/capabilities.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/required.hpp"
#include "mov/core/station.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/edit_effect.hpp"

namespace mov::view {

/// Who chose a station's datum. It says nothing of what is asked: two choices
/// that differ in it alone ask the same.
enum class DatumBy : std::uint8_t {
  by_default,   ///< nobody: the station's default
  follows_run,  ///< a model run it is compared with (decision 133)
  user,
};

/// The user chose a row, with `effect`, so that the datum is theirs now, also
/// where the row was chosen already (choice_changed). What the edit did.
constexpr EditEffect chosen_by_user(DatumBy& by, EditEffect effect) noexcept {
  if (effect == EditEffect::no_such_row) {
    return effect;
  }
  const bool confirmed = std::exchange(by, DatumBy::user) != DatumBy::user;
  return effect == EditEffect::unchanged and confirmed
             ? EditEffect::choice_changed
             : effect;
}

/// What a CO-OPS choice picks, without the menus it was picked from. A station
/// that has no menus yet, or none any more, keeps it (CoopsUnlisted), and a
/// session stores it.
struct CoopsWish {
  core::coops::ProductChoice product;
  /// Kept while the product takes none (CoopsChoice::choose_datum).
  core::coops::Datum datum;
  core::Required<DatumBy> datum_by;
  friend bool operator==(const CoopsWish&, const CoopsWish&) = default;
};

/// The query's choice for a CO-OPS station (docs/gui-design.md section
/// 4.7): the product and datum menus its capabilities offer, and one row
/// of each, chosen.
///
/// Invariant: both menus are non-empty, and each chosen row is one of its
/// menu's. Every product row is offered at every datum row (the datum
/// menu lists only datums the station serves, and core::offered asks the
/// product without its datum), so the query it makes is always one the
/// station offers: make_request can refuse it only for its range. Built
/// only by start, wished and relisted; edited only by row. A moved-from choice
/// is valid but unspecified (its menus may be empty): only assign to it or
/// destroy it.
class CoopsChoice {
 public:
  /// The choice a newly selected station starts at: core's default product
  /// and datum (core::coops::default_query): observed against predicted at
  /// 6 minutes for a gauge, its first met product or air gap for a met or
  /// air-gap station, predictions at 6 minutes for a prediction-only one;
  /// `datum` if served (the user's pick at an earlier station), else MSL,
  /// else the next of core::coops::default_datum_order.
  /// nullopt when the station offers nothing (no catalog keeps such a
  /// station, decision 91).
  [[nodiscard]] static std::optional<CoopsChoice> start(
      core::StationId<core::provider::Coops> station,
      const core::Capabilities<core::provider::Coops>& caps,
      const std::optional<core::coops::Datum>& datum = std::nullopt);

  /// The choice that `wish` asks for: its product and its datum, each where
  /// `caps` offer it, else the default. nullopt when they offer nothing.
  [[nodiscard]] static std::optional<CoopsChoice> wished(
      core::StationId<core::provider::Coops> station,
      const core::Capabilities<core::provider::Coops>& caps,
      const CoopsWish& wish);

  /// The same station's choice under `caps` (a refreshed catalog's): its own
  /// wish() there.
  [[nodiscard]] std::optional<CoopsChoice> relisted(
      const core::Capabilities<core::provider::Coops>& caps) const;

  [[nodiscard]] const core::StationId<core::provider::Coops>& station()
      const& noexcept {
    return station_;
  }
  [[nodiscard]] const core::StationId<core::provider::Coops>& station()
      const&& = delete;

  /// The capabilities the menus were built from (the catalog entry's).
  [[nodiscard]] const core::Capabilities<core::provider::Coops>& caps()
      const& noexcept {
    return caps_;
  }
  [[nodiscard]] const core::Capabilities<core::provider::Coops>& caps()
      const&& = delete;

  [[nodiscard]] std::span<const CoopsProductRow> product_rows()
      const& noexcept {
    return products_;
  }
  [[nodiscard]] std::span<const CoopsProductRow> product_rows() const&& =
      delete;
  [[nodiscard]] std::span<const CoopsDatumRow> datum_rows() const& noexcept {
    return datums_;
  }
  [[nodiscard]] std::span<const CoopsDatumRow> datum_rows() const&& = delete;

  [[nodiscard]] std::size_t product_index() const noexcept { return product_; }
  [[nodiscard]] std::size_t datum_index() const noexcept { return datum_; }
  [[nodiscard]] const CoopsProductRow& product() const& noexcept {
    return products_[product_];
  }
  [[nodiscard]] const CoopsProductRow& product() const&& = delete;
  [[nodiscard]] const CoopsDatumRow& datum() const& noexcept {
    return datums_[datum_];
  }
  [[nodiscard]] const CoopsDatumRow& datum() const&& = delete;

  [[nodiscard]] DatumBy datum_by() const noexcept { return datum_by_; }

  /// What it picks, for wherever its menus are not.
  [[nodiscard]] CoopsWish wish() const;

  /// Whether the chosen product takes the datum (core::coops::takes_datum:
  /// water level). A met product or air gap has none; the chosen datum is
  /// kept for when water level is chosen again.
  [[nodiscard]] bool datum_applies() const noexcept;

  /// Chooses product row `row`: request_edited, unchanged, or no_such_row.
  EditEffect choose_product(std::size_t row) noexcept;
  /// Chooses datum row `row` for the user: request_edited, unchanged, or
  /// no_such_row; choice_changed while the product takes no datum (the
  /// request it makes cannot change; the datum is kept for water level), and
  /// when the datum was there already but not by the user's choice.
  EditEffect choose_datum(std::size_t row) noexcept;

  /// The core query of the choice over `range`.
  [[nodiscard]] core::coops::Query core_query(
      const core::QueryRange& range) const;

  friend bool operator==(const CoopsChoice&, const CoopsChoice&) = default;

 private:
  /// The menus of `caps` with `product` and `datum` (which `datum_by` chose)
  /// where the menus offer them, else core's defaults; nullopt when `caps`
  /// offer nothing.
  [[nodiscard]] static std::optional<CoopsChoice> choose_in(
      core::StationId<core::provider::Coops> station,
      const core::Capabilities<core::provider::Coops>& caps,
      const std::optional<core::coops::ProductChoice>& product,
      const std::optional<core::coops::Datum>& datum, DatumBy datum_by);

  /// The rows chosen, and who chose the datum.
  struct Chosen {
    std::size_t product;
    std::size_t datum;
    DatumBy datum_by;
  };
  CoopsChoice(core::StationId<core::provider::Coops> station,
              core::Capabilities<core::provider::Coops> caps,
              std::vector<CoopsProductRow> products,
              std::vector<CoopsDatumRow> datums, Chosen chosen) noexcept;

  core::StationId<core::provider::Coops> station_;
  core::Capabilities<core::provider::Coops> caps_;
  std::vector<CoopsProductRow> products_;
  std::vector<CoopsDatumRow> datums_;
  std::size_t product_;
  std::size_t datum_;
  DatumBy datum_by_;
};

}  // namespace mov::view
