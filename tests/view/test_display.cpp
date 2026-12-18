// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Units and the display time zone (mov/view/display.hpp): a zone id's
// spelling, the zone menu built from the platform's ids, its rows and
// labels.

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/core/unit_system.hpp"
#include "mov/view/display.hpp"

namespace view = mov::view;

using view::DisplayZone;
using view::SystemZone;
using view::ZoneId;
using view::ZoneIdError;

namespace {

ZoneId zone(std::string_view id) {
  auto z = ZoneId::make(id);
  REQUIRE(z.has_value());
  return *std::move(z);
}

}  // namespace

TEST_CASE("a zone id is a tz database or Qt offset name", "[view][display]") {
  for (const std::string_view id :
       {"UTC", "America/Chicago", "America/Argentina/Buenos_Aires", "Etc/GMT+5",
        "Etc/GMT-14", "America/Port-au-Prince", "UTC-05:00", "EST5EDT"}) {
    INFO(id);
    const auto z = ZoneId::make(id);
    REQUIRE(z.has_value());
    CHECK(z->view() == id);
  }
  CHECK(ZoneId::make("") == std::unexpected{ZoneIdError::empty});
  CHECK(ZoneId::make(std::string(ZoneId::max_bytes, 'A')).has_value());
  CHECK(ZoneId::make(std::string(ZoneId::max_bytes + 1, 'A')) ==
        std::unexpected{ZoneIdError::too_long});
  for (const std::string_view bad :
       {" UTC", "UTC ", "/UTC", "America/", "America//Chicago", "Europe/Zürich",
        "UTC\t", "a.b", "a\\b"}) {
    INFO(bad);
    CHECK(ZoneId::make(bad) == std::unexpected{ZoneIdError::invalid_character});
  }
  CHECK(zone("America/Chicago") < zone("UTC"));
  CHECK(zone("UTC") == zone("UTC"));
}

TEST_CASE("the zone menu: the system's, UTC, then the ids in order",
          "[view][display]") {
  const std::vector<std::string> available{
      "Europe/Paris", "UTC", "America/Chicago", "bad id", "Europe/Paris",
      "Asia/Kolkata", ""};
  const std::vector<DisplayZone> menu = view::zone_menu(available);
  CHECK(menu == std::vector<DisplayZone>{
                    SystemZone{}, zone("UTC"), zone("America/Chicago"),
                    zone("Asia/Kolkata"), zone("Europe/Paris")});
  CHECK(view::zone_row(menu, SystemZone{}) == std::size_t{0});
  CHECK(view::zone_row(menu, zone("Asia/Kolkata")) == std::size_t{3});
  CHECK_FALSE(view::zone_row(menu, zone("Africa/Lagos")).has_value());
}

TEST_CASE("a platform without UTC or any id still has the system's zone",
          "[view][display]") {
  CHECK(view::zone_menu({}) == std::vector<DisplayZone>{SystemZone{}});
  const std::vector<std::string> no_utc{"Europe/Paris", "America/Chicago"};
  CHECK(view::zone_menu(no_utc) ==
        std::vector<DisplayZone>{SystemZone{}, zone("America/Chicago"),
                                 zone("Europe/Paris")});
}

TEST_CASE("a zone's label", "[view][display]") {
  CHECK(view::zone_label(SystemZone{}, "America/Chicago") ==
        "System (America/Chicago)");
  CHECK(view::zone_label(zone("UTC"), "America/Chicago") == "UTC");
}

TEST_CASE("the display choice starts metric in the system's zone",
          "[view][display]") {
  const view::DisplayChoice choice;
  CHECK(choice.units == mov::core::UnitSystem::metric);
  CHECK(choice.zone == DisplayZone{SystemZone{}});
}

TEST_CASE("display choices compare by units and zone", "[view][display]") {
  const DisplayZone system{SystemZone{}};
  const DisplayZone utc{zone("UTC")};
  CHECK(view::same_zone(system, system));
  CHECK(view::same_zone(utc, DisplayZone{zone("UTC")}));
  CHECK_FALSE(view::same_zone(system, utc));
  CHECK_FALSE(view::same_zone(utc, system));
  CHECK_FALSE(view::same_zone(utc, DisplayZone{zone("UTC-05:00")}));

  using mov::core::UnitSystem;
  const view::DisplayChoice chicago{.units = UnitSystem::english,
                                    .zone = zone("America/Chicago")};
  CHECK(chicago == view::DisplayChoice{.units = UnitSystem::english,
                                       .zone = zone("America/Chicago")});
  CHECK_FALSE(chicago == view::DisplayChoice{.units = UnitSystem::metric,
                                             .zone = zone("America/Chicago")});
  CHECK_FALSE(chicago == view::DisplayChoice{.units = UnitSystem::english,
                                             .zone = SystemZone{}});
}
