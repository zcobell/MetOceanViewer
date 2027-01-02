// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "mov/core/ascii.hpp"
#include "mov/core/enum_table.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/provider/network_facts.hpp"
#include "mov/core/tide/source_token.hpp"
#include "mov/core/time.hpp"
#include "mov/core/utf8.hpp"

namespace mov::core {

/// Where a station's data comes from. The tokens are SN's `station_provider`
/// values; this enum is authoritative.
enum class DataSource : std::uint8_t {
  noaa_coops,
  usgs,
  ndbc,
  harmonics,
  adcirc,
  dflowfm,
  user,
  kartverket,
  pegelonline,
  uk_ea,
  eccc,
  jma_tides,
  ioos,
  geonet,
  qld_rivers,
  qld_tides,
  vic_rivers,
  sa_water
};

namespace detail {

struct DataSourceToken {
  DataSource source;
  std::string_view token;
};

// One row per enumerator, in enumerator order (checked below).
inline constexpr std::array data_source_tokens{
    DataSourceToken{.source = DataSource::noaa_coops, .token = "noaa_coops"},
    DataSourceToken{.source = DataSource::usgs, .token = "usgs"},
    DataSourceToken{.source = DataSource::ndbc, .token = "ndbc"},
    DataSourceToken{.source = DataSource::harmonics, .token = "harmonics"},
    DataSourceToken{.source = DataSource::adcirc, .token = "adcirc"},
    DataSourceToken{.source = DataSource::dflowfm, .token = "dflowfm"},
    DataSourceToken{.source = DataSource::user, .token = "user"},
    DataSourceToken{.source = DataSource::kartverket, .token = "kartverket"},
    DataSourceToken{.source = DataSource::pegelonline, .token = "pegelonline"},
    DataSourceToken{.source = DataSource::uk_ea, .token = "uk_ea"},
    DataSourceToken{.source = DataSource::eccc, .token = "eccc"},
    DataSourceToken{.source = DataSource::jma_tides, .token = "jma_tides"},
    DataSourceToken{.source = DataSource::ioos, .token = "ioos"},
    DataSourceToken{.source = DataSource::geonet, .token = "geonet"},
    DataSourceToken{.source = DataSource::qld_rivers, .token = "qld_rivers"},
    DataSourceToken{.source = DataSource::qld_tides, .token = "qld_tides"},
    DataSourceToken{.source = DataSource::vic_rivers, .token = "vic_rivers"},
    DataSourceToken{.source = DataSource::sa_water, .token = "sa_water"},
};

/// Whether `s` is the last enumerator. A switch without a default, so a new
/// enumerator stops the build here (-Wswitch); the static_assert below then
/// holds only once data_source_tokens has its row.
[[nodiscard]] constexpr bool is_last(DataSource s) noexcept {
  // #lizard forgives (one branch, however long the list)
  switch (s) {
    case DataSource::noaa_coops:
    case DataSource::usgs:
    case DataSource::ndbc:
    case DataSource::harmonics:
    case DataSource::adcirc:
    case DataSource::dflowfm:
    case DataSource::user:
    case DataSource::kartverket:
    case DataSource::pegelonline:
    case DataSource::uk_ea:
    case DataSource::eccc:
    case DataSource::jma_tides:
    case DataSource::ioos:
    case DataSource::geonet:
    case DataSource::qld_rivers:
    case DataSource::qld_tides:
    case DataSource::vic_rivers:
      return false;
    case DataSource::sa_water:
      break;
  }
  return true;
}
static_assert(is_last(data_source_tokens.back().source) and
                  indexed_by_enumerator(data_source_tokens,
                                        &DataSourceToken::source),
              "data_source_tokens has a row per DataSource, in order");

[[nodiscard]] constexpr bool is_upper(char c) noexcept {
  return c >= 'A' and c <= 'Z';
}
[[nodiscard]] constexpr bool is_upper_alnum(char c) noexcept {
  return ascii::is_digit(c) or is_upper(c);
}
}  // namespace detail

[[nodiscard]] constexpr std::string_view to_token(DataSource s) noexcept {
  return detail::data_source_tokens[static_cast<std::size_t>(s)].token;
}

/// The source with exactly this token (case-sensitive), or nullopt.
[[nodiscard]] constexpr std::optional<DataSource> parse_data_source(
    std::string_view token) noexcept {
  const auto it = std::ranges::find(detail::data_source_tokens, token,
                                    &detail::DataSourceToken::token);
  if (it == detail::data_source_tokens.end()) {
    return std::nullopt;
  }
  return it->source;
}

enum class StationTextError : std::uint8_t { embedded_nul, invalid_utf8 };

/// Text a station file can store (SN 12.4): well-formed UTF-8 without NUL.
/// May be empty. Readers of lenient sources clean the bytes first.
class StationText {
 public:
  constexpr StationText() = default;

  [[nodiscard]] static constexpr std::expected<StationText, StationTextError>
  make(std::string text) {
    if (text.find('\0') != std::string::npos) {
      return std::unexpected{StationTextError::embedded_nul};
    }
    if (not is_valid_utf8(text)) {
      return std::unexpected{StationTextError::invalid_utf8};
    }
    return StationText{std::move(text)};
  }

  [[nodiscard]] constexpr std::string_view view() const& noexcept {
    return text_;
  }
  [[nodiscard]] std::string_view view() const&& = delete;
  [[nodiscard]] constexpr bool empty() const noexcept { return text_.empty(); }

  friend constexpr auto operator<=>(const StationText&,
                                    const StationText&) = default;

 private:
  friend class StationKey;
  explicit constexpr StationText(std::string text) : text_{std::move(text)} {}

  std::string text_;
};

enum class StationKeyError : std::uint8_t { empty, embedded_nul, invalid_utf8 };

/// A station identifier as files store it: non-empty StationText. There is no
/// default (an empty id is not an id).
class StationKey {
 public:
  [[nodiscard]] static constexpr std::expected<StationKey, StationKeyError>
  make(std::string text) {
    // Explicit branches, not expected's monadic operations: GCC 14 cannot
    // evaluate those on a small std::string in a constant expression.
    if (text.empty()) {
      return std::unexpected{StationKeyError::empty};
    }
    if (text.find('\0') != std::string::npos) {
      return std::unexpected{StationKeyError::embedded_nul};
    }
    if (not is_valid_utf8(text)) {
      return std::unexpected{StationKeyError::invalid_utf8};
    }
    return StationKey{StationText{std::move(text)}};
  }

  [[nodiscard]] constexpr std::string_view view() const& noexcept {
    return text_.view();
  }
  [[nodiscard]] std::string_view view() const&& = delete;
  [[nodiscard]] constexpr const StationText& text() const& noexcept {
    return text_;
  }
  [[nodiscard]] const StationText& text() const&& = delete;

  friend constexpr auto operator<=>(const StationKey&,
                                    const StationKey&) = default;

 private:
  explicit constexpr StationKey(StationText t) : text_{std::move(t)} {}

  StationText text_;
};

/// The station providers. Each names its DataSource, how a trimmed raw id is
/// brought to canonical form, and the grammar the canonical id must match.
/// StationId<P>::make is the only way to an id.
namespace provider {

/// NOAA CO-OPS: ^[0-9]{7}$
struct Coops {
  static constexpr DataSource source = DataSource::noaa_coops;
  static constexpr bool built = true;
  static constexpr NetworkFacts facts{
      .credit = "NOAA CO-OPS",
      .licence = "Public domain (United States government)",
      .licence_url = "https://tidesandcurrents.noaa.gov/disclaimers.html",
      .home_url = "https://tidesandcurrents.noaa.gov",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    return std::string{id};
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() == 7 and std::ranges::all_of(id, ascii::is_digit);
  }
};

/// USGS Water Data monitoring location: ^[A-Z0-9]+-[A-Za-z0-9]+$ with the
/// agency prefix upper-cased ("usgs-07374000" -> "USGS-07374000").
struct Usgs {
  static constexpr DataSource source = DataSource::usgs;
  static constexpr bool built = true;
  static constexpr NetworkFacts facts{
      .credit = "U.S. Geological Survey",
      .licence = "Public domain (United States government)",
      .licence_url =
          "https://www.usgs.gov/information-policies-and-instructions/"
          "copyrights-and-credits",
      .home_url = "https://waterdata.usgs.gov",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    const auto dash = std::ranges::find(out, '-');
    std::ranges::transform(out.begin(), dash, out.begin(), ascii::to_upper);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    const auto dash = id.find('-');
    if (dash == std::string_view::npos) {
      return false;
    }
    const std::string_view agency = id.substr(0, dash);
    const std::string_view number = id.substr(dash + 1);
    return not agency.empty() and not number.empty() and
           std::ranges::all_of(agency, detail::is_upper_alnum) and
           std::ranges::all_of(number, ascii::is_alnum);
  }
};

/// NDBC: ^[A-Z0-9]{4,7}$, upper-cased. Most stations are five characters
/// (42001, BURL1); activestations.xml also lists four-character shore
/// stations (KATP, CWCI) and seven-digit ones (DART 5401000, 4403585), which
/// the owner accepted on 2026-10-16 (plan section 6). Letters and digits
/// only, so an id is always safe in a file path.
struct Ndbc {
  static constexpr std::size_t min_length = 4;
  static constexpr std::size_t max_length = 7;
  static constexpr DataSource source = DataSource::ndbc;
  static constexpr bool built = true;
  static constexpr NetworkFacts facts{
      .credit = "NOAA National Data Buoy Center",
      .licence = "Public domain (United States government)",
      .licence_url = "https://www.weather.gov/disclaimer",
      .home_url = "https://www.ndbc.noaa.gov",
      .caution = std::nullopt};
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    std::string out{id};
    std::ranges::transform(out, out.begin(), ascii::to_upper);
    return out;
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return id.size() >= min_length and id.size() <= max_length and
           std::ranges::all_of(id, detail::is_upper_alnum);
  }
};

/// A station of a tidal harmonics file (docs/harmonics-json.md 8.1): an id
/// `<source>:<local>`, at most 255 bytes of well-formed UTF-8, whose
/// namespace is a source token and whose local part has no control
/// characters (tide::station_namespace).
struct Harmonics {
  static constexpr DataSource source = DataSource::harmonics;
  [[nodiscard]] static constexpr std::string canonical(std::string_view id) {
    return std::string{id};
  }
  [[nodiscard]] static constexpr bool valid_id(std::string_view id) noexcept {
    return tide::station_namespace(id).has_value();
  }
};

}  // namespace provider

template <class P>
concept Provider = requires(std::string_view s) {
  { P::source } -> std::convertible_to<DataSource>;
  { P::canonical(s) } -> std::same_as<std::string>;
  { P::valid_id(s) } -> std::same_as<bool>;
};

enum class StationIdError : std::uint8_t {
  empty,    // nothing but whitespace
  invalid,  // fails the provider's id grammar (or is not a StationKey)
};

/// A station id of one provider. Passing a USGS id where a CO-OPS id is
/// expected does not compile, and a constructed id is always valid. Every id
/// is also a StationKey.
template <Provider P>
class StationId {
 public:
  /// Trims ASCII whitespace, canonicalizes (P::canonical), then validates.
  [[nodiscard]] static constexpr std::expected<StationId, StationIdError> make(
      std::string_view raw) {
    const std::string_view trimmed = ascii::trim(raw);
    if (trimmed.empty()) {
      return std::unexpected{StationIdError::empty};
    }
    std::string id = P::canonical(trimmed);
    if (not P::valid_id(id)) {
      return std::unexpected{StationIdError::invalid};
    }
    auto key = StationKey::make(std::move(id));
    if (not key) {
      return std::unexpected{StationIdError::invalid};
    }
    return StationId{*std::move(key)};
  }

  [[nodiscard]] constexpr std::string_view value() const& noexcept {
    return key_.view();
  }
  [[nodiscard]] std::string_view value() const&& = delete;
  [[nodiscard]] constexpr const StationKey& key() const& noexcept {
    return key_;
  }
  [[nodiscard]] const StationKey& key() const&& = delete;

  /// Ordered by the id text: map keys and sorted lists.
  friend constexpr auto operator<=>(const StationId&,
                                    const StationId&) = default;

 private:
  explicit constexpr StationId(StationKey k) : key_{std::move(k)} {}

  StationKey key_;
};

/// A provider's station as its station list describes it. What the station
/// can serve, a CO-OPS datum table included, is its Capabilities<P>
/// (mov/core/provider/capabilities.hpp): a USGS or NDBC station has no datum
/// table.
template <Provider P>
struct GaugeStation {
  StationId<P> id;
  StationText name;
  Location location;
  ValidRange validity;
  friend bool operator==(const GaugeStation&, const GaugeStation&) = default;
};

/// A station as files store it: its id and name, a WGS84 location
/// projected at the read boundary, and the file's own point when its CRS is
/// not WGS84. The name is the file's and may be empty: no reader makes one
/// up. A display shows the id instead; the station netCDF writer, whose
/// format needs a name, writes "Station <id>".
struct FileStation {
  StationKey id;
  StationText name;
  Location location;
  std::optional<NativePoint> native;
  std::optional<DataSource> source;
  friend bool operator==(const FileStation&, const FileStation&) = default;
};

template <Provider P>
[[nodiscard]] FileStation to_file_station(const GaugeStation<P>& g) {
  return {.id = g.id.key(),
          .name = g.name,
          .location = g.location,
          .native = std::nullopt,
          .source = P::source};
}

}  // namespace mov::core
