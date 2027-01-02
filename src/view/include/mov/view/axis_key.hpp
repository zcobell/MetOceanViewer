// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/provider/gauge.hpp"
#include "mov/core/provider/networks.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/type_list.hpp"
#include "mov/core/units.hpp"
#include "mov/io/station_catalog.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/station_ref.hpp"

/// Which series share a value axis (docs/chart-design.md section 5.6, K7;
/// decision 88): those whose AxisKeys are equal. A pane has one value axis,
/// so the groups made here are the chart's panes.
///
/// Whatever makes two series incomparable is in the key, together with what
/// they must have in common: the station for a station datum, the source for an
/// unset datum or unit. Such a key equals only another of the same one, so
/// equality alone is the rule and no caller tests for a special case.
namespace mov::view {

/// Whose silence it is when a series names no unit or no datum. A file has one
/// column for all its stations, so what it does not say of one it does not say
/// of the others, and their values were written alike: the layer. A network's
/// stations are answers of their own: the station.
using AxisSource = core::apply_types<
    core::append_types<core::map_types<core::AppNetworks, CatalogRef>, LayerId>,
    std::variant>;

/// The quantity has no datum: wind, a residual, a USGS turbidity.
struct NoDatum {
  friend constexpr bool operator==(NoDatum, NoDatum) = default;
};

/// A datum whose heights compare from one station to another
/// (core::comparable_across_stations).
struct CommonDatum {
  core::VerticalDatum datum;
  friend constexpr bool operator==(CommonDatum, CommonDatum) = default;
};

/// A datum that means something at its own station only: STND, its zero, or CD,
/// chart datum there. Two of them at one station are two surfaces, and so are
/// two zeros.
struct StationDatum {
  core::VerticalDatum datum;
  StationRef station;
  /// Which zero, where the station can have several (a plain gauge); nullopt
  /// of a network whose stations have one each.
  std::optional<core::gauge::Surface> surface;
  friend bool operator==(const StationDatum&, const StationDatum&) = default;
};

/// The quantity can carry a datum (core::datum_applicable) and the series
/// names none. A generic quantity can, unless it is known to have none.
struct UnsetDatum {
  AxisSource source;
  friend bool operator==(const UnsetDatum&, const UnsetDatum&) = default;
};

/// The datum's part in an axis key.
using AxisDatum = std::variant<NoDatum, CommonDatum, StationDatum, UnsetDatum>;

/// The series names no unit.
struct UnsetUnit {
  AxisSource source;
  friend bool operator==(const UnsetUnit&, const UnsetUnit&) = default;
};

/// The unit's part in an axis key.
using AxisUnit = std::variant<core::Unit, UnsetUnit>;

/// The value axis a series is drawn on; two series share a pane when theirs
/// are equal. Made only by axis_key, so it holds an axis quantity
/// (core::axis_quantity: never a prediction or a gust), a CommonDatum is
/// never STND or CD, and a quantity that cannot carry a datum has NoDatum.
class AxisKey {
 public:
  // Copied out of line (axis_key.cpp): inlined into the copy of a vector of
  // panes, GCC 14 loses track of which alternative of the nested variants is
  // alive when a string's copy throws, and reports a read of the one that is
  // not (-Wmaybe-uninitialized, a false alarm, at -O3).
  AxisKey(const AxisKey& other);
  AxisKey& operator=(const AxisKey& other);
  AxisKey(AxisKey&&) noexcept = default;
  AxisKey& operator=(AxisKey&&) noexcept = default;
  ~AxisKey() = default;

  [[nodiscard]] const core::QuantityId& quantity() const& noexcept {
    return f_.quantity;
  }
  [[nodiscard]] const core::QuantityId& quantity() const&& = delete;
  [[nodiscard]] const AxisUnit& unit() const& noexcept { return f_.unit; }
  [[nodiscard]] const AxisUnit& unit() const&& = delete;
  [[nodiscard]] const AxisDatum& datum() const& noexcept { return f_.datum; }
  [[nodiscard]] const AxisDatum& datum() const&& = delete;

  friend bool operator==(const AxisKey&, const AxisKey&) = default;

 private:
  struct Fields {
    core::QuantityId quantity;
    AxisUnit unit;
    AxisDatum datum;
    friend bool operator==(const Fields&, const Fields&) = default;
  };

  explicit AxisKey(Fields f) noexcept : f_{std::move(f)} {}

  friend AxisKey axis_key(const core::SeriesMeta& meta, const StationRef& owner,
                          const std::optional<core::gauge::Surface>& surface);

  Fields f_;
};

/// The axis of a series of `owner`, measured from `surface` (StationDatum)
/// while it is on a station's datum. Total.
///
/// It is at least as strict as io::assemble, which puts an export's series
/// in one variable: series of one token with equal keys never give a
/// QuantityConflict, DatumConflict or UnitConflict, with one exception: two
/// generic series that differ in their labels alone share an axis, where a
/// table, which has one label for both, refuses them. The converse does not
/// hold. A table lets any two stations share STND, an unset datum or an unset
/// unit, because each column is labeled with its own station, and it
/// converts a unit where the chart compares the units as displayed.
[[nodiscard]] AxisKey axis_key(
    const core::SeriesMeta& meta, const StationRef& owner,
    const std::optional<core::gauge::Surface>& surface);

/// One pane: its value axis, and the series drawn on it.
struct AxisGroup {
  /// It names a registry quantity; a generic one ("usgs_63680") says little
  /// to a reader, so its pane takes its title from its first series' label.
  AxisKey key;
  /// Indices into the grouped span (the chart's whole content, hidden series
  /// included: see shown_groups), increasing and never empty.
  std::vector<std::size_t> series;
  friend bool operator==(const AxisGroup&, const AxisGroup&) = default;
};

/// A stable group-by: one group per distinct key, in the order the keys
/// first appear, holding every index once (the Overlay panes). O(n g)
/// comparisons for n keys in g groups; a chart has tens of series at most.
[[nodiscard]] std::vector<AxisGroup> axis_groups(std::span<const AxisKey> keys);

/// A compare member's series: whose it is and the axis it is drawn on, both
/// from one owner, so a series is never put on another station's axis.
class MemberAxis {
 public:
  MemberAxis(const core::SeriesMeta& meta, StationRef member,
             const std::optional<core::gauge::Surface>& surface)
      : key_{axis_key(meta, member, surface)}, member_{std::move(member)} {}

  [[nodiscard]] const StationRef& member() const& noexcept { return member_; }
  [[nodiscard]] const StationRef& member() const&& = delete;
  [[nodiscard]] const AxisKey& key() const& noexcept { return key_; }
  [[nodiscard]] const AxisKey& key() const&& = delete;

  friend bool operator==(const MemberAxis&, const MemberAxis&) = default;

 private:
  AxisKey key_;
  StationRef member_;
};

/// The Stacked panes: axis_groups within each member, the members in the
/// order they first appear. Two members never share a pane, and a member's
/// panes are adjacent even when its series are not. A member with one
/// series, as every compare measure gives, has one pane; one whose series
/// need several axes has a pane for each.
[[nodiscard]] std::vector<AxisGroup> member_panes(
    std::span<const MemberAxis> series);

/// The groups with a shown series, in their order; a group that stays keeps
/// its hidden series. Group the chart's whole content and drop panes here,
/// never the other way round: the indices of a group made from the shown
/// series alone would not be the content's. Precondition: `visible` has an
/// element for every index in `groups`.
[[nodiscard]] std::vector<AxisGroup> shown_groups(
    std::vector<AxisGroup> groups, const std::vector<bool>& visible);

}  // namespace mov::view
