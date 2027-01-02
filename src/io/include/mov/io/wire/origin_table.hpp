// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

#include "mov/core/enum_table.hpp"

/// The services the app asks, one row each: where a service is, how hard it
/// may be pressed, and what its error statuses mean.
namespace mov::io::wire {

/// A service the app talks to, at one scheme, host and port. Two may share a
/// server (the CO-OPS data and metadata APIs): a fetch tells them apart, and
/// the server's limits hold for both together. A new one is an enumerator
/// here, its name in is_last, and its row in origin_table.
enum class Origin : std::uint8_t {
  coops_data,
  coops_metadata,
  usgs,
  ndbc,
  github,
  kartverket,
  pegelonline,
  uk_ea,
  eccc,
  jma,
  ioos,
  geonet,
  qld_water,
  qld_data,
  vic_water,
  sa_water
};

/// What an origin's 404 means.
enum class NotFound : std::uint8_t {
  fail,       ///< the request was wrong, or the service has changed
  absent,     ///< there is nothing of that name: no data, not a failure
  read_body,  ///< the body says which: no data, or what was wrong
};

/// What an origin's 400 means.
enum class BadRequest : std::uint8_t {
  fail,
  read_body,  ///< the body may state why the service refused
};

/// A secret of the user's that an origin is sent.
enum class Credential : std::uint8_t { none, usgs_key };

struct OriginRow {
  Origin origin;
  /// "https://host" or "https://host:port": lower case, no trailing slash.
  /// Nothing is asked over http, where an answer can be changed on its way.
  std::string_view base;
  /// As a message names it.
  std::string_view name;
  /// The most exchanges at once, and the least time between two starts. They
  /// are the server's, so every origin on it has the same.
  std::uint8_t in_flight;
  std::chrono::milliseconds spacing;
  Credential credential = Credential::none;
  /// The most at once with the user's USGS key, where that is more.
  std::optional<std::uint8_t> in_flight_with_usgs_key = std::nullopt;
  NotFound not_found = NotFound::fail;
  BadRequest bad_request = BadRequest::fail;
  /// How often the service has new data. A request answered less than this
  /// ago is not sent again: its answer is given again. At 0 every request
  /// for data still arriving is sent.
  std::chrono::minutes update_interval{0};
  /// Whether it says "too many requests" in the body of a 200. Then the place
  /// of an exchange is not free before its body is read: the next request
  /// would go out in the very pause that the body asks for.
  bool limits_in_body = false;
};

/// Every origin, in enumerator order. CO-OPS publishes no number for its
/// limits, though throttling exists; USGS allows a keyed client more; NDBC is
/// a file server; GitHub gets one request, the update check. Of the others
/// Kartverket (about 20 requests a second) and Canada (one a second, all day)
/// publish a number, and the rest are pressed gently: a shared research
/// server, services that take seconds for an answer, and Victoria's, which
/// counts the megabytes of an hour.
inline constexpr std::array origin_table{
    OriginRow{.origin = Origin::coops_data,
              .base = "https://api.tidesandcurrents.noaa.gov",
              .name = "NOAA CO-OPS data API",
              .in_flight = 2,
              .spacing = std::chrono::milliseconds{200},
              .bad_request = BadRequest::read_body},
    OriginRow{.origin = Origin::coops_metadata,
              .base = "https://api.tidesandcurrents.noaa.gov",
              .name = "NOAA CO-OPS metadata API",
              .in_flight = 2,
              .spacing = std::chrono::milliseconds{200},
              .bad_request = BadRequest::read_body},
    OriginRow{.origin = Origin::usgs,
              .base = "https://api.waterdata.usgs.gov",
              .name = "USGS Water Data API",
              .in_flight = 2,
              .spacing = std::chrono::milliseconds{0},
              .credential = Credential::usgs_key,
              .in_flight_with_usgs_key = std::uint8_t{4}},
    OriginRow{.origin = Origin::ndbc,
              .base = "https://www.ndbc.noaa.gov",
              .name = "NDBC",
              .in_flight = 1,
              .spacing = std::chrono::milliseconds{250},
              .not_found = NotFound::absent},
    OriginRow{.origin = Origin::github,
              .base = "https://api.github.com",
              .name = "GitHub",
              .in_flight = 1,
              .spacing = std::chrono::milliseconds{0}},
    OriginRow{.origin = Origin::kartverket,
              .base = "https://vannstand.kartverket.no",
              .name = "Kartverket tide API",
              .in_flight = 2,
              .spacing = std::chrono::milliseconds{200},
              .update_interval = std::chrono::minutes{10}},
    OriginRow{.origin = Origin::pegelonline,
              .base = "https://pegelonline.wsv.de",
              .name = "PEGELONLINE",
              .in_flight = 2,
              .spacing = std::chrono::milliseconds{200},
              .not_found = NotFound::read_body},
    OriginRow{.origin = Origin::uk_ea,
              .base = "https://environment.data.gov.uk",
              .name = "Environment Agency flood monitoring API",
              .in_flight = 2,
              .spacing = std::chrono::milliseconds{250},
              .update_interval = std::chrono::minutes{15}},
    OriginRow{.origin = Origin::eccc,
              .base = "https://api.weather.gc.ca",
              .name = "MSC GeoMet",
              .in_flight = 2,
              .spacing = std::chrono::milliseconds{500}},
    OriginRow{.origin = Origin::jma,
              .base = "https://www.data.jma.go.jp",
              .name = "Japan Meteorological Agency",
              .in_flight = 1,
              .spacing = std::chrono::milliseconds{500},
              .not_found = NotFound::absent},
    OriginRow{.origin = Origin::ioos,
              .base = "https://erddap.sensors.ioos.us",
              .name = "IOOS sensor data server",
              .in_flight = 1,
              .spacing = std::chrono::milliseconds{500},
              .not_found = NotFound::read_body},
    OriginRow{.origin = Origin::geonet,
              .base = "https://tilde.geonet.org.nz",
              .name = "GeoNet Tilde API",
              .in_flight = 2,
              .spacing = std::chrono::milliseconds{200}},
    OriginRow{.origin = Origin::qld_water,
              .base = "https://water-monitoring.information.qld.gov.au",
              .name = "Queensland water monitoring service",
              .in_flight = 1,
              .spacing = std::chrono::milliseconds{500},
              .limits_in_body = true},
    OriginRow{.origin = Origin::qld_data,
              .base = "https://www.data.qld.gov.au",
              .name = "Queensland open data portal",
              .in_flight = 1,
              .spacing = std::chrono::milliseconds{500}},
    OriginRow{.origin = Origin::vic_water,
              .base = "https://data.water.vic.gov.au",
              .name = "Victoria water data service",
              .in_flight = 1,
              .spacing = std::chrono::milliseconds{5000},
              .limits_in_body = true},
    OriginRow{.origin = Origin::sa_water,
              .base = "https://water.data.sa.gov.au",
              .name = "Water Data SA",
              .in_flight = 1,
              .spacing = std::chrono::milliseconds{1000}},
};

/// The server's name: the base without scheme and port.
[[nodiscard]] constexpr std::string_view host_name(
    const OriginRow& row) noexcept {
  constexpr std::string_view separator = "://";
  const std::size_t scheme_end = row.base.find(separator);
  if (scheme_end == std::string_view::npos) {
    return {};
  }
  const std::string_view authority =
      row.base.substr(scheme_end + separator.size());
  return authority.substr(0, authority.find(':'));
}

/// Whether the origin is sent the USGS key.
[[nodiscard]] constexpr bool takes_usgs_key(const OriginRow& row) noexcept {
  return row.credential == Credential::usgs_key;
}

/// Whether the row's base is https and a server, and nothing more.
[[nodiscard]] constexpr bool names_a_server(const OriginRow& row) noexcept {
  constexpr std::string_view scheme = "https://";
  constexpr std::string_view in_authority =
      "abcdefghijklmnopqrstuvwxyz0123456789.-:";
  return row.base.starts_with(scheme) and not host_name(row).empty() and
         row.base.find_first_not_of(in_authority, scheme.size()) ==
             std::string_view::npos;
}

/// Whether a row can be used: a server at https, limits that let an exchange
/// start, and none for a key that is not sent.
[[nodiscard]] constexpr bool is_sound(const OriginRow& row) noexcept {
  const bool can_start =
      row.in_flight > 0 and
      row.in_flight_with_usgs_key.value_or(row.in_flight) >= row.in_flight and
      row.spacing >= std::chrono::milliseconds{0};
  const bool key_is_sent =
      takes_usgs_key(row) or not row.in_flight_with_usgs_key;
  return names_a_server(row) and can_start and key_is_sent and
         not row.name.empty() and
         row.update_interval >= std::chrono::minutes{0};
}

/// Whether two rows can stand side by side: origins on one server give it the
/// same limits.
[[nodiscard]] constexpr bool agree(const OriginRow& a,
                                   const OriginRow& b) noexcept {
  return host_name(a) != host_name(b) or
         (a.in_flight == b.in_flight and a.spacing == b.spacing and
          a.in_flight_with_usgs_key == b.in_flight_with_usgs_key);
}

/// Whether `origin` is the last enumerator. A switch without a default, so a
/// new enumerator stops the build here (-Wswitch); the static_assert below
/// then holds only once origin_table has its row.
[[nodiscard]] constexpr bool is_last(Origin origin) noexcept {
  // #lizard forgives (one branch, however long the list)
  switch (origin) {
    case Origin::coops_data:
    case Origin::coops_metadata:
    case Origin::usgs:
    case Origin::ndbc:
    case Origin::github:
    case Origin::kartverket:
    case Origin::pegelonline:
    case Origin::uk_ea:
    case Origin::eccc:
    case Origin::jma:
    case Origin::ioos:
    case Origin::geonet:
    case Origin::qld_water:
    case Origin::qld_data:
    case Origin::vic_water:
      return false;
    case Origin::sa_water:
      break;
  }
  return true;
}

static_assert(is_last(origin_table.back().origin) and
                  core::indexed_by_enumerator(origin_table, &OriginRow::origin),
              "origin_table has a row per Origin, in order");
static_assert(std::ranges::all_of(origin_table, is_sound),
              "a base is https and a server, and the limits let it be asked");
static_assert(std::ranges::all_of(origin_table,
                                  [](const OriginRow& a) {
                                    return std::ranges::all_of(
                                        origin_table, [&a](const OriginRow& b) {
                                          return agree(a, b);
                                        });
                                  }),
              "origins on one server have the same limits");

static_assert(std::ranges::all_of(origin_table,
                                  [](const OriginRow& row) {
                                    return not takes_usgs_key(row) or
                                           host_name(row) ==
                                               "api.waterdata.usgs.gov";
                                  }),
              "the user's USGS key goes to the USGS API and nowhere else");

/// The origin's row.
[[nodiscard]] constexpr const OriginRow& row_of(Origin origin) noexcept {
  return origin_table[static_cast<std::size_t>(std::to_underlying(origin))];
}

/// The origin as "https://host": no trailing slash.
[[nodiscard]] constexpr std::string_view base(Origin origin) noexcept {
  return row_of(origin).base;
}

}  // namespace mov::io::wire
