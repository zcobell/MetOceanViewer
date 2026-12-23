// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/units.hpp"
#include "mov/view/station_ref.hpp"

/// Which series share a value axis (docs/chart-design.md section 5.6, K7;
/// decision 88): those whose AxisKeys are equal. A pane has one value axis,
/// so the groups made here are the chart's panes.
///
/// Whatever makes two stations' series incomparable is in the key, together
/// with the station: a station datum, an unset datum, an unset unit. Such a
/// key equals only another of the same station, so equality alone is the
/// rule and no caller tests for a special case.
namespace mov::view {

/// The quantity has no datum: wind, a temperature, a residual.
struct NoDatum {
  friend constexpr bool operator==(NoDatum, NoDatum) = default;
};

/// A datum whose heights compare from one station to another
/// (core::comparable_across_stations).
struct CommonDatum {
  core::VerticalDatum datum;
  friend constexpr bool operator==(CommonDatum, CommonDatum) = default;
};

/// The station's own zero (STND).
struct StationDatum {
  StationRef station;
  friend bool operator==(const StationDatum&, const StationDatum&) = default;
};

/// The quantity can carry a datum (core::datum_applicable) and the series
/// names none. Nothing says a generic quantity needs no datum, so one
/// without a datum has this too.
struct UnsetDatum {
  StationRef station;
  friend bool operator==(const UnsetDatum&, const UnsetDatum&) = default;
};

/// The datum's part in an axis key.
using AxisDatum = std::variant<NoDatum, CommonDatum, StationDatum, UnsetDatum>;

/// The series names no unit.
struct UnsetUnit {
  StationRef station;
  friend bool operator==(const UnsetUnit&, const UnsetUnit&) = default;
};

/// The unit's part in an axis key.
using AxisUnit = std::variant<core::Unit, UnsetUnit>;

/// The value axis a series is drawn on; two series share a pane when theirs
/// are equal. Made only by axis_key, so it holds an axis quantity
/// (core::axis_quantity: never a prediction or a gust), a CommonDatum is
/// never STND, and a quantity that cannot carry a datum has NoDatum.
class AxisKey {
 public:
  [[nodiscard]] const core::QuantityId& quantity() const& noexcept {
    return f_.quantity;
  }
  const core::QuantityId& quantity() const&& = delete;
  [[nodiscard]] const AxisUnit& unit() const& noexcept { return f_.unit; }
  const AxisUnit& unit() const&& = delete;
  [[nodiscard]] const AxisDatum& datum() const& noexcept { return f_.datum; }
  const AxisDatum& datum() const&& = delete;

  friend bool operator==(const AxisKey&, const AxisKey&) = default;

 private:
  struct Fields {
    core::QuantityId quantity;
    AxisUnit unit;
    AxisDatum datum;
    friend bool operator==(const Fields&, const Fields&) = default;
  };

  explicit AxisKey(Fields f) noexcept : f_{std::move(f)} {}

  friend AxisKey axis_key(const core::SeriesMeta& meta,
                          const StationRef& owner);

  Fields f_;
};

/// The axis of a series of `owner`. Total.
///
/// It is at least as strict as io::assemble, which puts an export's series
/// in one variable: series of one quantity with equal keys never give a
/// QuantityConflict, DatumConflict or UnitConflict. The converse does not
/// hold. A table lets two stations share STND, an unset datum or an unset
/// unit, because each column is labelled with its own station, and it
/// converts a unit where the chart compares the units as displayed.
[[nodiscard]] AxisKey axis_key(const core::SeriesMeta& meta,
                               const StationRef& owner);

/// One pane: its value axis, and the series drawn on it as indices into the
/// grouped span, increasing and never empty.
struct AxisGroup {
  AxisKey key;
  std::vector<std::size_t> series;
  friend bool operator==(const AxisGroup&, const AxisGroup&) = default;
};

/// A stable group-by: one group per distinct key, in the order the keys
/// first appear, holding every index once (the Overlay panes). O(n g) for n
/// keys in g groups; a chart has tens of series at most, and a Unit and a
/// generic quantity have no order or hash to do better with.
[[nodiscard]] std::vector<AxisGroup> axis_groups(std::span<const AxisKey> keys);

/// A series of a compare member: whose it is and the axis it is drawn on.
struct MemberSeries {
  StationRef member;
  AxisKey key;
  friend bool operator==(const MemberSeries&, const MemberSeries&) = default;
};

/// The Stacked panes: axis_groups within each member, so two members never
/// share a pane. A member with one series, as every compare measure gives,
/// has one pane; one whose series need several axes has a pane for each.
[[nodiscard]] std::vector<AxisGroup> member_panes(
    std::span<const MemberSeries> series);

}  // namespace mov::view
