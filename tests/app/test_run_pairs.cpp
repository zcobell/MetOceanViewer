// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include <QObject>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <tuple>
#include <variant>

#include "catalog_test_support.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_pairs.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/time.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"
#include "project_layer_fixtures.hpp"
#include "run_pair_support.hpp"

namespace {

namespace core = mov::core;
namespace view = mov::view;
using mov::app::Against;
using mov::app::PairChoices;
using mov::app::RunPairs;
using mov::test::must;
using mov::test::app::add_run;
using mov::test::app::Coops;
using mov::test::app::five_days;
using mov::test::app::Ndbc;
using mov::test::app::Usgs;
using namespace std::chrono_literals;

struct Rig {
  Rig() {
    QObject::connect(&pairs, &RunPairs::changed, &pairs, [this] { ++changes; });
  }
  void install_coops() {
    layers.install<Coops>(
        mov::test::app::layer_of<Coops>(mov::test::app::coops_stations()));
  }

  mov::app::ProjectLayerListModel projects;
  mov::app::StationLayers layers;
  RunPairs pairs{projects, layers};
  int changes = 0;
};

[[nodiscard]] view::SeriesOfGauge pensacola_level() {
  return {.gauge = mov::test::app::pensacola_gauge(),
          .series = core::Quantity::water_level};
}

}  // namespace

TEST_CASE("pairing follows the layers", "[app][run_pairs]") {
  Rig rig;
  CHECK(rig.pairs.inputs().layers.empty());
  const view::LayerId run =
      add_run(rig.projects, mov::test::app::run_of_five_days(),
              QStringLiteral("Fine mesh"));
  REQUIRE(rig.pairs.inputs().layers.size() == 1);
  CHECK(rig.pairs.inputs().layers.front().id == run);
  CHECK(rig.pairs.inputs().layers.front().role == view::LayerRole::model);

  SECTION("a run that the user moves is another") {
    rig.changes = 0;
    mov::test::app::shift(rig.projects, run, 0.0, 1h);
    CHECK(rig.changes == 1);
  }
  SECTION("a name, a color and a line are nothing to a pair") {
    rig.changes = 0;
    rig.projects.rename(mov::app::LayerKey{run}, QStringLiteral("Other"));
    rig.projects.setPaletteSlot(0, 3);
    rig.projects.setLineStyle(0, 1);
    CHECK(rig.changes == 0);
  }
  SECTION("a removed one is gone") {
    rig.projects.remove(0);
    CHECK(rig.pairs.inputs().layers.empty());
  }
}

TEST_CASE("pairing follows the catalogs", "[app][run_pairs]") {
  Rig rig;
  const auto& gauges = rig.pairs.inputs().gauges;
  CHECK(std::holds_alternative<view::Pending>(
      std::get<view::NetworkGauges<Coops>>(gauges)));
  rig.layers.set_unavailable<Ndbc>();
  CHECK(std::holds_alternative<view::Unavailable>(
      std::get<view::NetworkGauges<Ndbc>>(gauges)));
  CHECK(std::holds_alternative<view::Pending>(
      std::get<view::NetworkGauges<Usgs>>(gauges)));
  rig.install_coops();
  const auto& coops = std::get<view::NetworkGauges<Coops>>(gauges);
  REQUIRE(std::holds_alternative<view::SharedGauges<Coops>>(coops));
  CHECK(std::get<view::SharedGauges<Coops>>(coops).catalog().size() == 2);
  CHECK(rig.changes == 2);
}

TEST_CASE("a run is compared with the tide until it is not",
          "[app][run_pairs]") {
  Rig rig;
  const view::LayerId run{7};
  rig.pairs.compare_with(run, Against::predicted_tide);
  rig.pairs.compare_with(run, Against::predicted_tide);
  CHECK(rig.changes == 1);
  CHECK(rig.pairs.inputs().against_tide == view::RunsAgainstTide{run});
  rig.pairs.compare_with(run, Against::measured);
  CHECK(rig.changes == 2);
  CHECK(rig.pairs.inputs().against_tide.empty());
}

TEST_CASE("what a gauge was found without is kept once, until forgotten",
          "[app][run_pairs]") {
  Rig rig;
  const mov::app::HasNone none{.series = pensacola_level(),
                               .range = five_days()};
  rig.pairs.note_without(none);
  rig.pairs.note_without(none);
  CHECK(rig.changes == 1);
  // In parentheses: Catch2 cannot print a TimeRange.
  CHECK((rig.pairs.inputs().without ==
         view::FoundWithout{{pensacola_level(), {five_days()}}}));
  rig.pairs.forget_without();
  CHECK(rig.changes == 2);
  CHECK(rig.pairs.inputs().without.empty());
}

TEST_CASE("a session's choices take the place of all of the user's at once",
          "[app][run_pairs]") {
  Rig rig;
  CHECK(rig.pairs.choices() == PairChoices{});
  rig.pairs.compare_with(view::LayerId{3}, Against::predicted_tide);
  rig.pairs.note_without({.series = pensacola_level(), .range = five_days()});
  const PairChoices saved{
      .tolerance = view::PairingTolerance::make(250),
      .manual = {{{.layer = view::LayerId{7}, .station = 0}, std::nullopt}},
      .against_tide = {view::LayerId{7}}};
  rig.changes = 0;
  rig.pairs.replace_choices(saved);
  CHECK(rig.changes == 1);
  CHECK(rig.pairs.choices() == saved);
  // The gauges may have data by now.
  CHECK(rig.pairs.inputs().without.empty());
  rig.pairs.replace_choices(saved);
  CHECK(rig.changes == 1);
}

TEST_CASE("the user's own partner of a run, or none", "[app][run_pairs]") {
  Rig rig;
  const view::ProjectStationRef run{.layer = view::LayerId{7}, .station = 0};
  rig.pairs.pair_with(run, mov::test::app::pensacola());
  CHECK((rig.pairs.inputs().manual ==
         view::ManualPairs{{run, mov::test::app::pensacola()}}));
  rig.pairs.pair_with(run, std::nullopt);
  CHECK((rig.pairs.inputs().manual == view::ManualPairs{{run, std::nullopt}}));
  CHECK(rig.changes == 2);
  rig.pairs.pair_with(run, std::nullopt);
  CHECK(rig.changes == 2);
  rig.pairs.pair_by_rule(run);
  CHECK(rig.changes == 3);
  CHECK(rig.pairs.inputs().manual.empty());
}

TEST_CASE("the tolerance is the default's until the user has their own",
          "[app][run_pairs]") {
  Rig rig;
  const auto of = [](int meters) {
    return must(view::PairingTolerance::make(meters));
  };
  rig.pairs.set_default_tolerance(of(200));
  CHECK(rig.pairs.inputs().tolerance == of(200).length());
  rig.pairs.set_tolerance(of(300));
  CHECK(rig.changes == 2);
  rig.pairs.set_default_tolerance(of(500));
  CHECK(rig.pairs.inputs().tolerance == of(300).length());
  CHECK(rig.changes == 2);
}

TEST_CASE(
    "a tolerance that the user typed is theirs, also the default's number",
    "[app][run_pairs]") {
  Rig rig;
  const auto of = [](int meters) {
    return must(view::PairingTolerance::make(meters));
  };
  rig.pairs.set_tolerance(of(100));
  rig.pairs.set_default_tolerance(of(500));
  CHECK(rig.pairs.inputs().tolerance == of(100).length());
  CHECK(rig.pairs.choices().tolerance == of(100));

  // A session without its own follows the settings.
  rig.pairs.replace_choices({});
  CHECK(rig.pairs.choices().tolerance == std::nullopt);
  CHECK(rig.pairs.inputs().tolerance == of(500).length());
  rig.pairs.set_default_tolerance(of(300));
  CHECK(rig.pairs.inputs().tolerance == of(300).length());
}
