// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The Range field of Compare mode (mov/app/compare_range_field.hpp;
// docs/chart-design.md §7.3): the set's one range, the days at least one
// member can have data on, and an empty set, which has none to edit.
// The field's words and arithmetic are test_query.cpp's.

#include <QObject>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <variant>

#include "catalog_test_support.hpp"
#include "compare_data_rig.hpp"
#include "details_rig.hpp"
#include "mov/app/compare_data.hpp"
#include "mov/app/compare_range_field.hpp"
#include "mov/app/range_field.hpp"
#include "mov/core/provider/query.hpp"
#include "mov/core/time.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/view/range_preset.hpp"
#include "mov/view/station_ref.hpp"
#include "project_layer_fixtures.hpp"
#include "saved_answer_support.hpp"

namespace {

using mov::app::CompareData;
using mov::app::CompareRangeField;
using mov::app::RangeField;
using mov::app::SettlingRange;
using mov::test::app::Ndbc;
using mov::test::app::pensacola;
using mov::test::app::ref;
using mov::test::app::river;
using mov::test::app::test_now;
using mov::test::providers::answer;
namespace core = mov::core;
namespace view = mov::view;
using namespace std::chrono_literals;

const auto buoy = [](int n) { return ref<Ndbc>(std::to_string(42000 + n)); };

[[nodiscard]] qint64 ms(core::Time t) {
  return static_cast<qint64>(t.time_since_epoch().count());
}

struct Rig : mov::test::app::CompareDataRig {
  Rig() : CompareDataRig{answer} {
    QObject::connect(&field, &RangeField::rangeChanged, &context,
                     [this] { ++told; });
    QObject::connect(&field, &RangeField::rangeNotesChanged, &context,
                     [this] { ++notes; });
  }

  int told = 0;
  int notes = 0;
  CompareRangeField field{set, *compare, query, time, display};
};

}  // namespace

TEST_CASE("an empty set shows the Query's range, and has none to edit",
          "[app][compare_range]") {
  Rig rig;
  CHECK(rig.field.rangeNote() == "Add a station to compare first");
  CHECK(rig.field.rangeText() == rig.query.rangeText());
  rig.query.chooseRange(0);
  CHECK(rig.told == 1);
  CHECK(rig.field.rangeText() == rig.query.rangeText());

  const auto id = rig.landed(river());
  CHECK(rig.field.rangeNote().isEmpty());
  // The set's own from now on.
  rig.query.chooseRange(2);
  CHECK(rig.field.rangeIndex() == 0);

  rig.told = 0;
  rig.set.remove(id);
  CHECK(rig.told == 1);
  CHECK(rig.field.rangeIndex() == 2);
  CHECK_FALSE(rig.field.rangeNote().isEmpty());
}

TEST_CASE("a preset and a custom range are the whole set's",
          "[app][compare_range]") {
  Rig rig;
  const auto a = rig.landed(river());
  const auto b = rig.landed(buoy(1));
  const std::size_t sent = rig.sent();

  // The one there is no edit.
  rig.field.chooseRange(rig.field.rangeIndex());
  CHECK_FALSE(std::holds_alternative<SettlingRange>(rig.range()));

  rig.field.chooseRange(0);
  CHECK(rig.field.rangeIndex() == 0);
  CHECK(std::holds_alternative<SettlingRange>(rig.range()));
  CHECK(rig.sent() == sent);

  const core::Time begin = test_now() - 50h;
  const core::Time end = test_now() - 26h;
  CHECK(rig.field.setCustomRange(ms(begin), ms(end)) ==
        RangeField::RangeOutcome::Accepted);
  CHECK(rig.field.rangeStartMs() == QVariant{ms(begin)});
  CHECK(rig.field.rangeEndMs() == QVariant{ms(end)});
  rig.time.advance(CompareData::range_settle);
  CHECK(rig.on_its_way(a));
  CHECK(rig.on_its_way(b));
  // The Query's is the selected station's, and stays.
  CHECK(rig.query.rangeIndex() ==
        static_cast<int>(view::range_row(rig.query.request().range)));
  CHECK(rig.query.rangeText() != rig.field.rangeText());
  REQUIRE(rig.land());
}

TEST_CASE("the same custom range asks again for who has no data",
          "[app][compare_range]") {
  Rig rig;
  const auto id = rig.landed(river());
  const qint64 begin = ms(test_now() - 50h);
  const qint64 end = ms(test_now() - 26h);
  REQUIRE(rig.field.setCustomRange(begin, end) ==
          RangeField::RangeOutcome::Accepted);
  rig.time.advance(CompareData::range_settle);
  rig.compare->cancel(id);
  const auto late = rig.add(pensacola());
  rig.turn();
  REQUIRE(rig.land());
  REQUIRE(rig.field.setCustomRange(begin, end) ==
          RangeField::RangeOutcome::Accepted);
  CHECK(std::holds_alternative<SettlingRange>(rig.range()));
  rig.time.advance(CompareData::range_settle);
  CHECK_FALSE(rig.on_its_way(late));
}

TEST_CASE("over a session's instants the field shows those",
          "[app][compare_range][saved_answers]") {
  const auto level =
      mov::test::app::answered(mov::test::app::saved_pensacola());
  const core::QueryRange asked = level->parts().range.range();
  const core::TimeRange at = level->parts().range.at();
  Rig rig;
  const QString preset = rig.query.rangeText();
  rig.time.advance(3h);
  rig.saved.replace({level});
  rig.add(pensacola());
  rig.turn();
  REQUIRE(rig.land());
  const auto shows_saved = [&] {
    CHECK(rig.field.rangeIndex() == static_cast<int>(view::range_row(asked)));
    CHECK(rig.field.rangeStartMs() == QVariant{ms(at.begin())});
    CHECK(rig.field.rangeEndMs() == QVariant{ms(at.end())});
    CHECK(rig.field.rangeText() == "Sep 28 – Oct 1");
    CHECK(rig.field.rangeDescription().contains("Oct 1, 2026"));
    CHECK(rig.field.presetSpans().at(rig.field.rangeIndex()).contains("Oct 1"));
  };
  shows_saved();
  // Of the other presets now is the end still.
  CHECK(rig.field.presetSpans().front().endsWith("now"));
  // Asked for again it settles at the same.
  rig.field.chooseRange(0);
  rig.time.advance(CompareData::range_settle);
  CHECK(rig.field.rangeText() != "Sep 28 – Oct 1");
  rig.field.chooseRange(static_cast<int>(view::range_row(asked)));
  shows_saved();
  rig.time.advance(CompareData::range_settle);
  shows_saved();
  REQUIRE(rig.land());
  // Refreshed it is of now.
  rig.told = 0;
  rig.compare->refresh();
  rig.turn();
  CHECK(rig.told == 0);  // the line is of the saved days still
  REQUIRE(rig.land());
  CHECK(rig.told > 0);
  CHECK(rig.field.rangeText() == preset);
  const auto now = core::range_at(asked, rig.time.now());
  REQUIRE(now.has_value());
  CHECK(rig.field.rangeEndMs() == QVariant{ms(now->end())});
}

TEST_CASE("a day is offered when one member can have data on it",
          "[app][compare_range]") {
  Rig rig;
  rig.add(buoy(1));
  CHECK(rig.field.earliestDay() == QVariant{0});  // 1970-01-01
  CHECK(rig.field.historyNote() == "NDBC data begin in 1970");
  CHECK(rig.field.latestDay() == rig.field.today());
  CHECK(rig.field.futureNote() == "After today");

  // Its predictions reach past today, and its history has no first day.
  rig.notes = 0;
  const auto gauge = rig.add(pensacola());
  CHECK(rig.notes == 1);
  CHECK_FALSE(rig.field.earliestDay().isValid());
  CHECK(rig.field.historyNote().isEmpty());
  CHECK(rig.field.latestDay() > rig.field.today());
  CHECK(rig.field.boundProblem(ms(test_now() + 72h)).isEmpty());

  rig.set.remove(gauge);
  CHECK(rig.field.latestDay() == rig.field.today());
  CHECK(rig.field.boundProblem(ms(test_now() + 72h)) == "After today");
}

TEST_CASE("a file's stations have no range to ask for",
          "[app][compare_range]") {
  Rig rig;
  const view::ProjectStationRef station{
      .layer = mov::test::app::add_project(
          rig.projects, "io/imeds/msl_small.imeds", QStringLiteral("run")),
      .station = 0};
  rig.told = 0;
  rig.add(station);
  CHECK(rig.told == 1);
  CHECK(rig.field.rangeNote() == "The data come from a file");
  // It has the time of its data, whatever range the set would have.
  const core::Time storm{
      std::chrono::sys_days{std::chrono::year{2008} / 9 / 10}};
  rig.field.set_charted(core::TimeRange::make(storm, storm + 30h).value());
  CHECK(rig.told == 2);
  CHECK(rig.field.rangeText() == "Sep 10 – 11, 2008");
  // Beside a gauge the range is what the chart shows, on any day the file can
  // have data on.
  rig.add(buoy(1));
  CHECK(rig.told == 3);
  CHECK(rig.field.rangeText() == rig.query.rangeText());
  CHECK(rig.field.rangeNote().isEmpty());
  CHECK_FALSE(rig.field.earliestDay().isValid());
  CHECK(rig.field.boundProblem(ms(test_now() + 72h)).isEmpty());
  rig.set.toggle(buoy(1));
  CHECK(rig.field.rangeText() == "Sep 10 – 11, 2008");
  CHECK_FALSE(rig.field.rangeNote().isEmpty());
}
