// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// STATIC_REQUIRE checks for mov/core/datum.hpp.

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <concepts>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <type_traits>

#include "mov/core/datum.hpp"
#include "test_helpers.hpp"

using mov::core::ConflictingHeight;
using mov::core::DatumHeight;
using mov::core::DatumTable;
using mov::core::DatumTableError;
using mov::core::label;
using mov::core::Length;
using mov::core::LengthUnit;
using mov::core::MissingOffset;
using mov::core::NonFiniteHeight;
using mov::core::parse_vertical_datum;
using mov::core::to_string;
using mov::core::UnknownDatum;
using mov::core::VerticalDatum;
using mov::test::infinity;

namespace {

constexpr std::array all_datums{
    VerticalDatum::mhhw,    VerticalDatum::mhw,    VerticalDatum::mtl,
    VerticalDatum::msl,     VerticalDatum::mlw,    VerticalDatum::mllw,
    VerticalDatum::navd88,  VerticalDatum::ngvd29, VerticalDatum::igld85,
    VerticalDatum::stnd,    VerticalDatum::hat,    VerticalDatum::lat,
    VerticalDatum::dtl,     VerticalDatum::odn,    VerticalDatum::nhn,
    VerticalDatum::nn,      VerticalDatum::nn2000, VerticalDatum::cd,
    VerticalDatum::ahd,     VerticalDatum::tp,     VerticalDatum::cgvd28,
    VerticalDatum::cgvd2013};

/// Whether `d` is an enumerator and no other number. Without a default, so the
/// compiler asks for a new enumerator here, and then the count of the rows asks
/// for its row.
constexpr bool is_enumerator(VerticalDatum d) {
  switch (d) {
    case VerticalDatum::mhhw:
    case VerticalDatum::mhw:
    case VerticalDatum::mtl:
    case VerticalDatum::msl:
    case VerticalDatum::mlw:
    case VerticalDatum::mllw:
    case VerticalDatum::navd88:
    case VerticalDatum::ngvd29:
    case VerticalDatum::igld85:
    case VerticalDatum::stnd:
    case VerticalDatum::hat:
    case VerticalDatum::lat:
    case VerticalDatum::dtl:
    case VerticalDatum::odn:
    case VerticalDatum::nhn:
    case VerticalDatum::nn:
    case VerticalDatum::nn2000:
    case VerticalDatum::cd:
    case VerticalDatum::ahd:
    case VerticalDatum::tp:
    case VerticalDatum::cgvd28:
    case VerticalDatum::cgvd2013:
      return true;
  }
  return false;
}

constexpr Length metres(double v) { return Length::in(v, LengthUnit::meter); }

constexpr DatumHeight height(VerticalDatum d, double v) {
  return {.datum = d, .height = metres(v)};
}

constexpr std::expected<DatumTable, DatumTableError> table(
    VerticalDatum reference, std::span<const DatumHeight> heights) {
  return DatumTable::from_heights(reference, heights);
}

// Heights of the sample station, metres above MSL; all dyadic, so every
// sum and difference below is exact.
constexpr std::array dyadic_heights{
    height(VerticalDatum::mhhw, 0.75),    height(VerticalDatum::mhw, 0.5),
    height(VerticalDatum::mtl, 0.0625),   height(VerticalDatum::mlw, -0.5),
    height(VerticalDatum::mllw, -0.75),   height(VerticalDatum::ngvd29, -0.25),
    height(VerticalDatum::navd88, 0.125),
};

// The same station, written relative to MLLW.
constexpr std::array from_mllw{
    height(VerticalDatum::mhhw, 1.5),     height(VerticalDatum::mhw, 1.25),
    height(VerticalDatum::mtl, 0.8125),   height(VerticalDatum::msl, 0.75),
    height(VerticalDatum::mlw, 0.25),     height(VerticalDatum::ngvd29, 0.5),
    height(VerticalDatum::navd88, 0.875),
};

// A German river gauge: its zero is on NHN, and nobody gives a mean sea level.
constexpr std::array gauge_zero_on_nhn{height(VerticalDatum::stnd, 12.5)};
// A Norwegian harbour, above chart datum, as a service without MSL would give
// it: dyadic, as above.
constexpr std::array above_chart_datum{height(VerticalDatum::mhw, 1.5),
                                       height(VerticalDatum::nn2000, 0.75),
                                       height(VerticalDatum::lat, 0.25)};

constexpr bool is_no_datum(std::string_view text) {
  const auto parsed = parse_vertical_datum(text);
  return parsed.has_value() and not parsed->has_value();
}

constexpr bool is_unknown(std::string_view text) {
  return not parse_vertical_datum(text).has_value();
}

constexpr bool tokens_round_trip() {
  return std::ranges::all_of(all_datums, [](VerticalDatum d) {
    return parse_vertical_datum(to_string(d)) == d;
  });
}

constexpr bool offset_is_zero_everywhere(const DatumTable& t) {
  return std::ranges::all_of(all_datums, [&t](VerticalDatum d) {
    const auto o = t.offset(d, d);
    return o and *o == Length{};
  });
}

// The datums the cube below runs over: the ones its tables know, plus some
// they do not. Not all of them: the triples would leave MSVC's default
// constexpr step budget.
constexpr std::array group_datums{VerticalDatum::mhhw,   VerticalDatum::mhw,
                                  VerticalDatum::mtl,    VerticalDatum::msl,
                                  VerticalDatum::mlw,    VerticalDatum::mllw,
                                  VerticalDatum::navd88, VerticalDatum::ngvd29,
                                  VerticalDatum::nn2000, VerticalDatum::stnd};

// offset(a, b) == -offset(b, a), and offset(a, b) + offset(b, c) ==
// offset(a, c), for every triple the table knows.
constexpr bool offsets_form_a_group(const DatumTable& t) {
  for (const VerticalDatum a : group_datums) {
    for (const VerticalDatum b : group_datums) {
      for (const VerticalDatum c : group_datums) {
        const auto ab = t.offset(a, b);
        const auto ba = t.offset(b, a);
        const auto bc = t.offset(b, c);
        const auto ac = t.offset(a, c);
        if (ab and ba and not(*ab == -*ba)) {
          return false;
        }
        if (ab and bc and ac and not(*ab + *bc == *ac)) {
          return false;
        }
      }
    }
  }
  return true;
}

}  // namespace

TEST_CASE("every datum but STND and CD means the same at two stations",
          "[core][datum][constexpr]") {
  STATIC_REQUIRE(std::ranges::all_of(all_datums, [](VerticalDatum d) {
    return mov::core::comparable_across_stations(d) ==
           (d != VerticalDatum::stnd and d != VerticalDatum::cd);
  }));
}

TEST_CASE("datum types are value types", "[core][datum][constexpr]") {
  STATIC_REQUIRE(std::regular<VerticalDatum>);
  STATIC_REQUIRE(std::regular<DatumTable>);
  STATIC_REQUIRE(std::is_nothrow_move_constructible_v<DatumTable>);
  STATIC_REQUIRE(std::is_trivially_copyable_v<DatumTable>);
  STATIC_REQUIRE(std::regular<UnknownDatum>);
  STATIC_REQUIRE(std::regular<DatumHeight>);
  STATIC_REQUIRE(std::regular<ConflictingHeight>);
  STATIC_REQUIRE(std::regular<NonFiniteHeight>);
  STATIC_REQUIRE(std::regular<MissingOffset>);
  STATIC_REQUIRE(std::regular<DatumTableError>);
  STATIC_REQUIRE(std::regular<std::optional<VerticalDatum>>);
}

TEST_CASE("VerticalDatum tokens", "[core][datum][constexpr]") {
  STATIC_REQUIRE(to_string(VerticalDatum::mhhw) == "MHHW");
  STATIC_REQUIRE(to_string(VerticalDatum::mhw) == "MHW");
  STATIC_REQUIRE(to_string(VerticalDatum::mtl) == "MTL");
  STATIC_REQUIRE(to_string(VerticalDatum::msl) == "MSL");
  STATIC_REQUIRE(to_string(VerticalDatum::mlw) == "MLW");
  STATIC_REQUIRE(to_string(VerticalDatum::mllw) == "MLLW");
  STATIC_REQUIRE(to_string(VerticalDatum::navd88) == "NAVD88");
  STATIC_REQUIRE(to_string(VerticalDatum::ngvd29) == "NGVD29");
  STATIC_REQUIRE(to_string(VerticalDatum::igld85) == "IGLD85");
  STATIC_REQUIRE(to_string(VerticalDatum::stnd) == "STND");
  STATIC_REQUIRE(to_string(VerticalDatum::hat) == "HAT");
  STATIC_REQUIRE(to_string(VerticalDatum::lat) == "LAT");
  STATIC_REQUIRE(to_string(VerticalDatum::dtl) == "DTL");
  STATIC_REQUIRE(to_string(VerticalDatum::odn) == "ODN");
  STATIC_REQUIRE(to_string(VerticalDatum::nhn) == "NHN");
  STATIC_REQUIRE(to_string(VerticalDatum::nn) == "NN");
  STATIC_REQUIRE(to_string(VerticalDatum::nn2000) == "NN2000");
  STATIC_REQUIRE(to_string(VerticalDatum::cd) == "CD");
  STATIC_REQUIRE(to_string(VerticalDatum::ahd) == "AHD");
  STATIC_REQUIRE(to_string(VerticalDatum::tp) == "TP");
  STATIC_REQUIRE(to_string(VerticalDatum::cgvd28) == "CGVD28");
  STATIC_REQUIRE(to_string(VerticalDatum::cgvd2013) == "CGVD2013");
  STATIC_REQUIRE(all_datums.size() == mov::core::detail::all_datums.size());
}

TEST_CASE(
    "a datum's label is its token where that is how it is known, else "
    "words",
    "[core][datum][constexpr]") {
  STATIC_REQUIRE(label(VerticalDatum::odn) == "Ordnance Datum (Newlyn)");
  STATIC_REQUIRE(label(VerticalDatum::nhn) == "Normalhöhennull (NHN)");
  STATIC_REQUIRE(label(VerticalDatum::nn) == "Normalnull (NN)");
  STATIC_REQUIRE(label(VerticalDatum::nn2000) == "Norway 2000 (NN2000)");
  STATIC_REQUIRE(label(VerticalDatum::cd) == "Chart datum");
  STATIC_REQUIRE(label(VerticalDatum::ahd) == "Australian Height Datum (AHD)");
  STATIC_REQUIRE(label(VerticalDatum::tp) == "Tokyo Peil (TP)");
  constexpr std::array known_by_token{
      VerticalDatum::mhhw,   VerticalDatum::mhw,    VerticalDatum::mtl,
      VerticalDatum::msl,    VerticalDatum::mlw,    VerticalDatum::mllw,
      VerticalDatum::navd88, VerticalDatum::ngvd29, VerticalDatum::igld85,
      VerticalDatum::stnd,   VerticalDatum::hat,    VerticalDatum::lat,
      VerticalDatum::dtl,    VerticalDatum::cgvd28, VerticalDatum::cgvd2013};
  STATIC_REQUIRE(std::ranges::all_of(all_datums, [&](VerticalDatum d) {
    return (label(d) == to_string(d)) ==
           std::ranges::contains(known_by_token, d);
  }));
}

TEST_CASE("every datum has a row in the table", "[core][datum][constexpr]") {
  STATIC_REQUIRE(std::ssize(mov::core::detail::datum_table) ==
                 std::ranges::count_if(std::views::iota(0, 256), [](int value) {
                   return is_enumerator(static_cast<VerticalDatum>(value));
                 }));
}

TEST_CASE("every token round-trips", "[core][datum][constexpr]") {
  STATIC_REQUIRE(tokens_round_trip());
  STATIC_REQUIRE(parse_vertical_datum("MHHW") == VerticalDatum::mhhw);
  STATIC_REQUIRE(parse_vertical_datum("MLLW") == VerticalDatum::mllw);
  STATIC_REQUIRE(parse_vertical_datum("NAVD88") == VerticalDatum::navd88);
  STATIC_REQUIRE(parse_vertical_datum("IGLD85") == VerticalDatum::igld85);
  // One is the beginning of the other, and neither is taken for it.
  STATIC_REQUIRE(parse_vertical_datum("NN") == VerticalDatum::nn);
  STATIC_REQUIRE(parse_vertical_datum("NN2000") == VerticalDatum::nn2000);
}

// v4's datumID("MHW") fell through to NullDatum.
TEST_CASE("MHW parses", "[core][datum][constexpr][regression][N8]") {
  STATIC_REQUIRE(parse_vertical_datum("MHW") == VerticalDatum::mhw);
  STATIC_REQUIRE(parse_vertical_datum("mhw") == VerticalDatum::mhw);
  STATIC_REQUIRE(parse_vertical_datum(to_string(VerticalDatum::mhw)) ==
                 VerticalDatum::mhw);
}

TEST_CASE("datum parsing is case-insensitive and knows the aliases",
          "[core][datum][constexpr]") {
  STATIC_REQUIRE(parse_vertical_datum("mllw") == VerticalDatum::mllw);
  STATIC_REQUIRE(parse_vertical_datum("Mllw") == VerticalDatum::mllw);
  STATIC_REQUIRE(parse_vertical_datum("Stnd") == VerticalDatum::stnd);
  STATIC_REQUIRE(parse_vertical_datum("stnd") == VerticalDatum::stnd);
  STATIC_REQUIRE(parse_vertical_datum("NAVD") == VerticalDatum::navd88);
  STATIC_REQUIRE(parse_vertical_datum("navd") == VerticalDatum::navd88);
  STATIC_REQUIRE(parse_vertical_datum("NGVD") == VerticalDatum::ngvd29);
  STATIC_REQUIRE(parse_vertical_datum("IGLD") == VerticalDatum::igld85);
  STATIC_REQUIRE(parse_vertical_datum("igld") == VerticalDatum::igld85);
  STATIC_REQUIRE(parse_vertical_datum("  MSL\t") == VerticalDatum::msl);
}

TEST_CASE("no datum is an engaged nullopt, not an error",
          "[core][datum][constexpr]") {
  STATIC_REQUIRE(is_no_datum(""));
  STATIC_REQUIRE(is_no_datum("  "));
  STATIC_REQUIRE(is_no_datum("\t\n"));
  STATIC_REQUIRE(is_no_datum("none"));
  STATIC_REQUIRE(is_no_datum("None"));
  STATIC_REQUIRE(is_no_datum("NONE"));
  STATIC_REQUIRE(is_no_datum("  none "));
}

TEST_CASE("unknown text is an UnknownDatum carrying the trimmed text",
          "[core][datum][constexpr]") {
  // Not guessed, and not confused with "no datum".
  STATIC_REQUIRE(is_unknown("MLLWX"));
  STATIC_REQUIRE(is_unknown("ML LW"));
  STATIC_REQUIRE(is_unknown("NAVD8"));
  STATIC_REQUIRE(is_unknown("LWI"));
  STATIC_REQUIRE(is_unknown("nonesuch"));
  STATIC_REQUIRE(is_unknown(std::string_view{"MSL\0", 4}));
  STATIC_REQUIRE_FALSE(is_no_datum("MLLWX"));
  STATIC_REQUIRE_FALSE(is_unknown("MLLW"));
  STATIC_REQUIRE_FALSE(is_unknown(""));
  STATIC_REQUIRE_FALSE(is_unknown("none"));
  STATIC_REQUIRE(parse_vertical_datum("  MLLWX \t").error() ==
                 UnknownDatum{.text = "MLLWX"});
  STATIC_REQUIRE(parse_vertical_datum("LWI").error().text == "LWI");
  // The text is a view of the argument, trimmed but not otherwise changed.
  constexpr std::string_view input = "  Odd Case  ";
  STATIC_REQUIRE(parse_vertical_datum(input).error().text.data() ==
                 input.data() + 2);
}

TEST_CASE("from_heights relative to MSL stores heights as given",
          "[core][datum][constexpr]") {
  constexpr auto t = table(VerticalDatum::msl, dyadic_heights);
  STATIC_REQUIRE(t.has_value());
  STATIC_REQUIRE(t->height_above_msl(VerticalDatum::mhhw) == metres(0.75));
  STATIC_REQUIRE(t->height_above_msl(VerticalDatum::mllw) == metres(-0.75));
  STATIC_REQUIRE(t->height_above_msl(VerticalDatum::navd88) == metres(0.125));
  // MSL is the reference: zero by definition.
  STATIC_REQUIRE(t->height_above_msl(VerticalDatum::msl) == metres(0.0));
  // Not supplied: unknown, not zero.
  STATIC_REQUIRE_FALSE(t->height_above_msl(VerticalDatum::stnd).has_value());
  STATIC_REQUIRE_FALSE(t->height_above_msl(VerticalDatum::igld85).has_value());
}

TEST_CASE("from_heights normalizes a table given relative to another datum",
          "[core][datum][constexpr]") {
  constexpr auto t = table(VerticalDatum::mllw, from_mllw);
  STATIC_REQUIRE(t.has_value());
  // The same station as dyadic_heights, whatever the reference.
  STATIC_REQUIRE(*t == *table(VerticalDatum::msl, dyadic_heights));
  STATIC_REQUIRE(t->height_above_msl(VerticalDatum::mllw) == metres(-0.75));
  STATIC_REQUIRE(t->height_above_msl(VerticalDatum::mhhw) == metres(0.75));
  STATIC_REQUIRE(t->height_above_msl(VerticalDatum::msl) == metres(0.0));
}

TEST_CASE("from_heights of nothing", "[core][datum][constexpr]") {
  // Relative to MSL, nothing is a table that knows only MSL.
  constexpr auto empty = table(VerticalDatum::msl, {});
  STATIC_REQUIRE(empty.has_value());
  STATIC_REQUIRE(*empty == DatumTable{});
  STATIC_REQUIRE(DatumTable{}.height_above_msl(VerticalDatum::msl) ==
                 metres(0.0));
  STATIC_REQUIRE_FALSE(
      DatumTable{}.height_above_msl(VerticalDatum::mllw).has_value());
  // Relative to another datum it is a table that knows only that.
  constexpr auto zero_alone = table(VerticalDatum::stnd, {});
  STATIC_REQUIRE(zero_alone.has_value());
  STATIC_REQUIRE(std::ranges::all_of(all_datums, [&](VerticalDatum d) {
    return zero_alone->knows(d) == (d == VerticalDatum::stnd);
  }));
  STATIC_REQUIRE(*zero_alone != DatumTable{});
}

TEST_CASE("a table without MSL knows the datums it was given",
          "[core][datum][constexpr]") {
  constexpr DatumTable t = *table(VerticalDatum::nhn, gauge_zero_on_nhn);
  STATIC_REQUIRE(t.knows(VerticalDatum::nhn));
  STATIC_REQUIRE(t.knows(VerticalDatum::stnd));
  STATIC_REQUIRE_FALSE(t.knows(VerticalDatum::msl));
  // A stage of 2 m is 14.5 m above NHN.
  STATIC_REQUIRE(t.offset(VerticalDatum::stnd, VerticalDatum::nhn) ==
                 metres(12.5));
  STATIC_REQUIRE(t.offset(VerticalDatum::nhn, VerticalDatum::stnd) ==
                 metres(-12.5));
  STATIC_REQUIRE(t.offset(VerticalDatum::stnd, VerticalDatum::msl).error() ==
                 MissingOffset{VerticalDatum::msl});
  STATIC_REQUIRE(t.offset(VerticalDatum::msl, VerticalDatum::nhn).error() ==
                 MissingOffset{VerticalDatum::msl});
}

TEST_CASE("a table without MSL has no height above it",
          "[core][datum][constexpr]") {
  constexpr DatumTable t = *table(VerticalDatum::cd, above_chart_datum);
  STATIC_REQUIRE(std::ranges::none_of(all_datums, [&](VerticalDatum d) {
    return t.height_above_msl(d).has_value();
  }));
}

TEST_CASE("a table without MSL is the same whatever its reference was",
          "[core][datum][constexpr]") {
  constexpr std::array above_nn2000{height(VerticalDatum::mhw, 0.75),
                                    height(VerticalDatum::cd, -0.75),
                                    height(VerticalDatum::lat, -0.5)};
  STATIC_REQUIRE(*table(VerticalDatum::cd, above_chart_datum) ==
                 *table(VerticalDatum::nn2000, above_nn2000));
  // Another height makes another table.
  constexpr std::array lower{height(VerticalDatum::mhw, 0.75),
                             height(VerticalDatum::cd, -1.0),
                             height(VerticalDatum::lat, -0.5)};
  STATIC_REQUIRE(*table(VerticalDatum::cd, above_chart_datum) !=
                 *table(VerticalDatum::nn2000, lower));
}

TEST_CASE("from_heights accepts equal duplicates", "[core][datum][constexpr]") {
  constexpr std::array twice{
      height(VerticalDatum::mhhw, 0.75), height(VerticalDatum::mllw, -0.75),
      height(VerticalDatum::mhhw, 0.75), height(VerticalDatum::msl, 0.0),
      height(VerticalDatum::mllw, -0.75)};
  constexpr auto t = table(VerticalDatum::msl, twice);
  STATIC_REQUIRE(t.has_value());
  STATIC_REQUIRE(t->height_above_msl(VerticalDatum::mhhw) == metres(0.75));
  // The reference's own height is 0, so restating it is a duplicate.
  constexpr std::array restated{height(VerticalDatum::mllw, 0.0),
                                height(VerticalDatum::msl, 0.75)};
  STATIC_REQUIRE(table(VerticalDatum::mllw, restated).has_value());
}

TEST_CASE("from_heights rejects conflicting heights",
          "[core][datum][constexpr]") {
  constexpr std::array conflict{height(VerticalDatum::mhhw, 0.75),
                                height(VerticalDatum::mllw, -0.75),
                                height(VerticalDatum::mhhw, 0.8125)};
  STATIC_REQUIRE(table(VerticalDatum::msl, conflict).error() ==
                 DatumTableError{ConflictingHeight{VerticalDatum::mhhw}});
  // MSL is the reference here, so its height is 0.
  constexpr std::array msl_above_itself{height(VerticalDatum::msl, 0.25)};
  STATIC_REQUIRE(table(VerticalDatum::msl, msl_above_itself).error() ==
                 DatumTableError{ConflictingHeight{VerticalDatum::msl}});
  // The reference is 0 above itself, whatever its row says.
  constexpr std::array reference_above_itself{height(VerticalDatum::mllw, 0.25),
                                              height(VerticalDatum::msl, 1.0)};
  STATIC_REQUIRE(table(VerticalDatum::mllw, reference_above_itself).error() ==
                 DatumTableError{ConflictingHeight{VerticalDatum::mllw}});
  // The first problem in the input is the one reported.
  constexpr std::array two_conflicts{
      height(VerticalDatum::mhw, 1.0), height(VerticalDatum::mlw, 2.0),
      height(VerticalDatum::mlw, 3.0), height(VerticalDatum::mhw, 4.0)};
  STATIC_REQUIRE(table(VerticalDatum::msl, two_conflicts).error() ==
                 DatumTableError{ConflictingHeight{VerticalDatum::mlw}});
}

TEST_CASE("from_heights rejects infinite heights", "[core][datum][constexpr]") {
  constexpr std::array bad{height(VerticalDatum::mhhw, infinity)};
  STATIC_REQUIRE(table(VerticalDatum::msl, bad).error() ==
                 DatumTableError{NonFiniteHeight{VerticalDatum::mhhw}});
  constexpr std::array bad_negative{height(VerticalDatum::mllw, -infinity)};
  STATIC_REQUIRE(table(VerticalDatum::msl, bad_negative).error() ==
                 DatumTableError{NonFiniteHeight{VerticalDatum::mllw}});
}

TEST_CASE("offset(d, d) is zero for every datum, known or not",
          "[core][datum][constexpr]") {
  STATIC_REQUIRE(offset_is_zero_everywhere(DatumTable{}));
  STATIC_REQUIRE(
      offset_is_zero_everywhere(*table(VerticalDatum::msl, dyadic_heights)));
  STATIC_REQUIRE(DatumTable{}.offset(VerticalDatum::stnd,
                                     VerticalDatum::stnd) == metres(0.0));
}

TEST_CASE("offset is the difference of heights above MSL",
          "[core][datum][constexpr]") {
  constexpr DatumTable t = *table(VerticalDatum::msl, dyadic_heights);
  // from - to: the amount added to a series in `from` to express it in `to`.
  STATIC_REQUIRE(t.offset(VerticalDatum::mllw, VerticalDatum::mhhw) ==
                 metres(-1.5));
  STATIC_REQUIRE(t.offset(VerticalDatum::mhhw, VerticalDatum::mllw) ==
                 metres(1.5));
  STATIC_REQUIRE(t.offset(VerticalDatum::msl, VerticalDatum::mllw) ==
                 metres(0.75));
  STATIC_REQUIRE(t.offset(VerticalDatum::mllw, VerticalDatum::msl) ==
                 metres(-0.75));
  STATIC_REQUIRE(t.offset(VerticalDatum::ngvd29, VerticalDatum::navd88) ==
                 metres(-0.375));
}

TEST_CASE("offset reports the first missing datum",
          "[core][datum][constexpr]") {
  constexpr DatumTable t = *table(VerticalDatum::msl, dyadic_heights);
  STATIC_REQUIRE(t.offset(VerticalDatum::stnd, VerticalDatum::mllw).error() ==
                 MissingOffset{VerticalDatum::stnd});
  STATIC_REQUIRE(t.offset(VerticalDatum::mllw, VerticalDatum::stnd).error() ==
                 MissingOffset{VerticalDatum::stnd});
  // Both unknown: `from` is reported first.
  STATIC_REQUIRE(t.offset(VerticalDatum::stnd, VerticalDatum::igld85).error() ==
                 MissingOffset{VerticalDatum::stnd});
  STATIC_REQUIRE(t.offset(VerticalDatum::igld85, VerticalDatum::stnd).error() ==
                 MissingOffset{VerticalDatum::igld85});
  // The default table knows MSL.
  STATIC_REQUIRE(
      DatumTable{}.offset(VerticalDatum::msl, VerticalDatum::mllw).error() ==
      MissingOffset{VerticalDatum::mllw});
}

TEST_CASE("offsets are antisymmetric and transitive (dyadic, exact)",
          "[core][datum][constexpr]") {
  STATIC_REQUIRE(
      offsets_form_a_group(*table(VerticalDatum::msl, dyadic_heights)));
  STATIC_REQUIRE(offsets_form_a_group(*table(VerticalDatum::mllw, from_mllw)));
  STATIC_REQUIRE(offsets_form_a_group(DatumTable{}));
  STATIC_REQUIRE(
      offsets_form_a_group(*table(VerticalDatum::cd, above_chart_datum)));
}
