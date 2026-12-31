// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// app::zone_offsets (mov/app/zone_offsets.hpp; docs/chart-design.md §5.5):
// the table agrees with QTimeZone, and every setting has a name.

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QTimeZone>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <string>

#include "mov/app/zone_offsets.hpp"
#include "mov/core/time.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/zone_offsets.hpp"

namespace app = mov::app;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

namespace {

core::Time utc(int year, unsigned month, unsigned day) {
  using namespace std::chrono;
  return sys_days{std::chrono::year{year} / static_cast<int>(month) /
                  static_cast<int>(day)};
}

core::TimeRange range(core::Time begin, core::Time end) {
  const auto made = core::TimeRange::make(begin, end);
  REQUIRE(made.has_value());
  return *made;
}

QTimeZone zone(const char* id) {
  const QTimeZone z{QByteArray{id}};
  REQUIRE(z.isValid());
  return z;
}

int qt_offset(const QTimeZone& z, core::Time at) {
  return z.offsetFromUtc(QDateTime::fromMSecsSinceEpoch(
      at.time_since_epoch().count(), QTimeZone::utc()));
}

}  // namespace

TEST_CASE("zone_offsets agrees with QTimeZone every half hour",
          "[app][chart][zone_offsets]") {
  struct Case {
    const char* id;
    core::TimeRange span;
  };
  const Case c = GENERATE(
      Case{"America/Chicago", range(utc(2026, 1, 1), utc(2027, 1, 1))},
      Case{"America/Phoenix", range(utc(2026, 1, 1), utc(2026, 12, 1))},
      Case{"Australia/Lord_Howe", range(utc(2026, 1, 1), utc(2027, 1, 1))},
      Case{"America/Santiago", range(utc(2026, 1, 1), utc(2027, 1, 1))},
      Case{"Pacific/Apia", range(utc(2011, 12, 1), utc(2012, 2, 1))},
      Case{"Africa/Monrovia", range(utc(1971, 12, 20), utc(1972, 1, 20))},
      Case{"UTC", range(utc(2026, 1, 1), utc(2026, 2, 1))});
  INFO(c.id);
  const QTimeZone z = zone(c.id);
  const view::ZoneOffsets table = app::zone_offsets(z, c.span);

  // The day either side: ChartContent and the wording of a repeated hour.
  CHECK(table.covers().begin() == c.span.begin() - 24h);
  CHECK(table.covers().end() == c.span.end() + 24h);
  bool same = true;
  bool named = true;
  for (core::Time t = table.covers().begin(); t < table.covers().end();
       t += 30min) {
    const view::ClockSetting& clock = table.clock_at(t);
    same = same and clock.offset.count() == qt_offset(z, t);
    named = named and not clock.abbreviation.empty();
  }
  CHECK(same);
  CHECK(named);
}

TEST_CASE("zone_offsets names every setting", "[app][chart][zone_offsets]") {
  const auto year = range(utc(2026, 1, 1), utc(2027, 1, 1));
  const auto chicago = app::zone_offsets(zone("America/Chicago"), year);
  CHECK(chicago.transitions().size() == 2);
#ifndef Q_OS_WIN  // Windows may not know "CST"
  CHECK(chicago.clock_at(utc(2026, 1, 2)).abbreviation == "CST");
  CHECK(chicago.clock_at(utc(2026, 7, 2)).abbreviation == "CDT");
#endif
  // The tz database gives Sao Paulo a number, "-03", and Windows and macOS
  // "GMT-3".
  const auto sao_paulo = app::zone_offsets(zone("America/Sao_Paulo"), year);
  CHECK(sao_paulo.clock_at(utc(2026, 7, 2)).abbreviation == "UTC−03:00");
}

TEST_CASE("zone_offsets is total", "[app][chart][zone_offsets]") {
  const auto year = range(utc(2026, 1, 1), utc(2027, 1, 1));
  SECTION("an invalid zone is UTC") {
    const auto table = app::zone_offsets(QTimeZone{}, year);
    CHECK(table.clock_at(utc(2026, 5, 1)) ==
          view::ClockSetting{.offset = 0s, .abbreviation = "UTC"});
  }
  SECTION("all of time, with more changes than a table holds") {
    const auto ever = range(core::Time::min(), core::Time::max());
    const auto table = app::zone_offsets(zone("America/Chicago"), ever);
    CHECK(table.covers() == ever);
    CHECK(table.transitions().empty());
  }
}

TEST_CASE("clock_name takes the platform's abbreviation, and no other text",
          "[app][chart][zone_offsets]") {
  struct Case {
    const char* given;
    std::chrono::seconds offset;
    const char* shown;
  };
  // As Linux ("-03"), and macOS and Windows ("GMT-3") give them.
  const Case c = GENERATE(
      Case{"CST", -6h, "CST"}, Case{"AEDT", 11h, "AEDT"},
      Case{"ChST", 10h, "ChST"}, Case{"UTC", 0h, "UTC"}, Case{"GMT", 0h, "GMT"},
      Case{"", -3h, "UTC−03:00"}, Case{"-03", -3h, "UTC−03:00"},
      Case{"+0545", 5h + 45min, "UTC+05:45"}, Case{"GMT-3", -3h, "UTC−03:00"},
      Case{"GMT−3", -3h, "UTC−03:00"},
      Case{"GMT+5:30", 5h + 30min, "UTC+05:30"},
      Case{"GMT+11", 11h, "UTC+11:00"}, Case{"UTC+3", 3h, "UTC+03:00"},
      Case{"UTC+05:45", 5h + 45min, "UTC+05:45"},
      Case{"Moscow Standard Time", 3h, "UTC+03:00"},
      Case{"Moskauer Normalzeit", 3h, "UTC+03:00"},
      Case{"Москва, стандартное время", 3h, "UTC+03:00"},
      Case{"Московское", 3h, "UTC+03:00"}, Case{"МСК", 3h, "UTC+03:00"});
  INFO(c.given);
  CHECK(app::clock_name(QString::fromUtf8(c.given), c.offset) == c.shown);
}

TEST_CASE("offset_name", "[app][chart][zone_offsets]") {
  CHECK(app::offset_name(0s) == "UTC");
  CHECK(app::offset_name(-5h) == "UTC−05:00");
  CHECK(app::offset_name(5h + 45min) == "UTC+05:45");
  CHECK(app::offset_name(-(44min + 30s)) == "UTC−00:44:30");
}
