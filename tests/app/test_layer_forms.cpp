// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What the dialogs of a project layer's menu edit (mov/app/shift_form.hpp,
// mov/app/units_form.hpp; docs/phase6-design.md §2.1).

#include <QLatin1String>
#include <QLocale>
#include <QObject>
#include <QString>
#include <QStringList>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <variant>

#include "mov/app/display_setting.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/shift_form.hpp"
#include "mov/app/units_form.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/units.hpp"
#include "mov/test/fake_zones.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/must.hpp"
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

/// The rows of ShiftForm::laterUnitNames.
constexpr int in_seconds = 0;
constexpr int in_minutes = 1;
constexpr int in_hours = 2;
constexpr int in_days = 3;

/// A layer "Coarse mesh" of run_table() and the two forms.
struct Rig {
  Rig() { static_cast<void>(add(QStringLiteral("Coarse mesh"))); }

  mov::view::LayerId add(const QString& name) {
    return mov::test::app::add_table(projects, mov::test::app::run_table(),
                                     name);
  }
  /// The layer in row `row`; none beyond the last.
  [[nodiscard]] mov::app::LayerKey key(std::size_t row = 0) const {
    return row < projects.layers().size()
               ? mov::app::LayerKey{projects.layers()[row].id}
               : mov::app::LayerKey{};
  }
  [[nodiscard]] const core::SeriesSettings& settings() const {
    return stations_of(projects.layers()[0])->set().series;
  }
  [[nodiscard]] const core::ColumnSettings& column(int k) const {
    return settings().column(core::ColumnIndex{static_cast<std::size_t>(k)});
  }
  /// The raise of the water level, in metres.
  [[nodiscard]] double raise() const {
    const core::ColumnShift set = mov::test::must(column(level).shift);
    REQUIRE(std::holds_alternative<core::Raise>(set));
    return std::get<core::Raise>(set).by.as(core::LengthUnit::meter);
  }

  mov::test::ManualTime time{core::Time{}};
  mov::test::FakeZones zones{{"UTC"}};
  mov::app::SettingsStore store{view::UserSettings{}};
  mov::app::DisplaySetting display{store, zones, time};
  mov::app::ProjectLayerListModel projects;
  mov::app::ShiftForm shift{projects, display};
  mov::app::UnitsForm units{projects};
};

/// The row of `field` that states `name`.
[[nodiscard]] int row_of(const mov::app::StatedField& field, const char* name) {
  const auto row = field.choices.indexOf(QString::fromLatin1(name));
  REQUIRE(row > 0);
  return static_cast<int>(row);
}

}  // namespace

// ---- Shift ----

TEST_CASE("the shift form opens on what the layer has", "[app][layer_forms]") {
  Rig rig;
  CHECK_FALSE(rig.shift.active());
  CHECK(rig.shift.example().isEmpty());
  CHECK_FALSE(rig.shift.apply());
  rig.shift.open(rig.key(3));  // no row
  CHECK_FALSE(rig.shift.active());
  rig.shift.open(rig.key());
  CHECK(rig.shift.active());
  CHECK(rig.shift.layerName() == QStringLiteral("Coarse mesh"));
  CHECK(rig.shift.columnNames().size() == 3);
  CHECK(rig.shift.columnNames().at(level) == QStringLiteral("Water level"));
  CHECK(rig.shift.columnLine() ==
        QStringLiteral("Water level, m above NAVD88"));
  CHECK(rig.shift.isHeight());
  CHECK(rig.shift.amount().isEmpty());
  CHECK(rig.shift.amountUnit() == QStringLiteral("m"));
  CHECK(rig.shift.later().isEmpty());
  CHECK(mov::app::ShiftForm::laterUnitNames() ==
        QStringList{"s", "min", "h", "d"});
  CHECK(rig.shift.laterUnit() == in_hours);
  CHECK(rig.shift.datumNow() == QStringLiteral("NAVD88"));
  CHECK_FALSE(rig.shift.onAnotherDatum());
  CHECK_FALSE(rig.shift.shifted());
  CHECK(rig.shift.problem().isEmpty());
}

TEST_CASE("the forms call a file's datum by its name", "[app][layer_forms]") {
  Rig rig;
  const auto with = [&rig](core::VerticalDatum datum) {
    rig.projects.remove(0);
    static_cast<void>(mov::test::app::add_table(
        rig.projects, mov::test::app::run_table(datum),
        QStringLiteral("Coarse mesh")));
  };
  with(core::VerticalDatum::cd);
  rig.shift.open(rig.key());
  CHECK(rig.shift.datumNow() == QStringLiteral("Chart datum"));
  rig.units.open(rig.key());
  CHECK(rig.units.datum().text == QStringLiteral("Chart datum"));

  with(core::VerticalDatum::odn);
  rig.shift.open(rig.key());
  rig.shift.setAmount(QStringLiteral("0.2"));
  rig.shift.setOnAnotherDatum(true);
  rig.shift.setDatumIndex(
      static_cast<int>(rig.shift.datumNames().indexOf(QStringLiteral("MSL"))));
  CHECK(rig.shift.example().contains(
      QStringLiteral("1.82 m above Ordnance Datum (Newlyn) to 2.02 m above "
                     "MSL")));
}

TEST_CASE("a raise is entered, told and applied", "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(rig.key());
  rig.shift.setAmount(QStringLiteral("+0.12"));
  CHECK(rig.shift.example() ==
        QStringLiteral("At Pensacola, the layer's highest value goes from "
                       "1.82 m to 1.94 m."));
  rig.shift.setLater(QStringLiteral("1.5"));
  CHECK(rig.shift.example().endsWith(
      QStringLiteral(" Every value is 90 min later.")));
  // Nothing is applied yet.
  CHECK_FALSE(rig.column(level).shift.has_value());
  REQUIRE(rig.shift.apply());
  CHECK(rig.raise() == Approx(0.12));
  CHECK(rig.settings().later() == 90min);
  CHECK(rig.shift.shifted());

  SECTION("and shown again") {
    rig.shift.open(rig.key());
    CHECK(rig.shift.amount() == QStringLiteral("+0.12"));
    CHECK(rig.shift.later() == QStringLiteral("+90"));
    CHECK(rig.shift.laterUnit() == in_minutes);
  }
  SECTION("and removed") {
    CHECK(rig.shift.shiftEntered());
    rig.shift.removeShift();
    // Of the entries only.
    CHECK_FALSE(rig.shift.shiftEntered());
    CHECK(rig.column(level).shift.has_value());
    CHECK(rig.shift.problem().isEmpty());
    REQUIRE(rig.shift.apply());
    CHECK_FALSE(rig.column(level).shift.has_value());
    CHECK(rig.settings().later() == 0ms);
    CHECK_FALSE(rig.shift.shifted());
  }
  SECTION("and entered away") {
    rig.shift.open(rig.key());
    rig.shift.setAmount(QString{});
    rig.shift.setLater(QStringLiteral("0"));
    REQUIRE(rig.shift.apply());
    CHECK_FALSE(rig.shift.shifted());
  }
}

TEST_CASE("a time is entered in the unit chosen", "[app][layer_forms]") {
  struct Row {
    const char* typed;
    int unit;
    std::chrono::milliseconds later;
    /// As told, and as shown when the form opens again.
    const char* told;
    const char* shown;
    int shown_in;
  };
  const auto row = GENERATE(
      Row{"90", in_seconds, 90s, "90 s later", "+90", in_seconds},
      Row{"-90", in_minutes, -90min, "90 min earlier", "−90", in_minutes},
      Row{"0.5", in_hours, 30min, "30 min later", "+30", in_minutes},
      Row{"2", in_days, 48h, "2 d later", "+2", in_days},
      Row{"-1.5", in_days, -36h, "36 h earlier", "−36", in_hours},
      Row{"24", in_hours, 24h, "1 d later", "+1", in_days},
      // No whole number of any unit: hours.
      Row{"4.5", in_seconds, 4500ms, "4.5 s later", "+4.5", in_seconds});
  CAPTURE(row.typed, row.unit);
  Rig rig;
  rig.shift.open(rig.key());
  rig.shift.setLaterUnit(row.unit);
  rig.shift.setLater(QString::fromLatin1(row.typed));
  CHECK(rig.shift.example() ==
        QStringLiteral("Every value is %1.").arg(QLatin1String{row.told}));
  REQUIRE(rig.shift.apply());
  CHECK(rig.settings().later() == row.later);

  rig.shift.open(rig.key());
  CHECK(rig.shift.later() == QString::fromUtf8(row.shown));
  CHECK(rig.shift.laterUnit() == row.shown_in);
  // Applied without an edit, not a millisecond is lost.
  REQUIRE(rig.shift.apply());
  CHECK(rig.settings().later() == row.later);
}

TEST_CASE("another unit gives the number typed another meaning",
          "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(rig.key());
  rig.shift.setLater(QStringLiteral("2"));
  rig.shift.setLaterUnit(in_days);
  CHECK(rig.shift.later() == QStringLiteral("2"));
  CHECK(rig.shift.example() == QStringLiteral("Every value is 2 d later."));
  rig.shift.setLaterUnit(7);  // no such unit
  CHECK(rig.shift.laterUnit() == in_days);

  SECTION("also of a shift the layer has, over a thousand") {
    rig.shift.setLaterUnit(in_minutes);
    rig.shift.setLater(QStringLiteral("1001"));
    REQUIRE(rig.shift.apply());
    rig.shift.open(rig.key());
    CHECK(rig.shift.later() == QStringLiteral("+1001"));
    rig.shift.setLaterUnit(in_seconds);
    CHECK(rig.shift.problem().isEmpty());
    REQUIRE(rig.shift.apply());
    CHECK(rig.settings().later() == 1001s);
  }
  SECTION("and is forgotten with the form") {
    rig.shift.close();
    rig.shift.open(rig.key());
    CHECK(rig.shift.laterUnit() == in_hours);
  }
}

TEST_CASE("a model's highest value is the run's", "[app][layer_forms]") {
  Rig rig;
  rig.projects.setModel(0, true);
  rig.shift.open(rig.key());
  rig.shift.setAmount(QStringLiteral("0.12"));
  CHECK(rig.shift.example() ==
        QStringLiteral("At Pensacola, the run's highest value goes from "
                       "1.82 m to 1.94 m."));
}

TEST_CASE("heights are entered in the display units", "[app][layer_forms]") {
  Rig rig;
  rig.display.chooseUnits(1);  // English
  rig.shift.open(rig.key());
  CHECK(rig.shift.amountUnit() == QStringLiteral("ft"));
  rig.shift.setAmount(QStringLiteral("0.4"));
  CHECK(rig.shift.example().contains(
      QStringLiteral("goes from 5.971 ft to 6.371 ft")));
  REQUIRE(rig.shift.apply());
  CHECK(rig.raise() == Approx(0.4 * 0.3048));

  // Opened in metres and applied without an edit, not a digit is lost.
  rig.display.chooseUnits(0);
  const double before = rig.raise();
  rig.shift.open(rig.key());
  CHECK(rig.shift.amount() == QStringLiteral("+0.122"));
  REQUIRE(rig.shift.apply());
  CHECK(rig.raise() == before);
}

TEST_CASE("heights are put on another datum", "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(rig.key());
  CHECK_FALSE(rig.shift.datumNames().contains(QStringLiteral("NAVD88")));
  CHECK_FALSE(rig.shift.datumNames().contains(QStringLiteral("STND")));
  CHECK_FALSE(rig.shift.datumNames().contains(QStringLiteral("Chart datum")));
  CHECK(rig.shift.datumNames().contains(
      QStringLiteral("Ordnance Datum (Newlyn)")));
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
  const core::ColumnShift shift = mov::test::must(rig.column(level).shift);
  CHECK(std::get<core::Rebase>(shift).onto == core::VerticalDatum::mllw);
  // Opened again, it is still NAVD88 that the heights leave.
  rig.shift.open(rig.key());
  CHECK(rig.shift.onAnotherDatum());
  CHECK(rig.shift.datumIndex() == mllw);
  CHECK(rig.shift.datumNow() == QStringLiteral("NAVD88"));
}

TEST_CASE("another datum needs an amount, and 0 is one", "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(rig.key());
  rig.shift.setOnAnotherDatum(true);
  rig.shift.setDatumIndex(0);
  // Heights with another name and the same numbers: nobody asked for that.
  CHECK(rig.shift.problem().startsWith(QStringLiteral("Enter what is added")));
  CHECK_FALSE(rig.shift.apply());
  rig.shift.setAmount(QStringLiteral("0"));
  CHECK(rig.shift.problem().isEmpty());
  REQUIRE(rig.shift.apply());
  const core::ColumnShift shift = mov::test::must(rig.column(level).shift);
  CHECK(std::get<core::Rebase>(shift).by.as(core::LengthUnit::meter) == 0.0);
  // Opened again it is still an amount.
  rig.shift.open(rig.key());
  CHECK(rig.shift.amount() == QStringLiteral("0"));
  CHECK(rig.shift.problem().isEmpty());
}

TEST_CASE("why heights cannot leave their datum", "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(rig.key());
  CHECK(rig.shift.datumObstacle().isEmpty());
  rig.units.open(rig.key());
  rig.units.setColumn(nameless);
  rig.units.chooseUnit(row_of(rig.units.unit(), "m"));
  REQUIRE(rig.units.apply());
  rig.shift.open(rig.key());
  rig.shift.setColumn(nameless);
  CHECK(rig.shift.datumObstacle().contains(QStringLiteral("State which")));
}

TEST_CASE("an amount that was not edited stays exact", "[app][layer_forms]") {
  Rig rig;
  auto fields = rig.settings().fields();
  // No round trip through feet gives this back.
  const core::Length by = core::Length::in(0.1234567, core::LengthUnit::meter);
  fields.columns[level].shift = core::Raise{by};
  REQUIRE(rig.projects.set_series(rig.projects.layers()[0].id, fields));
  rig.display.chooseUnits(1);  // English
  rig.shift.open(rig.key());
  rig.shift.setLater(QStringLiteral("1"));
  REQUIRE(rig.shift.apply());
  CHECK(rig.column(level).shift ==
        std::optional<core::ColumnShift>{core::Raise{by}});
}

TEST_CASE("a direction has no highest value, but a time",
          "[app][layer_forms]") {
  Rig rig;
  rig.units.open(rig.key());
  rig.units.setColumn(nameless);
  rig.units.chooseQuantity(
      row_of(rig.units.quantity(), "Wind direction (from)"));
  rig.units.chooseUnit(1);
  REQUIRE(rig.units.apply());
  rig.shift.open(rig.key());
  rig.shift.setColumn(nameless);
  rig.shift.setAmount(QStringLiteral("10"));
  CHECK(rig.shift.example().isEmpty());
  rig.shift.setLater(QStringLiteral("1"));
  CHECK(rig.shift.example() == QStringLiteral("Every value is 1 h later."));
}

TEST_CASE("another series has its own amount, in its own unit",
          "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(rig.key());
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
        std::optional<core::ColumnShift>{core::PlainOffset{
            .by = -2.0, .unit = core::SpeedUnit::meter_per_second}});
}

TEST_CASE("what is no number is said, not guessed", "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(rig.key());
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
  SECTION("a time, whatever its unit") {
    const int unit = GENERATE(in_seconds, in_minutes, in_hours, in_days);
    rig.shift.setLaterUnit(unit);
    rig.shift.setLater(QStringLiteral("soon"));
    CHECK_FALSE(rig.shift.apply());
    CHECK(
        rig.shift.problem() ==
        QStringLiteral("Enter how much later as a number, such as 1 or -0.5."));
    rig.shift.setLater(QStringLiteral("1e300"));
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
  rig.shift.open(rig.key(1));
  rig.units.open(rig.key(1));
  rig.projects.remove(0);  // another one: its row is 0 now
  CHECK(rig.shift.layerName() == QStringLiteral("other"));
  CHECK(rig.units.layerName() == QStringLiteral("other"));
  rig.projects.remove(0);
  CHECK_FALSE(rig.shift.active());
  CHECK_FALSE(rig.units.active());
  CHECK_FALSE(rig.shift.apply());
  CHECK_FALSE(rig.units.apply());
}

TEST_CASE("layers in place of the ones there take the forms with them",
          "[app][layer_forms]") {
  Rig rig;
  rig.shift.open(rig.key());
  rig.units.open(rig.key());
  // Their dialogs close on being told.
  int told = 0;
  QObject::connect(&rig.shift, &mov::app::ShiftForm::changed, &rig.shift,
                   [&told] { ++told; });
  QObject::connect(&rig.units, &mov::app::UnitsForm::changed, &rig.units,
                   [&told] { ++told; });
  static_cast<void>(rig.projects.replace(mov::app::PreparedLayers{}));
  CHECK(told == 2);
  CHECK_FALSE(rig.shift.active());
  CHECK_FALSE(rig.units.active());
}

// ---- Units and datum ----

TEST_CASE("what the file says cannot be stated", "[app][layer_forms]") {
  Rig rig;
  rig.units.open(rig.key());
  CHECK(rig.units.complete());
  CHECK(rig.units.quantity().known);
  CHECK(rig.units.quantity().text == QStringLiteral("Water level"));
  CHECK(rig.units.unit().text == QStringLiteral("m"));
  CHECK(rig.units.datum().text == QStringLiteral("NAVD88"));
  rig.units.chooseUnit(1);
  rig.units.chooseDatum(1);
  rig.units.chooseQuantity(1);
  REQUIRE(rig.units.apply());
  CHECK(rig.column(level).stated == core::ColumnStatement{});
  rig.units.setColumn(wind);
  CHECK(rig.units.complete());
  CHECK_FALSE(rig.units.datum().applies);
  // The series that the file only calls a value.
  rig.units.setColumn(nameless);
  CHECK_FALSE(rig.units.complete());
}

TEST_CASE("what an IMEDS file's first two lines say is the file's word",
          "[app][layer_forms]") {
  Rig rig;
  rig.projects.remove(0);
  static_cast<void>(mov::test::app::add_project(
      rig.projects, "io/imeds/mllw_small.imeds", QStringLiteral("gauges")));
  rig.units.open(rig.key());
  CHECK(rig.units.complete());
  CHECK(rig.units.quantity().known);
  CHECK(rig.units.quantity().text == QStringLiteral("Water level"));
  CHECK(rig.units.unit().known);
  CHECK(rig.units.unit().text == QStringLiteral("m"));
  CHECK(rig.units.datum().text == QStringLiteral("MLLW"));
}

TEST_CASE("a series without a name is given one", "[app][layer_forms]") {
  Rig rig;
  rig.units.open(rig.key());
  rig.units.setColumn(nameless);
  CHECK_FALSE(rig.units.quantity().known);
  CHECK(rig.units.quantity().index == 0);
  CHECK(rig.units.quantity().text == QStringLiteral("Not stated"));
  rig.units.chooseQuantity(
      row_of(rig.units.quantity(), "Predicted water level"));
  rig.units.chooseUnit(row_of(rig.units.unit(), "ft"));
  CHECK(rig.units.problem().isEmpty());

  SECTION("and its unit and datum") {
    rig.units.chooseDatum(row_of(rig.units.datum(), "MSL"));
    REQUIRE(rig.units.apply());
    const core::ColumnStatement& stated = rig.column(nameless).stated;
    CHECK(stated.quantity == core::Quantity::water_level_prediction);
    CHECK(stated.datum == core::VerticalDatum::msl);
    CHECK(stated.unit == std::optional<core::Unit>{core::LengthUnit::foot});
    rig.units.open(rig.key());
    rig.units.setColumn(nameless);
    CHECK(rig.units.unit().text == QStringLiteral("ft"));
  }
  SECTION("another name lets go of a unit that is not its own") {
    rig.units.chooseQuantity(row_of(rig.units.quantity(), "Air pressure"));
    CHECK(rig.units.unit().index == 0);
    CHECK_FALSE(rig.units.datum().applies);
  }
  SECTION("not the name of another series in the file") {
    rig.units.chooseQuantity(row_of(rig.units.quantity(), "Water level"));
    CHECK_FALSE(rig.units.problem().isEmpty());
    CHECK_FALSE(rig.units.apply());
    rig.units.setColumn(level);
    CHECK(rig.units.problem().contains(QStringLiteral(": ")));
  }
}

TEST_CASE("a statement that a shift stands on stays until the shift goes",
          "[app][layer_forms]") {
  Rig rig;
  const auto state = [&](const char* unit) {
    rig.units.open(rig.key());
    rig.units.setColumn(nameless);
    rig.units.chooseUnit(row_of(rig.units.unit(), unit));
  };
  const auto move_by_five = [&] {
    rig.shift.open(rig.key());
    rig.shift.setColumn(nameless);
    rig.shift.setAmount(QStringLiteral("5"));
    REQUIRE(rig.shift.apply());
  };
  SECTION("the unit of a height") {
    state("m");
    REQUIRE(rig.units.apply());
    move_by_five();
    state("kt");
    CHECK(rig.units.problem().contains(QStringLiteral("Remove the shift")));
    CHECK_FALSE(rig.units.apply());
  }
  SECTION("5 kt are not 5 m/s") {
    state("kt");
    REQUIRE(rig.units.apply());
    move_by_five();
    state("m/s");
    CHECK(rig.units.problem().contains(QStringLiteral("Remove the shift")));
    CHECK_FALSE(rig.units.apply());
  }
  SECTION("the datum the heights left") {
    state("m");
    rig.units.chooseDatum(row_of(rig.units.datum(), "MSL"));
    REQUIRE(rig.units.apply());
    rig.shift.open(rig.key());
    rig.shift.setColumn(nameless);
    rig.shift.setOnAnotherDatum(true);
    rig.shift.setDatumIndex(0);
    rig.shift.setAmount(QStringLiteral("0.1"));
    REQUIRE(rig.shift.apply());
    rig.units.open(rig.key());
    rig.units.setColumn(nameless);
    rig.units.chooseDatum(row_of(rig.units.datum(), "MLLW"));
    CHECK(rig.units.problem().contains(QStringLiteral("Remove the shift")));
    CHECK_FALSE(rig.units.apply());
  }
}

TEST_CASE("a unit that is no length leaves no datum", "[app][layer_forms]") {
  SECTION("one that the user stated goes") {
    Rig rig;
    rig.units.open(rig.key());
    rig.units.setColumn(nameless);
    rig.units.chooseDatum(row_of(rig.units.datum(), "MSL"));
    rig.units.chooseUnit(row_of(rig.units.unit(), "kt"));
    CHECK(rig.units.problem().isEmpty());
    CHECK_FALSE(rig.units.datum().applies);
    REQUIRE(rig.units.apply());
    CHECK_FALSE(rig.column(nameless).stated.datum.has_value());
  }
  SECTION("beside one that the file has it is not offered") {
    // IMEDS names a datum and may leave the quantity out.
    Rig rig;
    rig.projects.remove(0);
    static_cast<void>(mov::test::app::add_table(
        rig.projects, mov::test::app::table_of_values_above_msl(),
        QStringLiteral("gauge")));
    rig.units.open(rig.key());
    CHECK(rig.units.datum().known);
    CHECK_FALSE(rig.units.unit().choices.contains(QStringLiteral("kt")));
    CHECK(rig.units.unit().choices.contains(QStringLiteral("ft")));
    // This one threw through QML once.
    rig.units.chooseQuantity(row_of(rig.units.quantity(), "Wind speed"));
    CHECK_FALSE(rig.units.problem().isEmpty());
    CHECK(rig.units.quantity().index > 0);
    CHECK(rig.units.unit().choices.size() == 1);
    CHECK_FALSE(rig.units.apply());
    rig.units.chooseQuantity(row_of(rig.units.quantity(), "Water level"));
    rig.units.chooseUnit(row_of(rig.units.unit(), "m"));
    CHECK(rig.units.apply());
  }
}
