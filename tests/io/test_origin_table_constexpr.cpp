// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

// The one row per origin: what the rows say of the services in use, and the
// rules that stop a wrong row from compiling, on rows made up here.

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <ranges>

#include "mov/io/wire/origin_table.hpp"

using mov::io::wire::agree;
using mov::io::wire::BadRequest;
using mov::io::wire::base;
using mov::io::wire::Credential;
using mov::io::wire::host_name;
using mov::io::wire::is_sound;
using mov::io::wire::NotFound;
using mov::io::wire::Origin;
using mov::io::wire::origin_table;
using mov::io::wire::OriginRow;
using mov::io::wire::row_of;
using mov::io::wire::takes_usgs_key;
using std::chrono::milliseconds;
using std::chrono::minutes;

namespace {

/// A network's row as one would be added, with the fields a case changes.
constexpr OriginRow good{.origin = Origin::github,
                         .base = "https://gauges.example.org",
                         .name = "Example gauges",
                         .in_flight = 2,
                         .spacing = milliseconds{200}};

template <class Change>
constexpr OriginRow with(Change change) {
  OriginRow row = good;
  change(row);
  return row;
}

}  // namespace

TEST_CASE("the origins' addresses", "[io][wire][origin]") {
  STATIC_REQUIRE(base(Origin::coops_data) ==
                 "https://api.tidesandcurrents.noaa.gov");
  STATIC_REQUIRE(base(Origin::coops_metadata) ==
                 "https://api.tidesandcurrents.noaa.gov");
  STATIC_REQUIRE(base(Origin::usgs) == "https://api.waterdata.usgs.gov");
  STATIC_REQUIRE(base(Origin::ndbc) == "https://www.ndbc.noaa.gov");
  STATIC_REQUIRE(base(Origin::github) == "https://api.github.com");
  STATIC_REQUIRE(host_name(row_of(Origin::ndbc)) == "www.ndbc.noaa.gov");
}

TEST_CASE("what each origin's 404 and 400 mean", "[io][wire][origin]") {
  STATIC_REQUIRE(row_of(Origin::ndbc).not_found == NotFound::absent);
  STATIC_REQUIRE(row_of(Origin::coops_data).not_found == NotFound::fail);
  STATIC_REQUIRE(row_of(Origin::usgs).not_found == NotFound::fail);
  STATIC_REQUIRE(row_of(Origin::coops_data).bad_request ==
                 BadRequest::read_body);
  STATIC_REQUIRE(row_of(Origin::coops_metadata).bad_request ==
                 BadRequest::read_body);
  STATIC_REQUIRE(row_of(Origin::usgs).bad_request == BadRequest::fail);
}

TEST_CASE("only USGS takes the USGS key", "[io][wire][origin][key]") {
  STATIC_REQUIRE(takes_usgs_key(row_of(Origin::usgs)));
  STATIC_REQUIRE_FALSE(takes_usgs_key(row_of(Origin::coops_data)));
  STATIC_REQUIRE_FALSE(takes_usgs_key(row_of(Origin::coops_metadata)));
  STATIC_REQUIRE_FALSE(takes_usgs_key(row_of(Origin::ndbc)));
  STATIC_REQUIRE_FALSE(takes_usgs_key(row_of(Origin::github)));
  // A limit of its own with the key is not what sends it.
  STATIC_REQUIRE_FALSE(takes_usgs_key(good));
  STATIC_REQUIRE(takes_usgs_key(
      with([](OriginRow& r) { r.credential = Credential::usgs_key; })));
  STATIC_REQUIRE_FALSE(is_sound(
      with([](OriginRow& r) { r.in_flight_with_usgs_key = std::uint8_t{4}; })));
}

TEST_CASE("no service of the first networks withholds a request",
          "[io][wire][origin]") {
  // CO-OPS, USGS, NDBC and GitHub; the plain gauges' networks say when they
  // have new data.
  STATIC_REQUIRE(std::ranges::all_of(
      origin_table | std::views::take(5),
      [](const OriginRow& row) { return row.update_interval == minutes{0}; }));
}

TEST_CASE("a base is https and a server, nothing more", "[io][wire][origin]") {
  constexpr auto based = [](const char* base) {
    return is_sound(with([base](OriginRow& r) { r.base = base; }));
  };
  STATIC_REQUIRE(based("https://gauges.example.org"));
  STATIC_REQUIRE(based("https://gauges.example.org:8443"));
  STATIC_REQUIRE_FALSE(based("http://gauges.example.org"));
  STATIC_REQUIRE_FALSE(based(""));
  STATIC_REQUIRE_FALSE(based("https://"));
  STATIC_REQUIRE_FALSE(based("https://:443"));
  STATIC_REQUIRE_FALSE(based("gauges.example.org"));
  STATIC_REQUIRE_FALSE(based("ftp://gauges.example.org"));
  STATIC_REQUIRE_FALSE(based("https://gauges.example.org/"));
  STATIC_REQUIRE_FALSE(based("https://gauges.example.org/api"));
  STATIC_REQUIRE_FALSE(based("https://user@gauges.example.org"));
  STATIC_REQUIRE_FALSE(based("https://Gauges.example.org"));
}

TEST_CASE("limits that would stop every exchange are refused",
          "[io][wire][origin]") {
  STATIC_REQUIRE_FALSE(is_sound(with([](OriginRow& r) { r.in_flight = 0; })));
  constexpr auto with_the_key = [](std::uint8_t in_flight) {
    return with([in_flight](OriginRow& r) {
      r.credential = Credential::usgs_key;
      r.in_flight_with_usgs_key = in_flight;
    });
  };
  STATIC_REQUIRE_FALSE(is_sound(with_the_key(1)));
  STATIC_REQUIRE(is_sound(with_the_key(2)));
  STATIC_REQUIRE_FALSE(
      is_sound(with([](OriginRow& r) { r.spacing = milliseconds{-1}; })));
  STATIC_REQUIRE_FALSE(
      is_sound(with([](OriginRow& r) { r.update_interval = minutes{-1}; })));
  STATIC_REQUIRE_FALSE(is_sound(with([](OriginRow& r) { r.name = ""; })));
}

TEST_CASE("origins on one server have one set of limits",
          "[io][wire][origin]") {
  STATIC_REQUIRE(agree(good, good));
  STATIC_REQUIRE_FALSE(
      agree(good, with([](OriginRow& r) { r.in_flight = 1; })));
  STATIC_REQUIRE_FALSE(
      agree(good, with([](OriginRow& r) { r.spacing = milliseconds{0}; })));
  // The port is not the server.
  constexpr OriginRow other_port = with([](OriginRow& r) {
    r.base = "https://gauges.example.org:8443";
    r.in_flight = 1;
  });
  STATIC_REQUIRE(host_name(other_port) == "gauges.example.org");
  STATIC_REQUIRE_FALSE(agree(good, other_port));
  // What a 404 means is each API's own.
  STATIC_REQUIRE(agree(
      good, with([](OriginRow& r) { r.not_found = NotFound::read_body; })));
  STATIC_REQUIRE(agree(good, with([](OriginRow& r) {
                         r.base = "https://other.example.org";
                         r.in_flight = 1;
                       })));
}
