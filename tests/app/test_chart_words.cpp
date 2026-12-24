// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The chart's words (mov/app/chart_words.hpp; docs/chart-design.md §5.5,
// §7.1, §7.5), in English over hand-made zone tables.

#include <QLocale>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include "chart_test_support.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/view/time_ticks.hpp"
#include "mov/view/value_axis.hpp"
#include "mov/view/zone_offsets.hpp"

namespace core = mov::core;
namespace view = mov::view;
namespace words = mov::app::chart_words;
using namespace mov::test::chart;

namespace {

const QLocale english{QLocale::English, QLocale::UnitedStates};

/// Chicago's winter, all year.
[[nodiscard]] view::ZoneOffsets cst() {
  auto made =
      view::ZoneOffsets::make(range(t0 - 24h * 800, t0 + 24h * 800),
                              {.offset = -6h, .abbreviation = "CST"}, {});
  REQUIRE(made.has_value());
  return *std::move(made);
}

/// 2026-11-01 02:00 CDT, when Chicago sets its clocks back an hour.
const core::Time fall_back{
    std::chrono::sys_days{std::chrono::year{2026} / 11 / 1} + 7h};

[[nodiscard]] view::ZoneOffsets clocks_back(std::string before,
                                            std::string after) {
  auto made = view::ZoneOffsets::make(
      range(fall_back - 240h, fall_back + 240h),
      {.offset = -5h, .abbreviation = std::move(before)},
      {{.at = fall_back,
        .clock = {.offset = -6h, .abbreviation = std::move(after)}}});
  REQUIRE(made.has_value());
  return *std::move(made);
}

[[nodiscard]] QStringList ticks(core::TimeRange window,
                                const view::ZoneOffsets& zone, double room) {
  QStringList out;
  const auto made = view::time_ticks(
      window, {.extent_px = room, .min_spacing_px = 60.0}, zone);
  for (const view::TimeTick& tick : made.ticks()) {
    out << words::tick(english, tick, zone);
  }
  return out;
}

[[nodiscard]] QStringList list(std::initializer_list<const char*> texts) {
  QStringList out;
  for (const char* text : texts) {
    out << QString::fromUtf8(text);
  }
  return out;
}

}  // namespace

TEST_CASE("numbers follow the notation", "[app][chart][chart_words]") {
  CHECK(words::number(english, 0.25, view::FixedNotation{.decimals = 3}) ==
        QStringLiteral("0.250"));
  CHECK(words::number(english, -1234.5, view::FixedNotation{.decimals = 1}) ==
        QStringLiteral("-1,234.5"));
  CHECK(words::number(
            english, 1.25e-13,
            view::ScientificNotation{.exponent = -13, .significant = 3}) ==
        QStringLiteral("1.25e-13"));
  // A rounded zero has no sign.
  CHECK(words::number(english, -0.0001, view::FixedNotation{.decimals = 2}) ==
        QStringLiteral("0.00"));
  CHECK(words::quantity(english, 0.589, view::FixedNotation{.decimals = 3},
                        core::LengthUnit::meter) == QStringLiteral("0.589 m"));
  CHECK(words::quantity(english, 7.0, view::FixedNotation{.decimals = 1},
                        std::nullopt) == QStringLiteral("7.0"));
  // The locale's separators.
  CHECK(words::number(QLocale{QLocale::German}, 0.25,
                      view::FixedNotation{.decimals = 2}) ==
        QStringLiteral("0,25"));
}

TEST_CASE("time ticks by kind", "[app][chart][chart_words]") {
  CHECK(ticks(range(t0 - 6h, t0 + 12h), cst(), 440.0) ==
        list({"18:00", "21:00", "Dec 19", "03:00", "06:00", "09:00"}));
  CHECK(ticks(range(t0, t0 + 24h * 100), cst(), 300.0) ==
        list({"Jan 2027", "Feb 2027", "Mar 2027"}));
}

TEST_CASE("a repeated hour says which it is", "[app][chart][chart_words]") {
  const auto window = range(fall_back - 3h, fall_back + 2h);
  CHECK(ticks(window, clocks_back("CDT", "CST"), 400.0) ==
        list({"23:00", "Nov 1", "01:00 CDT", "01:00 CST", "02:00"}));
  // One name on both sides, as Moscow's in 2014: the offsets.
  CHECK(
      ticks(window, clocks_back("XST", "XST"), 400.0) ==
      list({"23:00", "Nov 1", "01:00 UTC−05:00", "01:00 UTC−06:00", "02:00"}));
  CHECK(words::moment(english, fall_back - 30min, clocks_back("XST", "XST"),
                      words::Year::left_out) ==
        QStringLiteral("Nov 1, 01:30 UTC−05:00"));
  CHECK(words::moment(english, fall_back + 30min, clocks_back("CDT", "CST"),
                      words::Year::named) ==
        QStringLiteral("Nov 1, 2026, 01:30 CST"));
}

TEST_CASE("the zone's names in a window", "[app][chart][chart_words]") {
  const auto zone = clocks_back("CDT", "CST");
  CHECK(words::zone_names(range(fall_back - 2h, fall_back), zone) ==
        QStringLiteral("CDT"));
  CHECK(words::zone_names(range(fall_back - 2h, fall_back + 2h), zone) ==
        QStringLiteral("CDT/CST"));
  CHECK(words::zone_names(range(fall_back - 2h, fall_back + 2h),
                          clocks_back("MSK", "MSK")) == QStringLiteral("MSK"));
}

TEST_CASE("the window in words", "[app][chart][chart_words]") {
  const auto zone = cst();
  const auto text = [&](core::Time begin, core::Time end) {
    return words::window(english, range(begin, end), zone);
  };
  CHECK(text(t0 + 6h, t0 + 14h) == QStringLiteral("Dec 19, 06:00 – 14:00"));
  CHECK(text(t0 + 6h, t0 + 26h) ==
        QStringLiteral("Dec 19, 06:00 to Dec 20, 02:00"));
  // To the end of the day: a time of the next one.
  CHECK(text(t0 + 6h, t0 + 24h) ==
        QStringLiteral("Dec 19, 06:00 to Dec 20, 00:00"));
  CHECK(text(t0, t0 + 48h) == QStringLiteral("Dec 19 to Dec 20"));
  CHECK(text(t0, t0 + 24h) == QStringLiteral("Dec 19"));
  // The chart's own end is a millisecond past the last sample.
  CHECK(text(t0, t0 + 48h + 1ms) == QStringLiteral("Dec 19 to Dec 20"));
  // Years when the two written ends differ in theirs.
  CHECK(text(t0, t0 + 24h * 20) ==
        QStringLiteral("Dec 19, 2026 to Jan 7, 2027"));
  CHECK(text(t0 + 6h, t0 + 24h * 13 + 6h) ==
        QStringLiteral("Dec 19, 2026, 06:00 to Jan 1, 2027, 06:00"));
  // To New Year's midnight: the last day shown is in the old year.
  CHECK(text(t0, t0 + 24h * 13) == QStringLiteral("Dec 19 to Dec 31"));

  CHECK(words::window_in_full(english, range(t0 + 6h, t0 + 26h), zone) ==
        QStringLiteral("Dec 19, 2026, 06:00 CST to Dec 20, 2026, 02:00 CST"));
}

TEST_CASE("the chart in words", "[app][chart][chart_words]") {
  auto specs = gauge_specs();
  const auto content = content_from(specs, range(t0, t0 + 96h));
  CHECK(words::description(english, content, {true, true, false},
                           range(t0, t0 + 72h)) ==
        QStringLiteral(
            "Observed from 0.05 m to 0.55 m. Predicted from 0.00 m to 0.40 m. "
            "Hidden: Residual. "
            "Dec 19, 2026, 00:00 CST to Dec 22, 2026, 00:00 CST."));
  CHECK(
      words::description(english, content, {true, false, false},
                         range(t0 + 80h, t0 + 90h)) ==
      QStringLiteral("Observed has no value here. Hidden: Predicted, Residual. "
                     "Dec 22, 2026, 08:00 CST to Dec 22, 2026, 18:00 CST."));
  CHECK(words::description(english, {}, {}, range(t0, t0 + 1h)).isEmpty());
}
