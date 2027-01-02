// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The words of the comparison (mov/app/comparison_words.hpp).

#include <QLocale>
#include <QString>
#include <QTimeZone>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <initializer_list>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/comparison_words.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/pair_moments.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/test/must.hpp"
#include "mov/view/comparison.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_span.hpp"
#include "mov/view/value_axis.hpp"

namespace words = mov::app::comparison_words;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;
using mov::test::must;

namespace {

const QLocale us{QLocale::English, QLocale::UnitedStates};
const core::Unit meter = core::LengthUnit::meter;
const view::LabelNotation cm = view::FixedNotation{.decimals = 2};

const core::Time sep16{std::chrono::sys_days{std::chrono::year{2004} / 9 / 16}};
const words::Times utc{.zone = QTimeZone::utc(), .now = sep16 + 240h};

const words::Who who{.run = QStringLiteral("Fine mesh"),
                     .gauge = QStringLiteral("Pensacola"),
                     .run_datum = core::VerticalDatum::navd88,
                     .gauge_datum = core::VerticalDatum::mllw};

[[nodiscard]] QString note(const std::vector<words::PeakOf>& runs,
                           bool lowest = false) {
  return words::note(us, runs, cm, lowest, utc);
}

/// `run`'s highest value, which the gauge missed.
[[nodiscard]] words::PeakOf missed(const char* run, double value, core::Time at,
                                   core::Gap gap) {
  return {
      .run = QString::fromLatin1(run),
      .peak = core::PeakWithheld{core::NotObserved{
          .gap = gap, .modeled = core::Extreme{.value = value, .time = at}}},
      .unit = meter};
}

[[nodiscard]] core::Length meters(double value) {
  return core::Length::in(value, core::LengthUnit::meter);
}

}  // namespace

TEST_CASE("a difference has its sign and its unit", "[app][comparison_words]") {
  CHECK(words::signed_quantity(us, 0.03, cm, meter) ==
        QStringLiteral("+0.03 m"));
  CHECK(words::signed_quantity(us, -0.16, cm, meter) ==
        QStringLiteral("\u22120.16 m"));
  // Neither sign for what rounds to nothing.
  CHECK(words::signed_quantity(us, -0.001, cm, meter) ==
        QStringLiteral("0.00 m"));
  CHECK(words::signed_quantity(us, 0.001, cm, meter) ==
        QStringLiteral("0.00 m"));
}

TEST_CASE("a measure without a unit", "[app][comparison_words]") {
  CHECK(words::ratio(us, 0.9871, 2) == QStringLiteral("0.99"));
  CHECK(words::ratio(us, 0.9871, 3) == QStringLiteral("0.987"));
  CHECK(words::ratio(us, -1.25, 1) == QStringLiteral("\u22121.3"));
  CHECK(words::ratio(us, -0.0001, 2) == QStringLiteral("0.00"));
  CHECK(words::ratio(us, std::nullopt, 2) == QStringLiteral("—"));
}

TEST_CASE("a duration to the minute", "[app][comparison_words]") {
  CHECK(words::duration(38min) == QStringLiteral("38 min"));
  CHECK(words::duration(90min) == QStringLiteral("1 h 30 min"));
  CHECK(words::duration(2h) == QStringLiteral("2 h"));
  CHECK(words::duration(10s) == QStringLiteral("1 min"));
  CHECK(words::duration(59min + 50s) == QStringLiteral("1 h"));
}

TEST_CASE("how far a gauge is, and what its heights are above",
          "[app][comparison_words]") {
  CHECK(words::distance(us, meters(42.7)) == QStringLiteral("43 m"));
  CHECK(words::distance(us, meters(999.7)) == QStringLiteral("1.0 km"));
  CHECK(words::distance(us, meters(1234.0)) == QStringLiteral("1.2 km"));

  CHECK(
      words::where(us, std::array{meters(43.0)}, core::VerticalDatum::navd88) ==
      QStringLiteral("43 m away · on NAVD88"));
  CHECK(words::where(us, std::array{meters(12.0), meters(43.0)},
                     std::nullopt) == QStringLiteral("up to 43 m away"));
  CHECK(words::where(us, {}, std::nullopt).isEmpty());
}

TEST_CASE("the days that a list has of a series", "[app][comparison_words]") {
  const std::chrono::sys_days first{std::chrono::year{1996} / 9 / 1};
  const std::chrono::sys_days last{std::chrono::year{2010} / 5 / 4};
  const auto days = [](core::ValidRange::Bounds bounds) {
    return words::days_listed(us, must(core::ValidRange::make(bounds)));
  };
  CHECK(days({.first = first, .last = last}) ==
        QStringLiteral("Sep 1, 1996 to May 4, 2010"));
  CHECK(days({.first = first, .last = std::nullopt}) ==
        QStringLiteral("from Sep 1, 1996 on"));
  CHECK(days({.first = std::nullopt, .last = last}) ==
        QStringLiteral("until May 4, 2010"));
}

TEST_CASE("why a run has no measures", "[app][comparison_words]") {
  const auto say = [](const view::NotCompared& why) {
    return words::not_compared(why, who, utc);
  };
  CHECK(say(core::ComparisonErrc::datums_differ) ==
        QStringLiteral("The gauge is on MLLW, Fine mesh on NAVD88."));
  CHECK(words::not_compared(core::ComparisonErrc::datums_differ,
                            {.run = who.run,
                             .gauge = who.gauge,
                             .run_datum = core::VerticalDatum::odn,
                             .gauge_datum = core::VerticalDatum::cd},
                            utc) ==
        QStringLiteral("The gauge is on Chart datum, Fine mesh on Ordnance "
                       "Datum (Newlyn)."));
  CHECK(say(core::ComparisonErrc::modeled_datum_unknown) ==
        QStringLiteral("The datum of Fine mesh is not stated."));
  CHECK(say(core::ComparisonErrc::observed_station_zero) ==
        QStringLiteral("This gauge gives heights above its own zero, not above "
                       "a common datum."));
  CHECK(say(view::NoSeries{.of = view::NoSeries::Of::gauge}) ==
        QStringLiteral("Pensacola has no observations here."));
  CHECK(say(view::RunAtOtherTime{
            .covers = {.first = sep16 - 192h, .last = sep16 + 48h}}) ==
        QStringLiteral("Fine mesh covers Sep 8 – 18, 2004."));
  CHECK(say(core::StepTooLong{.step = 3h}) ==
        QStringLiteral("Fine mesh has no value for 3 h there; 1 h is the "
                       "most we fill in."));
  CHECK(say(core::TooFewTimes{.matched = 1}) ==
        QStringLiteral("Fewer than two common times."));
  CHECK_FALSE(say(core::NonFiniteMoments{}).isEmpty());
}

TEST_CASE("one line for the runs whose highest values a gauge missed",
          "[app][comparison_words]") {
  const core::Time stop = sep16 + 5h + 36min;
  const core::Gap end{.last_before = stop, .first_after = std::nullopt};

  CHECK(note({missed("A", 2.31, sep16 + 8h + 30min, end),
              missed("B", 1.82, sep16 + 9h, end)}) ==
        QStringLiteral("Observations stop Sep 16, 05:36, before the runs' "
                       "highest values: 2.31 m at 08:30 and 1.82 m at 09:00."));
  // Its day where that is another one.
  CHECK(note({missed("A", 2.31, sep16 + 26h, end)}) ==
        QStringLiteral("Observations stop Sep 16, 05:36, before the run's "
                       "highest value: 2.31 m at Sep 17, 02:00."));
  CHECK(note({missed("A", 990.0, sep16 + 8h, end)}, true)
            .contains(QStringLiteral("the run's lowest value")));
  // The run was highest before the gauge stopped.
  CHECK(note({missed("A", 2.31, sep16 + 2h, end)}) ==
        QStringLiteral("Observations stop Sep 16, 05:36, so a higher value may "
                       "be missing."));
  CHECK(note({missed("A", 2.31, sep16 + 2h,
                     {.last_before = std::nullopt, .first_after = stop})}) ==
        QStringLiteral("Observations begin Sep 16, 05:36, after the run's "
                       "highest value: 2.31 m at 02:00."));
  CHECK(note({missed("A", 2.31, sep16 + 2h, {})}) ==
        QStringLiteral("Nothing was observed in this time."));
}

TEST_CASE("nothing is said of a peak that needs no word",
          "[app][comparison_words]") {
  core::PeakDifference peak{
      .unit = meter,
      .observed = {.value = 2.0, .first = sep16, .last = sep16},
      .modeled = {.value = 1.8, .first = sep16 + 1h, .last = sep16 + 1h},
      .step = 30min,
      .beyond_reach = std::nullopt};
  const auto of = [&peak] {
    return note({{.run = QStringLiteral("A"), .peak = peak, .unit = meter}});
  };
  CHECK(of().isEmpty());
  CHECK(note({}).isEmpty());
  // A higher one on another day is told.
  peak.beyond_reach = core::Extreme{.value = 2.5, .time = sep16 + 288h};
  CHECK(of() ==
        QStringLiteral("The highest value of A is 2.50 m, Sep 28, 00:00."));
}

TEST_CASE("a peak is told by its height and its time, or why it is not",
          "[app][comparison_words]") {
  const auto hourly = [](std::initializer_list<double> values) {
    std::vector<core::Time> times;
    std::vector<core::Sample> samples;
    for (const double value : values) {
      times.push_back(sep16 + std::chrono::hours{times.size()});
      samples.push_back(core::finite_or_missing(value));
    }
    return must(
        must(core::TimeSeries::make(
                 std::move(times), std::move(samples),
                 core::SeriesMeta::make(
                     {.quantity = core::Quantity::water_level, .unit = meter})))
            .assume_datum(core::VerticalDatum::navd88));
  };
  // Measured over nine hours; what is said of the peak is what `peak` says.
  view::Compared run = must(view::compare(
      hourly({0, 1, 2, 3, 4, 3, 2, 1, 0}), hourly({0, 1, 2, 3, 4, 3, 2, 1, 0}),
      must(core::TimeRange::make(sep16, sep16 + 24h))));
  const auto said = [&run](core::PeakResult peak) {
    run.peak = std::move(peak);
    return words::peak(us, run, cm);
  };
  const auto difference = [&said](double modeled,
                                  std::chrono::milliseconds later) {
    const core::Time at = sep16 + 4h;
    return said(core::PeakDifference{
        .unit = meter,
        .observed = {.value = 2.0, .first = at, .last = at},
        .modeled = {.value = modeled, .first = at + later, .last = at + later},
        .step = 30min,
        .beyond_reach = std::nullopt});
  };
  const auto told = [](const char* height, const char* timing) {
    return words::PeakText{
        words::PeakNumbers{.height = QString::fromUtf8(height),
                           .timing = QString::fromUtf8(timing)}};
  };
  CHECK(difference(1.79, 90min) == told("\u22120.21 m", "1 h 30 min late"));
  CHECK(difference(2.5, -60min) == told("+0.50 m", "1 h early"));
  CHECK(difference(2.0, 10min) == told("0.00 m", "within 30 min"));

  const auto why = [&said](const core::PeakWithheld& withheld) {
    const words::PeakText text = said(withheld);
    REQUIRE_FALSE(text.has_value());
    return text.error();
  };
  const core::Extreme first{.value = 1.0, .time = sep16};
  const core::Extreme last{.value = 1.0, .time = sep16 + 8h};
  CHECK(why(core::NotObserved{.gap = {}, .modeled = first}) ==
        QStringLiteral("not observed"));
  CHECK(why(core::NotModeled{.gap = {}, .observed = first}) ==
        QStringLiteral("not modeled"));
  CHECK(why(core::AtEdge{.observed = first, .modeled = first}) ==
        QStringLiteral("highest at the start"));
  CHECK(why(core::AtEdge{.observed = last, .modeled = first}) ==
        QStringLiteral("highest at the end"));
  CHECK(why(core::NoPeakNearby{.observed = first, .modeled = last}) ==
        QStringLiteral("no peak within 6 h"));

  // A file has the same words, and none for a peak with its numbers.
  CHECK(words::peak_remark(run) == QStringLiteral("no peak within 6 h"));
  CHECK(difference(1.79, 90min).has_value());
  CHECK(words::peak_remark(run).isEmpty());
  std::get<core::PeakDifference>(run.peak).beyond_reach =
      core::Extreme{.value = 2.5, .time = sep16 + 20h};
  CHECK(words::peak_remark(run) ==
        QStringLiteral("The highest value of the run is more than 6 h from the "
                       "observed peak."));

  // The line under the table has the time of the observed one.
  const auto noted = [](const core::PeakWithheld& withheld) {
    return note(
        {{.run = QStringLiteral("A"), .peak = withheld, .unit = meter}});
  };
  CHECK(noted(core::AtEdge{.observed = first, .modeled = last}) ==
        QStringLiteral("The observations are highest at an end of the time "
                       "compared, Sep 16, 00:00."));
  CHECK(noted(core::NotModeled{.gap = {}, .observed = first}) ==
        QStringLiteral("A has no value around the highest observation, Sep 16, "
                       "00:00."));
  CHECK(noted(core::NoPeakNearby{.observed = first, .modeled = last}) ==
        QStringLiteral("Within 6 h of the highest observation, Sep 16, 00:00, "
                       "A has no peak."));
}

TEST_CASE("why there are no numbers at all", "[app][comparison_words]") {
  using mov::fetch::Thrown;
  CHECK(words::no_measures(Thrown::out_of_memory)
            .contains(QStringLiteral("memory")));
  CHECK_FALSE(
      words::no_measures(Thrown::other).contains(QStringLiteral("memory")));
}

TEST_CASE("the gauge's highest value beside runs", "[app][comparison_words]") {
  using view::SeriesRole;
  using view::TileKind;
  const core::QuantityId level{core::Quantity::water_level};
  const core::QuantityId pressure{core::Quantity::air_pressure};
  CHECK(words::label_of_highest(TileKind::peak_observed, SeriesRole::observed,
                                level) == QStringLiteral("Highest observed"));
  CHECK(words::label_of_highest(TileKind::peak_predicted, SeriesRole::predicted,
                                level) == QStringLiteral("Predicted"));
  CHECK(words::label_of_highest(TileKind::highest, SeriesRole::predicted,
                                level) == QStringLiteral("Predicted"));
  CHECK(words::label_of_highest(TileKind::lowest, SeriesRole::other,
                                pressure) == QStringLiteral("Lowest observed"));
  CHECK(words::label_of_highest(TileKind::highest, SeriesRole::other,
                                pressure) == std::nullopt);
  CHECK(words::label_of_highest(TileKind::lowest, SeriesRole::other, level) ==
        std::nullopt);
}
