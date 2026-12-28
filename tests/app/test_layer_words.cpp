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
#include <utility>

#include "mov/app/layer_words.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/datum.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/series_settings.hpp"
#include "mov/view/station_settings.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
namespace core = mov::core;
namespace view = mov::view;
namespace words = mov::app::layer_words;

const QLocale english{QLocale::English, QLocale::UnitedStates};
constexpr auto metric = core::UnitSystem::metric;

[[nodiscard]] view::Raise raised(double metres) {
  return {core::Length::in(metres, core::LengthUnit::meter)};
}

/// A layer of run_table() whose settings `change` made.
struct Layer {
  template <class Change>
  explicit Layer(Change change) {
    const auto id = mov::test::app::add_table(
        projects, mov::test::app::run_table(), QStringLiteral("run"));
    auto fields = layer().set.series.fields();
    change(fields);
    projects.set_series(
        id, view::SeriesSettings::make(layer().data->table->schema(),
                                       std::move(fields))
                .value());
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
  [[nodiscard]] QString note(std::size_t column) const {
    return words::legend_note(english, layer().data->table->schema()[column],
                              layer().set.series, core::ColumnIndex{column},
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
  CHECK(words::signed_amount(english, -1.0, std::nullopt) == "-1");
}

TEST_CASE("times say how long they are", "[app][layer_words]") {
  CHECK(words::later(english, 1h) == "1 h later");
  CHECK(words::later(english, -90min) == "1 h 30 min earlier");
  CHECK(words::later(english, 1500ms) == "1.5 s later");
  CHECK(words::later(english, 0ms).isEmpty());
}

TEST_CASE("a layer as it was read tells its datum", "[app][layer_words]") {
  const Layer plain{[](auto&) {}};
  CHECK(plain.row() == QStringLiteral("Observations · NAVD88"));
  CHECK(plain.menu().isEmpty());
  CHECK(plain.note(0).isEmpty());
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
    CHECK(layer.note(0) == "raised 0.12 m, 1 h later");
    // The wind was moved in time alone.
    CHECK(layer.note(1) == "1 h later");
  }
  SECTION("lowered, in feet") {
    const Layer layer{
        [](auto& fields) { fields.columns[0].shift = raised(-0.3048); }};
    CHECK(layer.row(core::UnitSystem::english) ==
          QStringLiteral("Observations · lowered 1 ft"));
  }
  SECTION("onto another datum") {
    const Layer layer{[](auto& fields) {
      fields.columns[0].shift = view::Rebase{.by = raised(0.12).by,
                                             .onto = core::VerticalDatum::mllw};
    }};
    CHECK(layer.row() == QStringLiteral("Observations · +0.12 m, now MLLW"));
  }
  SECTION("a series that is no height, by its name") {
    const Layer layer{
        [](auto& fields) { fields.columns[1].shift = view::PlainOffset{1.0}; }};
    CHECK(layer.row() == QStringLiteral("Observations · Wind speed +1 m/s"));
    CHECK(layer.note(1) == "+1 m/s");
  }
}

TEST_CASE("the facts are the stations and the days", "[app][layer_words]") {
  const Layer layer{[](auto&) {}};
  CHECK(words::facts(english, layer.projects.layers()[0]) ==
        QStringLiteral("2 stations · Sep 16, 2020"));
}

TEST_CASE("every fault says what is wrong", "[app][layer_words]") {
  using enum view::SettingsFault;
  for (const auto fault :
       {column_count, quantity_known, unit_known, datum_known, quantity_taken,
        unit_of_another_kind, no_datum_for_quantity, datum_of_one_station,
        not_a_height, is_a_height, no_datum_to_leave, not_finite,
        time_out_of_range}) {
    CAPTURE(static_cast<int>(fault));
    CHECK(words::fault(fault).endsWith(QLatin1Char{'.'}));
  }
}
