// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The compare panel's words (mov/app/compare_words.hpp; docs/chart-design.md
// §7.3): what a row says of a member without a line, and the notes. A drawn
// line's datum, interval and peak are test_compare_panel.cpp's.

#include <QLocale>
#include <QString>
#include <QStringList>
#include <QTimeZone>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "catalog_test_support.hpp"
#include "chart_test_support.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_words.hpp"
#include "mov/app/details.hpp"
#include "mov/app/station_fetch.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_ops.hpp"
#include "mov/core/skill.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/error.hpp"
#include "mov/view/compare.hpp"
#include "mov/view/coops_menus.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/peak_against.hpp"
#include "mov/view/query_state.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/value_axis.hpp"

namespace {

using mov::app::MemberStanding;
using mov::app::compare_words::row_sentence;
using mov::app::compare_words::row_text;
using mov::app::compare_words::RowText;
using mov::app::compare_words::second_line;
using Severity = mov::app::Severity::Level;
using mov::view::Measure;
using mov::view::SeriesMeasure;
namespace app = mov::app;
namespace chart = mov::test::chart;
namespace core = mov::core;
namespace fetch = mov::fetch;
namespace view = mov::view;

/// The row of a member of NOAA CO-OPS whose standing is `standing`.
[[nodiscard]] RowText said(const MemberStanding& standing,
                           Measure measure = SeriesMeasure::observed,
                           view::Published published = view::Published::at_once,
                           bool cut_at_today = false) {
  return row_text({.standing = standing,
                   .range = std::nullopt,
                   .measure = {.measure = measure, .run = {}},
                   .station = QStringLiteral("Pensacola"),
                   .source = QStringLiteral("NOAA CO-OPS"),
                   .published = published,
                   .cut_at_today = cut_at_today,
                   .refreshing = std::nullopt,
                   .not_refreshed = std::nullopt,
                   .gone = std::nullopt},
                  QLocale::c(), QTimeZone::utc(), chart::t0);
}

}  // namespace

TEST_CASE("a row without a line says why, in a few words",
          "[app][compare_words]") {
  struct Case {
    MemberStanding standing;
    const char* state;
    Severity severity = Severity::Info;
  };
  const core::StationId<core::provider::Coops> gauge =
      std::get<view::CatalogRef<core::provider::Coops>>(
          mov::test::app::ref<mov::test::app::Coops>("8729840"))
          .id;
  const std::vector<Case> cases{
      {.standing = app::Waiting{}, .state = "Starting"},
      {.standing =
           app::Fetching{
               .progress = {.step = {},
                            .units = fetch::Units{.done = 1, .total = 3}}},
       .state = "1 of 3 requests"},
      {.standing = app::Displaying{}, .state = "Preparing"},
      {.standing = app::NoValues{}, .state = "No data in this range"},
      {.standing = view::SitsOut{view::NoObservations{}},
       .state = "Sits out: no observations"},
      {.standing = view::SitsOut{view::NoPredictions{}},
       .state = "Sits out: no predictions"},
      {.standing = view::SitsOut{view::ResidualUndefined{
           .why = core::ResidualErrc::datums_differ}},
       .state = "Sits out: observations and predictions can't be subtracted"},
      {.standing =
           app::Unlisted{
               .station = {.station = gauge,
                           .reason = view::UnlistedReason::not_in_catalog,
                           .wish = std::nullopt}},
       .state = "NOAA CO-OPS doesn't list this station."},
      {.standing = app::NotOffered{.problem = core::RangeOutOfBounds{}},
       .state = "That time range is too far out."},
      {.standing =
           app::Failed{
               .failure = {.error = fetch::HttpError{.status = 503,
                                                     .origin = fetch::Origin{}},
                           .unit = std::nullopt}},
       .state = "NOAA CO-OPS is having trouble right now.",
       .severity = Severity::Failure},
      {.standing = app::Stalled{},
       .state = "NOAA CO-OPS stopped sending data.",
       .severity = Severity::Warning},
      {.standing = app::Cancelled{}, .state = "Cancelled"}};
  for (const Case& c : cases) {
    CAPTURE(c.state);
    const RowText text = said(c.standing);
    CHECK(text.peak.isEmpty());
    CHECK(text.note.isEmpty());
    CHECK(text.state == c.state);
    CHECK(app::severity_of(c.standing) == c.severity);
    // The source once: some states name it.
    CHECK(second_line(text).count(QStringLiteral("NOAA CO-OPS")) == 1);
    CHECK(second_line(text).endsWith(text.state));
  }
}

TEST_CASE("a row notes what its line or its absence does not say",
          "[app][compare_words]") {
  const app::Drawn predicted{.series = chart::shown(chart::gauge_specs()[1])};
  REQUIRE(predicted.series->role() == view::SeriesRole::predicted);
  // Asked for, a prediction needs no remark.
  CHECK(said(predicted).note == "Predicted only");
  CHECK(said(predicted, SeriesMeasure::predicted).note.isEmpty());

  const app::Drawn observed{.series = chart::shown(chart::gauge_specs()[0])};
  CHECK(said(observed).note.isEmpty());
  const auto cut = [](const MemberStanding& standing) {
    return said(standing, SeriesMeasure::observed, view::Published::at_once,
                true)
        .note;
  };
  CHECK(cut(observed) == "No data after today");
  CHECK(cut(app::NoValues{}) == "No data after today");
  CHECK(cut(app::Waiting{}).isEmpty());

  CHECK(said(app::NoValues{}, SeriesMeasure::observed,
             view::Published::once_verified)
            .note.startsWith("NOAA publishes hourly water levels only once"));
}

TEST_CASE("a row notes what was asked for in vain", "[app][compare_words]") {
  app::compare_words::RowSubject subject{
      .standing = app::Drawn{.series = chart::shown(chart::gauge_specs()[1])},
      .range = std::nullopt,
      .measure = {.measure = SeriesMeasure::observed, .run = {}},
      .station = QStringLiteral("Pensacola"),
      .source = QStringLiteral("NOAA CO-OPS"),
      .published = view::Published::at_once,
      .cut_at_today = false,
      .refreshing = std::nullopt,
      .not_refreshed = app::Unanswered{app::Cancelled{}},
      .gone = std::nullopt};
  const auto note = [&subject] {
    return row_text(subject, QLocale::c(), QTimeZone::utc(), chart::t0).note;
  };
  const QString cancelled = said(app::Cancelled{}).state;
  REQUIRE_FALSE(cancelled.isEmpty());
  CHECK(note() == "Not refreshed: " + cancelled + " · Predicted only");
  subject.not_refreshed = app::Failed{
      .failure = {.error = fetch::TaskFailed{}, .unit = std::nullopt}};
  const QString failed =
      said(*std::get_if<app::Failed>(&*subject.not_refreshed)).state;
  CHECK(note() == "Not refreshed: " + failed + " · Predicted only");
  subject.not_refreshed.reset();
  subject.gone = core::coops::Datum::navd88;
  CHECK(note() == "No longer offers NAVD88 · Predicted only");
}

TEST_CASE("a row whose newer data are on their way says how far they are",
          "[app][compare_words]") {
  app::compare_words::RowSubject subject{
      .standing = app::Drawn{.series = chart::shown(chart::gauge_specs()[0])},
      .range = std::nullopt,
      .measure = {.measure = SeriesMeasure::observed, .run = {}},
      .station = QStringLiteral("Pensacola"),
      .source = QStringLiteral("NOAA CO-OPS"),
      .published = view::Published::at_once,
      .cut_at_today = false,
      .refreshing = std::nullopt,
      .not_refreshed = std::nullopt,
      .gone = std::nullopt};
  const auto text = [&subject] {
    return row_text(subject, QLocale::c(), QTimeZone::utc(), chart::t0);
  };
  const RowText before = text();
  subject.refreshing = app::OnItsWay{app::Waiting{}};
  CHECK(text().parts == QStringList{QStringLiteral("Starting")});
  // The value and its time are the line's, which stays.
  CHECK(text().peak == before.peak);
  CHECK(text().peak_time == before.peak_time);
  CHECK(text().state == before.state);
}

TEST_CASE("the oldest saved data name the comparison's age",
          "[app][compare_words]") {
  CHECK(app::compare_words::saved(chart::t0, QLocale::c(), QTimeZone::utc(),
                                  chart::t0)
            .startsWith("Saved Dec 19"));
}

TEST_CASE("a row whose values are of another time says which",
          "[app][compare_words]") {
  using namespace std::chrono;
  const core::Time begin{sys_days{2008y / 9 / 10} + 6h};
  const core::Time end{sys_days{2008y / 9 / 15} + 0h};
  const RowText text =
      said(app::Elsewhere{.values = core::TimeRange::make(begin, end).value()});
  CHECK(text.state == "No values in this range");
  CHECK(text.note == "Its values: Sep 10 – 14, 2008");
}

TEST_CASE("the peak is of the set's range", "[app][compare_words]") {
  const auto series = chart::shown(chart::gauge_specs()[0]);
  const auto times = series->plot().times();
  core::Time now = chart::t0;
  const auto said_in = [&](core::Time from, core::Time to) {
    return row_text({.standing = app::Drawn{.series = series},
                     .range = core::TimeRange::make(from, to).value(),
                     .measure = {.measure = SeriesMeasure::observed, .run = {}},
                     .station = QStringLiteral("Pensacola"),
                     .source = QStringLiteral("NOAA CO-OPS"),
                     .published = view::Published::at_once,
                     .cut_at_today = false,
                     .refreshing = std::nullopt,
                     .not_refreshed = std::nullopt,
                     .gone = std::nullopt},
                    QLocale::c(), QTimeZone::utc(), now);
  };
  const auto one = said_in(times[3], times[4]);
  CHECK(one.peak == "0.062 m");
  CHECK(one.peak_time == "Dec 19, 06:18");
  now += std::chrono::days{30};
  CHECK(said_in(times[3], times[4]).peak_time == "Dec 19, 2026, 06:18");
}

TEST_CASE("a compared direction has no peak", "[app][compare_words]") {
  const RowText text = said(app::Drawn{
      .series = chart::shown({.role = view::SeriesRole::other,
                              .quantity = core::Quantity::wind_direction,
                              .unit = core::degree()})});
  CHECK(text.peak.isEmpty());
  CHECK(text.peak_time.isEmpty());
  CHECK(mov::app::compare_words::peak_line(text).isEmpty());
  CHECK_FALSE(row_sentence(QStringLiteral("B"), QStringLiteral("42001"), text,
                           true, false)
                  .contains(QStringLiteral("peak")));
}

TEST_CASE("the comparison's heading names its quantities and its measure",
          "[app][compare_words]") {
  using mov::test::chart::content_from;
  namespace compare_words = app::compare_words;
  const auto heading = [](const mov::app::ChartContent& content,
                          view::Measure measure) {
    return compare_words::heading(content,
                                  content.panes(mov::app::PaneLayout::overlay),
                                  {.measure = measure, .run = {}});
  };
  const auto one = content_from({{.quantity = core::Quantity::water_level},
                                 {.quantity = core::Quantity::water_level}});
  CHECK(heading(one, view::SeriesMeasure::observed) ==
        QStringLiteral("Water level · Observed"));
  CHECK(heading(one, view::SeriesMeasure::predicted) ==
        QStringLiteral("Water level · Predicted"));
  // Each quantity once, whatever panes it has.
  const auto two = content_from({{.quantity = core::Quantity::water_level},
                                 {.quantity = core::Quantity::wave_height}});
  CHECK(heading(two, view::SeriesMeasure::observed) ==
        QStringLiteral("Water level, Significant wave height · Observed"));
  const auto residuals =
      content_from({{.quantity = core::Quantity::difference}});
  CHECK(heading(residuals, view::SeriesMeasure::residual) ==
        QStringLiteral("Water level · Observed minus predicted"));
  CHECK(heading({}, view::SeriesMeasure::observed) ==
        QStringLiteral("Observed"));
}

TEST_CASE("all stations taken out and put back are counted",
          "[app][compare_words]") {
  namespace words = app::compare_words;
  CHECK(words::all_taken_out(5) == "5 stations removed from compare");
  CHECK(words::all_back(5) == "5 stations back in compare");
  CHECK(words::undo_name(5) == "Undo, bring back 5 stations");
  // A layer can go meanwhile, and leave one.
  CHECK(words::all_taken_out(1) == "1 station removed from compare");
  CHECK(words::all_back(1) == "1 station back in compare");
  CHECK(words::undo_name(1) == "Undo, bring back 1 station");
}

TEST_CASE("a row in a sentence", "[app][compare_words]") {
  const RowText drawn{
      .parts = {QStringLiteral("NOAA CO-OPS"), QStringLiteral("MLLW"),
                QStringLiteral("6-min")},
      .peak = QStringLiteral("1.06 m"),
      .peak_time = QStringLiteral("Sep 11, 19:00"),
      .peak_word = QStringLiteral("peak"),
      .state = {},
      .note = QStringLiteral("No data after today")};
  CHECK(row_sentence(QStringLiteral("B"), QStringLiteral("Shell Beach LA"),
                     drawn, true, false) ==
        "B, Shell Beach LA, NOAA CO-OPS, MLLW, 6-min, peak 1.06 m at Sep 11, "
        "19:00, No data after today, shown");
  const RowText loading{
      .parts = {QStringLiteral("NDBC"), QStringLiteral("Starting")},
      .peak = {},
      .peak_time = {},
      .peak_word = {},
      .state = QStringLiteral("Starting"),
      .note = {}};
  CHECK(row_sentence(QStringLiteral("C"), QStringLiteral("42001"), loading,
                     false,
                     true) == "C, 42001, NDBC, Starting, hidden, highlighted");
}

// ---- The runs' measures ----

namespace {

/// The row of a member at the run "Fine mesh" under `measure`.
[[nodiscard]] RowText of_run(const MemberStanding& standing, Measure measure,
                             const view::ComparedWith& with = core::QuantityId{
                                 core::Quantity::water_level}) {
  return row_text(
      {.standing = standing,
       .range = std::nullopt,
       .measure = {.measure = measure, .run = QStringLiteral("Fine mesh")},
       .station = QStringLiteral("Pensacola"),
       .source = QStringLiteral("NOAA CO-OPS"),
       .published = view::Published::at_once,
       .cut_at_today = false,
       .refreshing = std::nullopt,
       .not_refreshed = std::nullopt,
       .gone = std::nullopt,
       .compared_with = &with},
      QLocale::c(), QTimeZone::utc(), chart::t0);
}

constexpr view::LayerId fine{3};

}  // namespace

TEST_CASE("a row under a run's measure says whose the line is",
          "[app][compare_words][runs]") {
  const auto drawn = [](view::SeriesRole role) {
    return app::Drawn{.series = chart::shown({.role = role})};
  };
  const RowText model =
      of_run(drawn(view::SeriesRole::model), view::ModelMeasure{fine});
  CHECK(model.parts.front() == QStringLiteral("Fine mesh"));
  CHECK(model.peak_word == QStringLiteral("peak"));
  const RowText minus =
      of_run(drawn(view::SeriesRole::model_minus_observed),
             view::ModelMinusObserved{fine}, view::PredictedTide{});
  CHECK(minus.parts.front() == QStringLiteral("Fine mesh \u2212 NOAA CO-OPS"));
  CHECK(minus.peak_word == QStringLiteral("largest"));
  CHECK(minus.note == QStringLiteral("Less the predicted tide"));

  CHECK(of_run(view::SitsOut{view::NoStationOfRun{}}, view::ModelMeasure{fine})
            .state == QStringLiteral("Sits out: no station of Fine mesh here"));
  CHECK(of_run(view::SitsOut{view::OnlyDirection{}}, view::ModelMeasure{fine})
            .state ==
        QStringLiteral("Sits out: a direction is not compared with a run"));
}

TEST_CASE("a row says which of the two series cannot be subtracted, and why",
          "[app][compare_words][runs]") {
  const auto out = [](const view::ComparedWith& against) {
    return of_run(view::SitsOut{view::NotSubtracted{
                      .why = core::ComparisonErrc::datums_differ,
                      .against = against,
                      .gauge_datum = core::VerticalDatum::mllw,
                      .run_datum = core::VerticalDatum::navd88}},
                  view::ModelMinusObserved{fine}, against);
  };
  const RowText observed = out(core::QuantityId{core::Quantity::water_level});
  CHECK(observed.state ==
        QStringLiteral("Sits out: the observations can't be subtracted"));
  CHECK(observed.note ==
        QStringLiteral("The gauge is on MLLW, Fine mesh on NAVD88."));
  const RowText tide = out(view::PredictedTide{});
  CHECK(tide.state ==
        QStringLiteral("Sits out: the predictions can't be subtracted"));
  CHECK(tide.note == observed.note);
}

TEST_CASE("a peak is told against the highlighted station's",
          "[app][compare_words][against]") {
  using namespace std::chrono_literals;
  const auto words = [](const view::PeakComparison& peak,
                        const view::ShownSeries& series) {
    return app::compare_words::against_highlighted(
               QLocale::c(), {.peak = peak, .letter = QStringLiteral("C")},
               series)
        .toStdString();
  };
  const auto level = chart::shown({});
  const auto said_of = [&](std::optional<double> higher,
                           std::chrono::milliseconds later,
                           std::chrono::milliseconds step) {
    return words(
        view::PeakAgainst{.higher = higher, .later = later, .step = step},
        *level);
  };
  CHECK(said_of(0.21, 36min, 6min) == "0.21 m higher than C, 36 min later");
  CHECK(said_of(-0.21, -2h, 1h) == "0.21 m lower than C, 2 h earlier");
  // No finer than the series can tell.
  CHECK(said_of(0.21, 38min, 6min) == "0.21 m higher than C, 36 min later");
  CHECK(said_of(0.001, 5min, 6min) == "as high as C, within 6 min");
  CHECK(said_of(std::nullopt, 2h, 1h) == "2 h later than C");
  CHECK(said_of(std::nullopt, -2h, 1h) == "2 h earlier than C");
  CHECK(said_of(std::nullopt, 0ms, 1h) == "within 1 h of C");

  const auto pressure = chart::shown({.quantity = core::Quantity::air_pressure,
                                      .sample =
                                          [](std::size_t i) {
                                            return core::finite_or_missing(
                                                980.0 + static_cast<double>(i));
                                          },
                                      .unit = core::PressureUnit::hectopascal});
  CHECK(words(view::PeakAgainst{.higher = -2.0, .later = 2h, .step = 1h},
              *pressure) == "2 hPa lower than C, 2 h later");
  CHECK(words(view::PeakAgainst{.higher = 0.0, .later = 0ms, .step = 1h},
              *pressure) == "as low as C, within 1 h");

  const auto missed = [&](view::PeakMissed by) { return words(by, *level); };
  CHECK(missed(view::PeakMissed::by_other) == "C has no values at this peak");
  CHECK(missed(view::PeakMissed::by_one) == "no values at the peak of C");
  CHECK(missed(view::PeakMissed::by_both) ==
        "neither this nor C has values at the other's peak");
  CHECK(missed(view::PeakMissed::beside_gap) ==
        "a gap may hide the peak, here or at C");
}

TEST_CASE("the row of an air pressure tells its lowest value",
          "[app][compare_words]") {
  const RowText text = said(app::Drawn{
      .series = chart::shown({.quantity = core::Quantity::air_pressure,
                              .sample =
                                  [](std::size_t i) {
                                    return core::finite_or_missing(
                                        i == 10 ? 980.0 : 1010.0);
                                  },
                              .unit = core::PressureUnit::hectopascal})});
  CHECK(text.peak == QStringLiteral("980 hPa"));
  CHECK(text.peak_word == QStringLiteral("lowest"));
  CHECK(app::compare_words::peak_line(text).startsWith(
      QStringLiteral("lowest ")));
}
