// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the dialogs of a project layer's menu edit (mov/app/shift_form.hpp,
// mov/app/units_form.hpp; docs/phase6-design.md §2.1).

#include <QLocale>
#include <QString>
#include <QStringList>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <variant>

#include "mov/app/display_setting.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/shift_form.hpp"
#include "mov/app/units_form.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/units.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
#include "mov/view/series_settings.hpp"
#include "mov/view/settings.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
using Catch::Approx;
namespace core = mov::core;
namespace view = mov::view;

/// The columns of run_table().
constexpr int level = 0;
constexpr int wind = 1;
constexpr int nameless = 2;

/// A layer "Coarse mesh" of run_table() and the two forms.
struct Rig {
  Rig() { static_cast<void>(add(QStringLiteral("Coarse mesh"))); }

  mov::view::LayerId add(QString name) {
    return mov::test::app::add_table(projects, mov::test::app::run_table(),
                                     std::move(name));
  }
  [[nodiscard]] const view::SeriesSettings& settings() const {
    return stations_of(projects.layers()[0])->set.series;
  }
  [[nodiscard]] const view::ColumnSettings& column(int k) const {
    return settings().column(core::ColumnIndex{static_cast<std::size_t>(k)});
  }
  /// The raise of the water level, in metres.
  [[nodiscard]] double raise() const {
    const view::ColumnShift set = mov::test::must(column(level).shift);
    REQUIRE(std::holds_alternative<view::Raise>(set));
    return std::get<view::Raise>(set).by.as(core::LengthUnit::meter);
  }

  mov::test::ManualTime time{core::Time{}};
  mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore store{view::UserSettings{}};
  mov::app::DisplaySetting display{store, zones, time};
  mov::app::ProjectLayerListModel projects;
  mov::app::ShiftForm shift{projects, display};
  mov::app::UnitsForm units{projects};
};

}  // namespace

// ---- Shift ----

TEST_CASE("the shift form opens on what the layer has", "[app][layer_forms]") {
  Rig rig;
  CHECK_FALSE(rig.shift.active());
  CHECK(rig.shift.example().isEmpty());
  CHECK_FALSE(rig.shift.apply());
  rig.shift.open(3);  // no row
  CHECK_FALSE(rig.shift.active());
  rig.shift.open(0);
  CHECK(rig.shift.active());
  CHECK(rig.shift.layerName() == QStringLiteral("Coarse mesh"));
  CHECK(rig.shift.columnNames().size() == 3);
  CHECK(rig.shift.columnNames().at(level) == QStringLiteral("Water level"));
  CHECK(rig.shift.columnLine() ==
        QStringLiteral("Water level, m above NAVD88"));
  CHECK(rig.shift.isHeight());
  CHECK(rig.shift.amount().isEmpty());
  CHECK(rig.shift.amountUnit() == QStringLiteral("m"));
  CHECK(rig.shift.hours().isEmpty());
  CHECK(rig.shift.datumNow() == QStringLiteral("NAVD88"));
  CHECK_FALSE(rig.shift.onAnotherDatum());
  CHECK_FALSE(rig.shift.shifted());
  CHECK(rig.shift.problem().isEmpty());
}

TEST_CASE("a raise is entered, told and applied", "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(0);
  rig.shift.setAmount(QStringLiteral("+0.12"));
  CHECK(rig.shift.example() ==
        QStringLiteral("At Pensacola, the layer's highest value goes from "
                       "1.82 m to 1.94 m."));
  rig.shift.setHours(QStringLiteral("1.5"));
  CHECK(rig.shift.example().endsWith(
      QStringLiteral(" Every value is 1 h 30 min later.")));
  // Nothing is applied yet.
  CHECK_FALSE(rig.column(level).shift.has_value());
  REQUIRE(rig.shift.apply());
  CHECK(rig.raise() == Approx(0.12));
  CHECK(rig.settings().later() == 90min);
  CHECK(rig.shift.shifted());

  SECTION("and shown again") {
    rig.shift.open(0);
    CHECK(rig.shift.amount() == QStringLiteral("+0.12"));
    CHECK(rig.shift.hours() == QStringLiteral("+1.5"));
  }
  SECTION("and removed") {
    rig.shift.removeShift();
    CHECK_FALSE(rig.column(level).shift.has_value());
    CHECK(rig.settings().later() == 0ms);
    CHECK_FALSE(rig.shift.shifted());
  }
  SECTION("and entered away") {
    rig.shift.open(0);
    rig.shift.setAmount(QString{});
    rig.shift.setHours(QStringLiteral("0"));
    REQUIRE(rig.shift.apply());
    CHECK_FALSE(rig.shift.shifted());
  }
}

TEST_CASE("a model's highest value is the run's", "[app][layer_forms]") {
  Rig rig;
  rig.projects.setModel(0, true);
  rig.shift.open(0);
  rig.shift.setAmount(QStringLiteral("0.12"));
  CHECK(rig.shift.example() ==
        QStringLiteral("At Pensacola, the run's highest value goes from "
                       "1.82 m to 1.94 m."));
}

TEST_CASE("heights are entered in the display units", "[app][layer_forms]") {
  Rig rig;
  rig.display.chooseUnits(1);  // English
  rig.shift.open(0);
  CHECK(rig.shift.amountUnit() == QStringLiteral("ft"));
  rig.shift.setAmount(QStringLiteral("0.4"));
  CHECK(rig.shift.example().contains(
      QStringLiteral("goes from 5.971 ft to 6.371 ft")));
  REQUIRE(rig.shift.apply());
  CHECK(rig.raise() == Approx(0.4 * 0.3048));

  // Opened in metres and applied without an edit, not a digit is lost.
  rig.display.chooseUnits(0);
  const double before = rig.raise();
  rig.shift.open(0);
  CHECK(rig.shift.amount() == QStringLiteral("+0.122"));
  REQUIRE(rig.shift.apply());
  CHECK(rig.raise() == before);
}

TEST_CASE("heights are put on another datum", "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(0);
  CHECK_FALSE(rig.shift.datumNames().contains(QStringLiteral("NAVD88")));
  CHECK_FALSE(rig.shift.datumNames().contains(QStringLiteral("STND")));
  rig.shift.setAmount(QStringLiteral("0.2"));
  rig.shift.setOnAnotherDatum(true);
  CHECK(rig.shift.datumIndex() == -1);
  CHECK_FALSE(rig.shift.problem().isEmpty());
  CHECK_FALSE(rig.shift.apply());
  const auto mllw =
      static_cast<int>(rig.shift.datumNames().indexOf(QStringLiteral("MLLW")));
  rig.shift.setDatumIndex(99);
  rig.shift.setDatumIndex(mllw);
  CHECK(rig.shift.datumIndex() == mllw);
  CHECK(rig.shift.example() ==
        QStringLiteral("At Pensacola, the layer's highest value goes from "
                       "1.82 m above NAVD88 to 2.02 m above MLLW."));
  REQUIRE(rig.shift.apply());
  const view::ColumnShift shift = mov::test::must(rig.column(level).shift);
  CHECK(std::get<view::Rebase>(shift).onto == core::VerticalDatum::mllw);
  // Opened again, it is still NAVD88 that the heights leave.
  rig.shift.open(0);
  CHECK(rig.shift.onAnotherDatum());
  CHECK(rig.shift.datumIndex() == mllw);
  CHECK(rig.shift.datumNow() == QStringLiteral("NAVD88"));
}

TEST_CASE("another series has its own amount, in its own unit",
          "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(0);
  rig.shift.setAmount(QStringLiteral("0.5"));
  rig.shift.setColumn(wind);
  rig.shift.setColumn(7);  // no such series
  CHECK(rig.shift.column() == wind);
  CHECK_FALSE(rig.shift.isHeight());
  CHECK(rig.shift.amount().isEmpty());
  CHECK(rig.shift.amountUnit() == QStringLiteral("m/s"));
  CHECK(rig.shift.datumNow().isEmpty());
  rig.shift.setAmount(QStringLiteral("-2"));
  CHECK(rig.shift.example().contains(
      QStringLiteral("from 31.5 m/s to 29.5 m/s")));
  REQUIRE(rig.shift.apply());
  CHECK(rig.raise() == Approx(0.5));
  CHECK(rig.column(wind).shift ==
        std::optional<view::ColumnShift>{view::PlainOffset{-2.0}});
}

TEST_CASE("what is no number is said, not guessed", "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(0);
  SECTION("an amount") {
    for (const auto* const text : {"a lot", "1,2,3", "nan", "inf", "1 m"}) {
      CAPTURE(text);
      rig.shift.setAmount(QString::fromLatin1(text));
      CHECK_FALSE(rig.shift.problem().isEmpty());
      CHECK(rig.shift.example().isEmpty());
      CHECK_FALSE(rig.shift.apply());
    }
  }
  SECTION("of another series, by its name") {
    rig.shift.setAmount(QStringLiteral("x"));
    rig.shift.setColumn(wind);
    CHECK(rig.shift.problem().startsWith(QStringLiteral("Water level: ")));
  }
  SECTION("hours") {
    rig.shift.setHours(QStringLiteral("soon"));
    CHECK_FALSE(rig.shift.apply());
    rig.shift.setHours(QStringLiteral("1e300"));
    CHECK_FALSE(rig.shift.apply());
    CHECK_FALSE(rig.shift.problem().isEmpty());
  }
  SECTION("the minus sign of a text is one") {
    rig.shift.setAmount(QString{QChar{0x2212}} + QStringLiteral("0.5"));
    REQUIRE(rig.shift.apply());
    CHECK(rig.raise() == Approx(-0.5));
  }
}

TEST_CASE("a layer that goes takes the forms with it", "[app][layer_forms]") {
  Rig rig;
  static_cast<void>(rig.add(QStringLiteral("other")));
  rig.shift.open(1);
  rig.units.open(1);
  rig.projects.remove(0);  // another one: its row is 0 now
  CHECK(rig.shift.layerName() == QStringLiteral("other"));
  CHECK(rig.units.layerName() == QStringLiteral("other"));
  rig.projects.remove(0);
  CHECK_FALSE(rig.shift.active());
  CHECK_FALSE(rig.units.active());
  CHECK_FALSE(rig.shift.apply());
  CHECK_FALSE(rig.units.apply());
}

// ---- Units and datum ----

TEST_CASE("what the file says cannot be stated", "[app][layer_forms]") {
  Rig rig;
  rig.units.open(0);
  CHECK_FALSE(rig.units.complete());  // the nameless series
  CHECK(rig.units.quantity().known);
  CHECK(rig.units.quantity().text == QStringLiteral("Water level"));
  CHECK(rig.units.unit().text == QStringLiteral("m"));
  CHECK(rig.units.datum().text == QStringLiteral("NAVD88"));
  rig.units.chooseUnit(1);
  rig.units.chooseDatum(1);
  rig.units.chooseQuantity(1);
  REQUIRE(rig.units.apply());
  CHECK(rig.column(level).stated == view::ColumnStatement{});
  rig.units.setColumn(wind);
  CHECK_FALSE(rig.units.datum().applies);
}

TEST_CASE("a series without a name is given one", "[app][layer_forms]") {
  Rig rig;
  rig.units.open(0);
  rig.units.setColumn(nameless);
  CHECK_FALSE(rig.units.quantity().known);
  CHECK(rig.units.quantity().index == 0);
  CHECK(rig.units.quantity().text == QStringLiteral("Not stated"));
  const auto choose = [](const mov::app::StatedField& field, const char* name) {
    const auto row = field.choices.indexOf(QString::fromLatin1(name));
    REQUIRE(row > 0);
    return static_cast<int>(row);
  };
  rig.units.chooseQuantity(
      choose(rig.units.quantity(), "Predicted water level"));
  rig.units.chooseUnit(choose(rig.units.unit(), "ft"));
  CHECK(rig.units.problem().isEmpty());

  SECTION("and its unit and datum") {
    rig.units.chooseDatum(choose(rig.units.datum(), "MSL"));
    REQUIRE(rig.units.apply());
    const view::ColumnStatement& stated = rig.column(nameless).stated;
    CHECK(stated.quantity == core::Quantity::water_level_prediction);
    CHECK(stated.datum == core::VerticalDatum::msl);
    CHECK(stated.unit == std::optional<core::Unit>{core::LengthUnit::foot});
    rig.units.open(0);
    rig.units.setColumn(nameless);
    CHECK(rig.units.unit().text == QStringLiteral("ft"));
  }
  SECTION("another name lets go of a unit that is not its own") {
    rig.units.chooseQuantity(choose(rig.units.quantity(), "Air pressure"));
    CHECK(rig.units.unit().index == 0);
    CHECK_FALSE(rig.units.datum().applies);
  }
  SECTION("not the name of another series in the file") {
    rig.units.chooseQuantity(choose(rig.units.quantity(), "Water level"));
    CHECK_FALSE(rig.units.problem().isEmpty());
    CHECK_FALSE(rig.units.apply());
    rig.units.setColumn(level);
    CHECK(rig.units.problem().contains(QStringLiteral(": ")));
  }
}

TEST_CASE("a statement that a shift stands on stays until the shift goes",
          "[app][layer_forms]") {
  Rig rig;
  rig.units.open(0);
  rig.units.setColumn(nameless);
  const auto length =
      static_cast<int>(rig.units.unit().choices.indexOf(QStringLiteral("m")));
  rig.units.chooseUnit(length);
  REQUIRE(rig.units.apply());
  rig.shift.open(0);
  rig.shift.setColumn(nameless);
  rig.shift.setAmount(QStringLiteral("1"));
  REQUIRE(rig.shift.apply());
  const bool height = rig.shift.isHeight();
  CAPTURE(height);
  rig.units.open(0);
  rig.units.setColumn(nameless);
  rig.units.chooseUnit(0);
  if (height) {
    CHECK(rig.units.problem().contains(QStringLiteral("Remove the shift")));
    CHECK_FALSE(rig.units.apply());
  } else {
    CHECK(rig.units.problem().isEmpty());
  }
}
