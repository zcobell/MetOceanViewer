// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The words of a project layer's row, menu and legend
// (mov/app/layer_words.hpp).

#include <QLocale>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <optional>
#include <set>
#include <utility>

#include "mov/app/layer_words.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/station_settings.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
namespace core = mov::core;
namespace view = mov::view;
namespace words = mov::app::layer_words;

const QLocale english{QLocale::English, QLocale::UnitedStates};
constexpr auto metric = core::UnitSystem::metric;

[[nodiscard]] core::Raise raised(double metres) {
  return {core::Length::in(metres, core::LengthUnit::meter)};
}

/// A layer of run_table() whose settings `change` made.
struct Layer {
  template <class Change>
  explicit Layer(Change change) {
    const auto id = mov::test::app::add_table(
        projects, mov::test::app::run_table(), QStringLiteral("run"));
    auto fields = layer().set().series.fields();
    change(fields);
    const auto accepted = projects.set_series(id, std::move(fields));
    REQUIRE(accepted);
  }
  [[nodiscard]] const mov::app::StationLayer& layer() const {
    return *stations_of(projects.layers()[0]);
  }
  [[nodiscard]] QString row(core::UnitSystem units = metric) const {
    return words::row_line(english, projects.layers()[0], units);
  }
  [[nodiscard]] QString menu() const {
    return words::menu_shift(english, projects.layers()[0], metric);
  }
  [[nodiscard]] view::SeriesNote note(std::size_t column) const {
    return words::series_note(english, layer().data()->table->schema()[column],
                              layer().set().series, core::ColumnIndex{column},
                              metric);
  }

  mov::app::ProjectLayerListModel projects;
};

}  // namespace

TEST_CASE("amounts have the decimals they need", "[app][layer_words]") {
  CHECK(words::amount(english, 0.12) == "0.12");
  CHECK(words::amount(english, 2.0) == "2");
  CHECK(words::amount(english, 0.12345) == "0.123");
  CHECK(words::amount(english, 0.0001234) == "0.00012");
  CHECK(words::amount(QLocale{QLocale::German}, 0.5) == "0,5");
  CHECK(words::signed_amount(english, 0.12, core::LengthUnit::meter) ==
        "+0.12 m");
  CHECK(words::signed_amount(english, -1.0, std::nullopt) ==
        QStringLiteral("−1"));
}

TEST_CASE("times say how long they are", "[app][layer_words]") {
  CHECK(words::later(english, 1h) == "1 h later");
  CHECK(words::later(english, -90min) == "90 min earlier");
  CHECK(words::later(english, 48h) == "2 d later");
  CHECK(words::later(english, 30s) == "30 s later");
  CHECK(words::later(english, 1h + 1min + 1s) == "3,661 s later");
  // No whole number of any unit.
  CHECK(words::later(english, 4500ms) == "4.5 s later");
  CHECK(words::later(english, 0ms).isEmpty());
}

TEST_CASE("a layer as it was read tells its datum", "[app][layer_words]") {
  const Layer plain{[](auto&) {}};
  CHECK(plain.row() == QStringLiteral("Observations · NAVD88"));
  CHECK(plain.menu().isEmpty());
  CHECK(plain.note(0).empty());
}

TEST_CASE("a shifted layer tells its shift", "[app][layer_words]") {
  SECTION("raised, and later") {
    const Layer layer{[](auto& fields) {
      fields.columns[0].shift = raised(0.12);
      fields.later = 1h;
    }};
    CHECK(layer.row() ==
          QStringLiteral("Observations · raised 0.12 m, 1 h later"));
    CHECK(layer.menu() == "+0.12 m, 1 h later");
    CHECK(layer.note(0) ==
          view::SeriesNote{.moved = "raised 0.12 m, 1 h later"});
    // The wind was moved in time alone.
    CHECK(layer.note(1).moved == "1 h later");
  }
  SECTION("lowered, in feet") {
    const Layer layer{
        [](auto& fields) { fields.columns[0].shift = raised(-0.3048); }};
    CHECK(layer.row(core::UnitSystem::english) ==
          QStringLiteral("Observations · lowered 1 ft"));
  }
  SECTION("onto another datum") {
    const Layer layer{[](auto& fields) {
      fields.columns[0].shift =
          core::Rebase{.from = core::VerticalDatum::navd88,
                       .by = raised(0.12).by,
                       .onto = core::VerticalDatum::mllw};
    }};
    CHECK(layer.row() == QStringLiteral("Observations · +0.12 m, now MLLW"));
  }
  SECTION("a series that is no height, by its name") {
    const Layer layer{[](auto& fields) {
      fields.columns[1].shift = core::PlainOffset{
          .by = 1.0, .unit = core::SpeedUnit::meter_per_second};
    }};
    CHECK(layer.row() == QStringLiteral("Observations · Wind speed +1 m/s"));
    CHECK(layer.note(1).moved == "+1 m/s");
  }
}

TEST_CASE("a layer tells the factor of its values", "[app][layer_words]") {
  SECTION("of its heights, before the shift") {
    const Layer layer{[](auto& fields) {
      fields.columns[0].scale = 1.05;
      fields.columns[0].shift = raised(0.12);
      fields.later = 1h;
    }};
    CHECK(layer.row() ==
          QStringLiteral("Observations · × 1.05, raised 0.12 m, 1 h later"));
    CHECK(layer.menu() == QStringLiteral("× 1.05, +0.12 m, 1 h later"));
    CHECK(layer.note(0).moved == "× 1.05, raised 0.12 m, 1 h later");
    CHECK(layer.note(1).moved == "1 h later");
  }
  SECTION("alone, with the digits that it has") {
    const Layer layer{[](auto& fields) { fields.columns[1].scale = -0.44704; }};
    CHECK(layer.row() ==
          QStringLiteral("Observations · Wind speed × −0.44704"));
    CHECK(layer.menu() == QStringLiteral("Wind speed × −0.44704"));
    CHECK(layer.note(1).moved == "× −0.44704");
  }
}

TEST_CASE("a shift does not hide that the datum is missing",
          "[app][layer_words]") {
  // The other series are no heights: a wind in m/s, and values without a unit.
  mov::app::ProjectLayerListModel projects;
  const auto id = mov::test::app::add_project(
      projects, "io/imeds/header_unit_no_datum.imeds",
      QStringLiteral("gauges"));
  const auto row = [&] {
    return words::row_line(english, projects.layers()[0], metric);
  };
  CHECK(row() == QStringLiteral("Observations · datum not stated"));
  mov::test::app::shift(projects, id, 0.0, 1h);
  CHECK(row() == QStringLiteral("Observations · 1 h later, datum not stated"));
}

TEST_CASE("what was stated is told apart from the shift",
          "[app][layer_words]") {
  const Layer layer{[](auto& fields) {
    fields.columns[2].stated = {
        .quantity = core::Quantity::water_level_prediction,
        .unit = core::LengthUnit::meter,
        .datum = core::VerticalDatum::msl};
    fields.columns[2].shift = raised(0.12);
  }};
  CHECK(layer.note(2) ==
        view::SeriesNote{.moved = "raised 0.12 m",
                         .stated = "quantity Predicted water level, unit m, "
                                   "datum MSL stated by the user"});
}

TEST_CASE("the facts are the stations and the days", "[app][layer_words]") {
  const auto facts = [](std::chrono::milliseconds later) {
    const Layer layer{[later](auto& fields) { fields.later = later; }};
    return words::facts(english, layer.projects.layers()[0]);
  };
  CHECK(facts(0h) == QStringLiteral("2 stations · Sep 16, 2020"));
  // The days as the chart has them.
  CHECK(facts(48h) == QStringLiteral("2 stations · Sep 18, 2020"));
}

TEST_CASE("every fault says what is wrong", "[app][layer_words]") {
  using enum core::SettingsFault;
  std::set<QString> sentences;
  for (const auto fault : {column_count,
                           quantity_known,
                           unit_known,
                           datum_known,
                           quantity_taken,
                           unit_of_another_kind,
                           no_datum_for_quantity,
                           datum_of_one_station,
                           datum_without_length,
                           not_a_height,
                           is_a_height,
                           no_datum_to_leave,
                           leaves_another_datum,
                           leaves_station_datum,
                           same_datum,
                           offset_in_another_unit,
                           not_finite,
                           scale_is_zero,
                           scale_of_direction,
                           time_out_of_range}) {
    CAPTURE(static_cast<int>(fault));
    CHECK(words::fault(fault).endsWith(QLatin1Char{'.'}));
    sentences.insert(words::fault(fault));
  }
  // Only what the file knows itself is one sentence for three.
  CHECK(sentences.size() == 18);
  // Those that a user meets in the dialogs.
  CHECK(words::fault(quantity_taken) ==
        "Another series in this file already has this quantity.");
  CHECK(words::fault(same_datum) == "The heights are on this datum already.");
  CHECK(words::fault(no_datum_to_leave).startsWith("State which datum"));
  CHECK(words::fault(time_out_of_range) ==
        "This is too far to move the times.");
}
