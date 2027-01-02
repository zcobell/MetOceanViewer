// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>

#include "mov/core/ascii.hpp"
#include "mov/core/detail/numeric.hpp"
#include "mov/core/enum_set.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/required.hpp"
#include "mov/core/units.hpp"

namespace mov::core {

/// A vertical datum. Files name it by its token (to_string), and this list is
/// the authority on the tokens. A new one goes last: the order is that of
/// sets, of the files' members and of a DatumTable's choice of pivot.
enum class VerticalDatum : std::uint8_t {
  mhhw,
  mhw,
  mtl,
  msl,
  mlw,
  mllw,
  navd88,
  ngvd29,
  igld85,
  /// A station's own local zero, whatever its agency calls it: the CO-OPS
  /// station datum, a USGS gage datum, the "station/gauge datum" of SN 10.2.
  /// It means something only together with its station: heights against the
  /// STND of two stations are not comparable, and a DatumTable is one
  /// station's.
  stnd,
  /// Highest and lowest astronomical tide, diurnal tide level.
  hat,
  lat,
  dtl,
  /// Ordnance Datum Newlyn, the national datum of Great Britain.
  odn,
  /// Normalhöhennull, Germany's datum, and Normalnull, the one before it. They
  /// differ by centimeters that vary with the place, so one is never taken for
  /// the other.
  nhn,
  nn,
  /// Norway's Normal Null 2000.
  nn2000,
  /// Chart datum, as the agency that gives the heights defines it. Each has
  /// its own, and another at each port.
  cd,
  /// Australian Height Datum.
  ahd,
  /// Tokyo Peil, the mean sea level of Tokyo Bay: Japan's height datum.
  tp,
  /// Canadian Geodetic Vertical Datum of 1928 and of 2013. They differ by
  /// decimeters that vary with the place.
  cgvd28,
  cgvd2013
};

namespace detail {

/// Where a datum is the same kind of surface.
enum class SameSurface : std::uint8_t { everywhere, at_one_station };

struct DatumInfo {
  VerticalDatum datum;
  std::string_view token;
  std::string_view label;
  Required<SameSurface> same;
};

// One row per enumerator, in enumerator order (checked below). The datums of
// the United States and the tidal levels are known to their users by the
// token, which is their label too.
inline constexpr std::array datum_table{
    DatumInfo{.datum = VerticalDatum::mhhw,
              .token = "MHHW",
              .label = "MHHW",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::mhw,
              .token = "MHW",
              .label = "MHW",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::mtl,
              .token = "MTL",
              .label = "MTL",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::msl,
              .token = "MSL",
              .label = "MSL",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::mlw,
              .token = "MLW",
              .label = "MLW",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::mllw,
              .token = "MLLW",
              .label = "MLLW",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::navd88,
              .token = "NAVD88",
              .label = "NAVD88",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::ngvd29,
              .token = "NGVD29",
              .label = "NGVD29",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::igld85,
              .token = "IGLD85",
              .label = "IGLD85",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::stnd,
              .token = "STND",
              .label = "STND",
              .same = SameSurface::at_one_station},
    DatumInfo{.datum = VerticalDatum::hat,
              .token = "HAT",
              .label = "HAT",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::lat,
              .token = "LAT",
              .label = "LAT",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::dtl,
              .token = "DTL",
              .label = "DTL",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::odn,
              .token = "ODN",
              .label = "Ordnance Datum (Newlyn)",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::nhn,
              .token = "NHN",
              .label = "Normalhöhennull (NHN)",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::nn,
              .token = "NN",
              .label = "Normalnull (NN)",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::nn2000,
              .token = "NN2000",
              .label = "Norway 2000 (NN2000)",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::cd,
              .token = "CD",
              .label = "Chart datum",
              .same = SameSurface::at_one_station},
    DatumInfo{.datum = VerticalDatum::ahd,
              .token = "AHD",
              .label = "Australian Height Datum (AHD)",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::tp,
              .token = "TP",
              .label = "Tokyo Peil (TP)",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::cgvd28,
              .token = "CGVD28",
              .label = "CGVD28",
              .same = SameSurface::everywhere},
    DatumInfo{.datum = VerticalDatum::cgvd2013,
              .token = "CGVD2013",
              .label = "CGVD2013",
              .same = SameSurface::everywhere},
};
static_assert(indexed_by_enumerator(datum_table, &DatumInfo::datum));
// That no row is missing at the end, a switch in test_datum_constexpr.cpp asks:
// a new enumerator stops the build there.

/// Whether `name` of every row is a text, and of no two rows the same.
template <class Proj>
[[nodiscard]] constexpr bool names_each(Proj name) {
  std::array<std::string_view, datum_table.size()> names{};
  std::ranges::transform(datum_table, names.begin(), name);
  std::ranges::sort(names);  // an empty one is then the first
  return not names.front().empty() and
         std::ranges::adjacent_find(names) == names.end();
}
static_assert(names_each(&DatumInfo::token));
static_assert(names_each(&DatumInfo::label));

inline constexpr std::array all_datums = [] {
  std::array<VerticalDatum, datum_table.size()> all{};
  std::ranges::transform(datum_table, all.begin(), &DatumInfo::datum);
  return all;
}();

struct DatumAlias {
  std::string_view text;
  VerticalDatum datum;
};

// The NOAA names without the year.
inline constexpr std::array datum_aliases{
    DatumAlias{.text = "NAVD", .datum = VerticalDatum::navd88},
    DatumAlias{.text = "NGVD", .datum = VerticalDatum::ngvd29},
    DatumAlias{.text = "IGLD", .datum = VerticalDatum::igld85},
};
// The parser asks the tokens first: an alias that is one would never be found.
static_assert(std::ranges::none_of(
    datum_aliases,
    [](std::string_view alias) {
      return std::ranges::contains(datum_table, alias, &DatumInfo::token);
    },
    &DatumAlias::text));

}  // namespace detail

/// Every datum, in the order of the enumerators.
inline constexpr auto every_vertical_datum = detail::all_datums;

/// The upper-case token: "MLLW", "NAVD88", "STND".
[[nodiscard]] constexpr std::string_view to_string(VerticalDatum d) noexcept {
  return detail::datum_table[static_cast<std::size_t>(d)].token;
}

/// What a menu or a sentence calls the datum, in UTF-8: "NAVD88", "Ordnance
/// Datum (Newlyn)". Where there is room for a word only, and where a file has a
/// field for the datum, it is the token.
[[nodiscard]] constexpr std::string_view label(VerticalDatum d) noexcept {
  return detail::datum_table[static_cast<std::size_t>(d)].label;
}

/// Whether heights against `d` at two stations are heights against the same
/// kind of surface, so that they may be compared: every datum but STND, a
/// station's own zero, and CD, which each agency defines port by port.
[[nodiscard]] constexpr bool comparable_across_stations(
    VerticalDatum d) noexcept {
  return detail::datum_table[static_cast<std::size_t>(d)].same ==
         detail::SameSurface::everywhere;
}

/// Text that is neither a datum nor "no datum". `text` is the trimmed input
/// and views the argument of parse_vertical_datum, so it lives only as long
/// as that does.
struct UnknownDatum {
  std::string_view text;
  friend constexpr bool operator==(const UnknownDatum&,
                                   const UnknownDatum&) = default;
};

/// Case-insensitive, whitespace-trimmed. Besides the tokens it accepts the
/// aliases NAVD, NGVD and IGLD (the NOAA names without the year). "" and
/// "none" mean there is no datum: an engaged expected holding nullopt.
/// Anything else is not guessed and is an UnknownDatum. MHW is a token (v4
/// could not parse it).
[[nodiscard]] constexpr std::expected<std::optional<VerticalDatum>,
                                      UnknownDatum>
parse_vertical_datum(std::string_view s) noexcept {
  s = ascii::trim(s);
  if (s.empty() or ascii::equal_ignore_case(s, "none")) {
    return std::optional<VerticalDatum>{};
  }
  const auto token =
      std::ranges::find_if(detail::all_datums, [s](VerticalDatum d) {
        return ascii::equal_ignore_case(s, to_string(d));
      });
  if (token != detail::all_datums.end()) {
    return std::optional<VerticalDatum>{*token};
  }
  const auto alias = std::ranges::find_if(
      detail::datum_aliases, [s](const detail::DatumAlias& a) {
        return ascii::equal_ignore_case(s, a.text);
      });
  if (alias != detail::datum_aliases.end()) {
    return std::optional<VerticalDatum>{alias->datum};
  }
  return std::unexpected{UnknownDatum{.text = s}};
}

/// The height of one datum above some reference datum.
struct DatumHeight {
  VerticalDatum datum;
  Length height;
  friend constexpr bool operator==(const DatumHeight&,
                                   const DatumHeight&) = default;
};

struct ConflictingHeight {
  VerticalDatum datum;
  friend constexpr bool operator==(ConflictingHeight,
                                   ConflictingHeight) = default;
};
struct NonFiniteHeight {
  VerticalDatum datum;
  friend constexpr bool operator==(NonFiniteHeight, NonFiniteHeight) = default;
};
using DatumTableError = std::variant<ConflictingHeight, NonFiniteHeight>;

struct MissingOffset {
  VerticalDatum datum;
  friend constexpr bool operator==(MissingOffset, MissingOffset) = default;
};

namespace detail {

/// A value for each datum that has one, indexed by the enumerator.
template <class T>
using PerDatum = std::array<std::optional<T>, all_datums.size()>;

[[nodiscard]] constexpr std::size_t datum_index(VerticalDatum d) noexcept {
  return static_cast<std::size_t>(d);
}

/// Heights above the reference datum in meters, collected row by row.
class DatumSheet {
 public:
  /// The reference is 0 above itself, so a row that says otherwise conflicts.
  explicit constexpr DatumSheet(VerticalDatum reference) noexcept {
    heights_[datum_index(reference)] = 0.0;
  }

  /// Records `metres` for `d`: an error if it is not finite or contradicts an
  /// earlier row (an equal repeat is fine).
  [[nodiscard]] constexpr std::optional<DatumTableError> add(
      VerticalDatum d, double metres) noexcept {
    if (not is_finite(metres)) {
      return DatumTableError{NonFiniteHeight{d}};
    }
    std::optional<double>& slot = heights_[datum_index(d)];
    if (slot and *slot != metres) {
      return DatumTableError{ConflictingHeight{d}};
    }
    slot = metres;
    return std::nullopt;
  }

  /// The height that every other is put on: MSL's, or without one the first
  /// datum's that has a height. The reference has one, so there is a first.
  [[nodiscard]] constexpr double pivot() const noexcept {
    if (const auto& msl = heights_[datum_index(VerticalDatum::msl)]) {
      return *msl;
    }
    const auto first = std::ranges::find_if(
        heights_, [](const std::optional<double>& h) { return h.has_value(); });
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): found by has_value
    return **first;
  }

  [[nodiscard]] constexpr const PerDatum<double>& heights() const noexcept {
    return heights_;
  }

 private:
  PerDatum<double> heights_{};
};

}  // namespace detail

/// The heights that a station knows of its datums, above one of them: MSL
/// where it is known, else the first in the order of VerticalDatum. So the same
/// heights given relative to two datums are equal tables, if the differences
/// are exact: where one rounds, the last digit can differ.
/// Many gauges know their own zero and a national datum and no MSL: who needs
/// MSL asks for it (knows, height_above_msl).
class DatumTable {
 public:
  /// Knows only MSL.
  constexpr DatumTable() noexcept {
    heights_[detail::datum_index(VerticalDatum::msl)] = Length{};
  }

  /// `h` gives heights relative to `reference` (STND for NOAA CO-OPS, the
  /// national datum for a gauge whose zero is surveyed). The table knows the
  /// reference and every datum of `h`, which may be none. Equal repeated rows
  /// are accepted, conflicting or non-finite ones are errors (the first in
  /// input order is reported). So is a height that overflows above the table's
  /// own pivot.
  [[nodiscard]] static constexpr std::expected<DatumTable, DatumTableError>
  from_heights(VerticalDatum reference,
               std::span<const DatumHeight> h) noexcept {
    detail::DatumSheet sheet{reference};
    for (const DatumHeight& row : h) {
      if (const auto error =
              sheet.add(row.datum, row.height.as(LengthUnit::meter))) {
        return std::unexpected{*error};
      }
    }
    return rebased(sheet);
  }

  [[nodiscard]] constexpr bool knows(VerticalDatum d) const noexcept {
    return height(d).has_value();
  }

  /// nullopt if the table knows no `d`, or no MSL. MSL itself is 0.
  [[nodiscard]] constexpr std::optional<Length> height_above_msl(
      VerticalDatum d) const noexcept {
    if (not knows(VerticalDatum::msl)) {
      return std::nullopt;
    }
    const auto above = offset(d, VerticalDatum::msl);
    return above ? std::optional{*above} : std::nullopt;
  }

  /// height[from] - height[to]: the amount added to a series in `from` to
  /// express it in `to`. offset(d, d) is 0 for every d, even an unknown one.
  /// An unknown datum is reported as MissingOffset, `from` first.
  [[nodiscard]] constexpr std::expected<Length, MissingOffset> offset(
      VerticalDatum from, VerticalDatum to) const noexcept {
    if (from == to) {
      return Length{};
    }
    const auto a = height(from);
    if (not a) {
      return std::unexpected{MissingOffset{from}};
    }
    const auto b = height(to);
    if (not b) {
      return std::unexpected{MissingOffset{to}};
    }
    return *a - *b;
  }

  friend constexpr bool operator==(const DatumTable&,
                                   const DatumTable&) = default;

 private:
  using Heights = detail::PerDatum<Length>;

  explicit constexpr DatumTable(const Heights& heights) noexcept
      : heights_{heights} {}

  static constexpr std::expected<DatumTable, DatumTableError> rebased(
      const detail::DatumSheet& sheet) noexcept {
    Heights heights{};
    std::ranges::transform(
        sheet.heights(), heights.begin(),
        [pivot = sheet.pivot()](const std::optional<double>& above_reference) {
          return above_reference.transform([pivot](double metres) {
            return Length::in(metres - pivot, LengthUnit::meter);
          });
        });
    const auto overflowed =
        std::ranges::find_if(detail::all_datums, [&heights](VerticalDatum d) {
          const std::optional<Length>& h = heights[detail::datum_index(d)];
          return h and not detail::is_finite(h->as(LengthUnit::meter));
        });
    if (overflowed != detail::all_datums.end()) {
      return std::unexpected{DatumTableError{NonFiniteHeight{*overflowed}}};
    }
    return DatumTable{heights};
  }

  [[nodiscard]] constexpr std::optional<Length> height(
      VerticalDatum d) const noexcept {
    return heights_[detail::datum_index(d)];
  }

  Heights heights_{};  // above the pivot, which is 0
};

// Every datum, for EnumSet<VerticalDatum> (which checks the order).
template <>
struct Enumerators<VerticalDatum> {
  static constexpr const auto& values = detail::all_datums;
};

}  // namespace mov::core
