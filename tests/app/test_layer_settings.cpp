// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// A project layer's settings (docs/phase6-design.md §2): its name, color, use
// and shift in ProjectLayerListModel, the rings of stations at one place, and
// what they change in Details.

#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "details_rig.hpp"
#include "hwm_fixtures.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/layer_color.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/layer_name.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/provider/station_type.hpp"
#include "mov/core/quantity.hpp"
#include "mov/core/series_settings.hpp"
#include "mov/core/station_table.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/test/must.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/time_range_strings.hpp"
#include "mov/view/hwm_content.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/line_style.hpp"
#include "mov/view/pairing.hpp"
#include "mov/view/station_ref.hpp"
#include "mov/view/station_settings.hpp"
#include "mov/view/viewport.hpp"
#include "project_layer_fixtures.hpp"

namespace {

using namespace std::chrono_literals;
using Catch::Approx;
using mov::app::ProjectLayerListModel;
using mov::app::Ready;
using mov::test::app::shift;
using R = ProjectLayerListModel::Role;
namespace core = mov::core;
namespace view = mov::view;

view::LayerId add_run(ProjectLayerListModel& projects, QString name) {
  return mov::test::app::add_table(projects, mov::test::app::run_table(),
                                   std::move(name));
}

[[nodiscard]] QVariant role(const ProjectLayerListModel& model, int row, R of) {
  return model.data(model.index(row), of);
}

[[nodiscard]] mov::app::LayerColor color(const ProjectLayerListModel& model,
                                         int row) {
  return role(model, row, R::LayerColorRole).value<mov::app::LayerColor>();
}

/// How often the model said that something is another now.
struct Told {
  explicit Told(const ProjectLayerListModel& model) {
    QObject::connect(&model, &ProjectLayerListModel::layersChanged, &context,
                     [this] { ++layers; });
    QObject::connect(&model, &ProjectLayerListModel::geoJsonChanged, &context,
                     [this] { ++sources; });
    QObject::connect(&model, &ProjectLayerListModel::settingsChanged, &context,
                     [this](view::LayerId id) { settings.push_back(id); });
    QObject::connect(&model, &ProjectLayerListModel::lineStyleChanged, &context,
                     [this](view::LayerId id) { lines.push_back(id); });
  }
  int layers = 0;
  int sources = 0;
  std::vector<view::LayerId> settings;
  std::vector<view::LayerId> lines;
  QObject context;
};

}  // namespace

TEST_CASE("a layer is renamed", "[app][project_layers]") {
  ProjectLayerListModel projects;
  add_run(projects, QStringLiteral("run.nc"));
  const Told told{projects};
  const mov::app::LayerKey run{projects.layers()[0].id};
  projects.rename(run, QStringLiteral("  Coarse mesh "));
  CHECK(role(projects, 0, R::NameRole) == QStringLiteral("Coarse mesh"));
  CHECK(told.layers == 1);
  projects.rename(run, QStringLiteral("  "));           // no name
  projects.rename(run, QStringLiteral("Coarse mesh"));  // the same
  projects.rename({}, QStringLiteral("x"));             // no layer
  CHECK(role(projects, 0, R::NameRole) == QStringLiteral("Coarse mesh"));
  CHECK(told.layers == 1);
}

TEST_CASE("a layer's name is the one that a session gives back",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  add_run(projects, QStringLiteral("two\nlines.nc"));
  CHECK(projects.layers()[0].name == QStringLiteral("two lines.nc"));
  // The file's own name stays.
  CHECK(projects.layers()[0].source == "two\nlines.nc");
  const mov::app::LayerKey run{projects.layers()[0].id};
  // Too long, and cut between the two halves of a character.
  projects.rename(run, QString(254, u'n') + QStringLiteral("\U0001F30A"));
  CHECK(projects.layers()[0].name == QString(254, u'n'));
  const QString name = projects.layers()[0].name;
  CHECK(mov::app::layer_name(name.toStdString()) == name);
}

TEST_CASE("a layer takes a palette color or one of its own",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  add_run(projects, QStringLiteral("a"));
  add_run(projects, QStringLiteral("b"));
  const Told told{projects};
  SECTION("one of the palette, which another layer can have too") {
    projects.setPaletteSlot(1, 0);
    CHECK(color(projects, 1).slot() == 0);
    CHECK(color(projects, 1).own().isEmpty());
    CHECK(told.layers == 1);
    projects.setPaletteSlot(1, 0);  // the same
    projects.setPaletteSlot(1, -1);
    projects.setPaletteSlot(1, 99);
    CHECK(told.layers == 1);
  }
  SECTION("its own") {
    projects.setOwnColor(0, QStringLiteral("#12ab9F"));
    CHECK(color(projects, 0).own() == QStringLiteral("#12ab9f"));
    CHECK(color(projects, 0).slot() == -1);
    projects.setOwnColor(0, QStringLiteral("teal"));
    CHECK(told.layers == 1);
    // Its palette color is free again.
    CHECK(projects.next_color() ==
          mov::test::must(mov::view::PaletteSlot::make(0)));
  }
  // The map's points are the same: only their color is not.
  CHECK(told.settings.empty());
}

TEST_CASE("a layer's lines are solid until the user says otherwise",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  add_run(projects, QStringLiteral("a"));
  const auto id = add_run(projects, QStringLiteral("b"));
  const view::StationRef station =
      view::ProjectStationRef{.layer = id, .station = 1};
  const Told told{projects};
  CHECK(role(projects, 1, R::LineStyleRole) == 0);
  CHECK(projects.line_style(station) == view::LineStyle::solid);
  projects.setLineStyle(1, 2);
  CHECK(role(projects, 1, R::LineStyleRole) == 2);
  CHECK(role(projects, 0, R::LineStyleRole) == 0);
  CHECK(projects.line_style(station) == view::LineStyle::dotted);
  projects.setLineStyle(1, 2);  // the same
  projects.setLineStyle(1, 3);  // no style
  projects.setLineStyle(1, -1);
  projects.setLineStyle(7, 1);  // no layer
  // Only the charts have to know.
  CHECK(told.lines == std::vector{id});
  CHECK(told.settings.empty());
  CHECK(told.layers == 0);
  CHECK(projects.line_style(mov::test::app::pensacola()) ==
        view::LineStyle::solid);
  projects.remove(1);
  CHECK(projects.line_style(station) == view::LineStyle::solid);
}

TEST_CASE("a layer of predictions alone has no line style to choose",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  add_run(projects, QStringLiteral("a run"));
  CHECK(role(projects, 0, R::OnlyPredictionsRole) == false);
  mov::test::app::add_table(projects, mov::test::app::prediction_table(),
                            QStringLiteral("a tide"));
  CHECK(role(projects, 1, R::OnlyPredictionsRole) == true);
  // The file may not say so, and the user does.
  const auto id = mov::test::app::add_table(
      projects,
      mov::test::app::prediction_table(core::GenericQuantity::value()),
      QStringLiteral("unnamed"));
  CHECK(role(projects, 2, R::OnlyPredictionsRole) == false);
  const Told told{projects};
  auto fields = stations_of(*projects.find(id))->set().series.fields();
  fields.columns[0].stated.quantity = core::Quantity::water_level_prediction;
  const auto accepted = projects.set_series(id, std::move(fields));
  REQUIRE(accepted);
  CHECK(told.settings == std::vector{id});
  CHECK(role(projects, 2, R::OnlyPredictionsRole) == true);
}

TEST_CASE("a layer is used as a model's or as observations",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto id = add_run(projects, QStringLiteral("run"));
  const Told told{projects};
  CHECK(role(projects, 0, R::IsModelRole) == false);
  projects.setModel(0, true);
  projects.setModel(0, true);
  CHECK(role(projects, 0, R::IsModelRole) == true);
  CHECK(role(projects, 0, R::DetailRole) == QStringLiteral("Model · NAVD88"));
  CHECK(told.settings == std::vector{id});
}

TEST_CASE("what pairing needs of a layer, and what is none of it",
          "[app][project_layers][pairing]") {
  ProjectLayerListModel projects;
  const auto id = add_run(projects, QStringLiteral("run"));
  const auto now = [&] {
    return mov::test::must(mov::app::pairing_layer(*projects.find(id)));
  };
  const view::PairingLayer before = now();
  CHECK(before.id == id);
  CHECK(before.role == view::LayerRole::observations);
  CHECK(before.shown);
  CHECK(&before.placed.places() ==
        &stations_of(*projects.find(id))->data()->payload);
  CHECK(now() == before);

  projects.rename(mov::app::LayerKey{id}, QStringLiteral("Coarse mesh"));
  projects.setPaletteSlot(0, 3);
  CHECK(now() == before);

  // The role is in no display's identity: only settingsChanged tells of it.
  projects.setModel(0, true);
  const view::PairingLayer as_run = now();
  CHECK(as_run.role == view::LayerRole::model);
  CHECK_FALSE(as_run == before);

  shift(projects, id, 0.25, 1h);
  const view::PairingLayer moved = now();
  CHECK_FALSE(moved == as_run);
  const auto* const level = moved.stations().find(core::Quantity::water_level);
  REQUIRE(level != nullptr);
  const core::TimeSeries raised =
      moved.stations().values(core::StationIndex{0}, *level);
  const core::TimeSeries read =
      stations_of(*projects.find(id))
          ->data()
          ->table->series(core::StationIndex{0}, core::ColumnIndex{0});
  CHECK(raised.times().front() == read.times().front() + 1h);
  CHECK(mov::test::must(raised.samples().front().value()) ==
        Approx(mov::test::must(read.samples().front().value()) + 0.25));
}

TEST_CASE("the row tells a shift in the display units",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto id = add_run(projects, QStringLiteral("run"));
  const Told told{projects};
  shift(projects, id, 0.3048);
  CHECK(told.settings == std::vector{id});
  CHECK(role(projects, 0, R::ShiftRole) == QStringLiteral("+0.305 m"));
  projects.set_units(core::UnitSystem::english);
  CHECK(role(projects, 0, R::ShiftRole) == QStringLiteral("+1 ft"));
  shift(projects, id, 0.3048);  // the same
  CHECK(told.settings.size() == 1);
}

TEST_CASE("stations at one place stand in rings", "[app][project_layers]") {
  ProjectLayerListModel projects;
  const auto a = add_run(projects, QStringLiteral("a"));
  CHECK(projects.rings(a).empty());
  const auto b = add_run(projects, QStringLiteral("b"));
  const auto step = [&](view::LayerId layer) {
    return mov::test::must(view::ring_of(projects.rings(layer), 0).step)
        .index();
  };
  // Each later layer goes round those before it.
  CHECK(step(a) == 0);
  CHECK(step(b) == 1);
  CHECK(view::ring_of(projects.rings(a), 0).widest.index() == 1);
  Told told{projects};
  // The map is told of the two in the next turn.
  REQUIRE(mov::test::drive_until([&] { return told.sources == 1; }, 5s));
  told.sources = 0;
  SECTION("hiding one leaves the other alone, and rewrites the points") {
    projects.setShown(1, false);
    CHECK(projects.rings(a).empty());
    CHECK(mov::test::drive_until([&] { return told.sources == 1; }, 5s));
  }
  SECTION("removing one leaves the other alone") {
    projects.remove(0);
    CHECK(projects.rings(b).empty());
    CHECK(projects.rings(a).empty());  // no such layer
  }
  SECTION("a color or a shift moves no ring") {
    projects.setPaletteSlot(0, 4);
    shift(projects, a, 1.0);
    CHECK_FALSE(mov::test::drive_until([&] { return told.sources > 0; }, 50ms));
  }
}

TEST_CASE("a row says how many of its stations lie under later layers",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  // What a row says at the moment it is there, not after.
  QStringList at_insert;
  QObject::connect(&projects, &ProjectLayerListModel::rowsInserted, &projects,
                   [&](const QModelIndex&, int first) {
                     at_insert
                         << role(projects, first, R::CoveredRole).toString();
                   });
  for (const auto* const name : {"a", "b", "c"}) {
    add_run(projects, QString::fromLatin1(name));
  }
  CHECK(role(projects, 0, R::CoveredRole).toString().isEmpty());
  add_run(projects, QStringLiteral("d"));
  CHECK(role(projects, 0, R::CoveredRole) ==
        QStringLiteral("2 of 2 stations lie under later layers"));
  CHECK(role(projects, 0, R::SpokenRole)
            .toString()
            .endsWith(QStringLiteral(", 2 of 2 stations lie under later "
                                     "layers")));
  CHECK(role(projects, 3, R::CoveredRole).toString().isEmpty());
  CHECK(at_insert == QStringList(4, QString{}));
  // The rows that go tell it too.
  projects.setShown(2, false);
  CHECK(role(projects, 0, R::CoveredRole).toString().isEmpty());
  projects.setShown(2, true);
  projects.remove(1);
  CHECK(role(projects, 0, R::CoveredRole).toString().isEmpty());
}

TEST_CASE("only settings that fit the file make a layer",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  add_run(projects, QStringLiteral("run"));
  const mov::app::StationLayer& layer = *stations_of(projects.layers()[0]);
  CHECK(layer.id() == projects.layers()[0].id);
  const auto refused = mov::app::StationLayer::make(
      layer.data(), view::LayerRole::model, layer.set().color,
      view::LineStyle::solid, {});
  REQUIRE_FALSE(refused);
  CHECK(refused.error().fault == core::SettingsFault::column_count);
  const Told told{projects};
  const core::SeriesSettings before = layer.set().series;
  CHECK_FALSE(projects.set_series(layer.id(), {}));
  CHECK(layer.set().series == before);
  CHECK(told.settings.empty());
}

TEST_CASE("a layer of marks is a row without stations",
          "[app][project_layers]") {
  ProjectLayerListModel projects;
  add_run(projects, QStringLiteral("run"));
  const auto id =
      mov::test::app::add_marks(projects, QStringLiteral("marks.csv"), {});
  CHECK(role(projects, 1, R::HasStationsRole) == false);
  CHECK(role(projects, 0, R::HasStationsRole) == true);
  CHECK(role(projects, 1, R::DetailRole) == QStringLiteral("0 marks"));
  CHECK(role(projects, 1, R::CanZoomRole) == false);
  CHECK(color(projects, 1) == mov::app::LayerColor{});
  CHECK(projects.mapLayers().size() == 1);
  CHECK(projects.station({.layer = id, .station = 0}) == nullptr);
  CHECK(mov::app::pairing_layer(projects.layers()[1]) == std::nullopt);
  const Told told{projects};
  projects.setPaletteSlot(1, 3);
  projects.setModel(1, true);
  projects.setLineStyle(1, 1);
  CHECK(told.layers == 0);
  CHECK(told.settings.empty());
  CHECK(told.lines.empty());
  CHECK(role(projects, 1, R::LineStyleRole) == 0);
  // It takes no color of the palette.
  CHECK(projects.next_color() == view::PaletteSlot::make(1));
}

// ---- Details ----

namespace {

/// The first value and the first time that Details shows, and the legend.
struct Shown {
  double value;
  core::Time time;
  QString label;
  friend bool operator==(const Shown&, const Shown&) = default;
};

[[nodiscard]] Shown shown_in(mov::test::app::DetailsRig& rig) {
  const auto* const ready = std::get_if<Ready>(&rig.details.state());
  REQUIRE(ready != nullptr);
  const view::ShownSeries& first = ready->shown->series().series.front();
  return {.value = first.plot().values().front(),
          .time = first.series().times().front(),
          .label = rig.series_role(0, mov::app::SeriesListModel::LabelRole)};
}

}  // namespace

TEST_CASE("a model's values are shown to the millimetre, and kept in full",
          "[app][project_layers][details]") {
  const double computed = GENERATE(1.934930585, 2.0 / 3.0);
  const auto [metric, feet] =
      computed > 1.0
          ? std::pair{QStringLiteral("1.935 m"), QStringLiteral("6.348 ft")}
          : std::pair{QStringLiteral("0.667 m"), QStringLiteral("2.187 ft")};
  CAPTURE(computed);
  mov::test::app::DetailsRig rig{mov::test::providers::answer};
  const auto id = mov::test::app::add_table(
      rig.projects,
      mov::test::app::prediction_table(core::Quantity::water_level, computed),
      QStringLiteral("run"));
  rig.select(view::ProjectStationRef{.layer = id, .station = 0});
  REQUIRE(rig.settle());
  const auto highest = [&rig] {
    const auto* const ready = std::get_if<Ready>(&rig.details.state());
    return ready != nullptr ? ready->shown->text().tiles.front().value
                            : QString{};
  };
  CHECK(highest() == metric);
  // What the exports write.
  CHECK(shown_in(rig).value == computed);
  rig.display.chooseUnits(1);
  CHECK(mov::test::drive_until([&] { return highest() == feet; }, 10s));
}

TEST_CASE("a zoomed chart of Details stays zoomed under another line style",
          "[app][project_layers][details]") {
  mov::test::app::DetailsRig rig{mov::test::providers::answer};
  const auto id = mov::test::app::add_table(
      rig.projects, mov::test::app::run_of_five_days(), QStringLiteral("run"));
  rig.select(view::ProjectStationRef{.layer = id, .station = 0});
  REQUIRE(rig.settle());
  mov::app::Chart& chart = *rig.details.chart();
  chart.zoomAt(0.5, 0.25);
  const view::Viewport zoomed = mov::test::must(chart.viewport());
  REQUIRE_FALSE(zoomed.at_full_span());
  rig.projects.setLineStyle(0, 2);
  CHECK(mov::app::pattern_of(chart.content().series()[0]) ==
        view::LinePattern::dotted);
  CHECK(mov::test::must(chart.viewport()).window() == zoomed.window());
}

TEST_CASE("Details follows the settings of its station's layer",
          "[app][details][project_layers]") {
  mov::test::app::DetailsRig rig{mov::test::providers::answer};
  const auto id = add_run(rig.projects, QStringLiteral("run.nc"));
  const auto other = add_run(rig.projects, QStringLiteral("other.nc"));
  rig.select(view::ProjectStationRef{.layer = id, .station = 0});
  REQUIRE(rig.settle());
  const Shown plain = shown_in(rig);
  CHECK(plain.value == Approx(0.5));
  const auto shows = [&](double value) {
    return mov::test::drive_until(
        [&] {
          return std::holds_alternative<Ready>(rig.details.state()) and
                 shown_in(rig).value == Approx(value);
        },
        10s);
  };

  SECTION("a shift moves the values, the times and the legend") {
    shift(rig.projects, id, 0.12, 1h);
    REQUIRE(shows(0.62));
    const Shown moved = shown_in(rig);
    CHECK(moved.time == plain.time + 1h);
    CHECK(moved.label.endsWith(QStringLiteral("raised 0.12 m, 1 h later")));
    // And back.
    shift(rig.projects, id, 0.0);
    REQUIRE(shows(0.5));
    CHECK(shown_in(rig) == plain);
  }
  SECTION("two shifts at once: the last counts") {
    shift(rig.projects, id, 1.0);
    shift(rig.projects, id, 2.0);
    REQUIRE(shows(2.5));
    shift(rig.projects, id, 3.0);
    shift(rig.projects, id, 0.0);
    REQUIRE(shows(0.5));
    CHECK(shown_in(rig) == plain);
  }
  SECTION("a hidden series stays hidden") {
    rig.details.series()->setVisible(0, false);
    shift(rig.projects, id, 0.12);
    REQUIRE(shows(0.62));
    CHECK_FALSE(rig.details.series()
                    ->data(rig.details.series()->index(0),
                           mov::app::SeriesListModel::VisibleRole)
                    .toBool());
  }
  SECTION("the settings of another layer change nothing here") {
    const auto before = std::get<Ready>(rig.details.state()).shown;
    shift(rig.projects, other, 1.0);
    CHECK_FALSE(mov::test::drive_until(
        [&] {
          const auto* const ready = std::get_if<Ready>(&rig.details.state());
          return ready == nullptr or ready->shown != before;
        },
        100ms));
  }
  SECTION("another line style is drawn at once") {
    const auto before = std::get<Ready>(rig.details.state()).shown;
    mov::app::Chart& chart = *rig.details.chart();
    rig.details.series()->setVisible(1, false);
    int states = 0;
    QObject::connect(&rig.details, &mov::app::Details::stateChanged,
                     &rig.details, [&] { ++states; });
    rig.projects.setLineStyle(0, 1);
    const auto patterns = [&] {
      return core::to_vector(chart.content().series() |
                             std::views::transform(&mov::app::pattern_of));
    };
    CHECK(patterns() == std::vector(3, view::LinePattern::long_dashes));
    CHECK(rig.series_role(0, mov::app::SeriesListModel::PatternRole) ==
          QStringLiteral("2"));
    CHECK(chart.visibility() == std::vector{true, false, true});
    // Nothing is read, derived or said again.
    CHECK(std::get<Ready>(rig.details.state()).shown == before);
    CHECK(states == 0);
    // Another layer's is not this one's.
    rig.projects.setLineStyle(1, 2);
    CHECK(patterns() == std::vector(3, view::LinePattern::long_dashes));
    // It stays when the series are made anew.
    shift(rig.projects, id, 0.12);
    REQUIRE(shows(0.62));
    CHECK(patterns() == std::vector(3, view::LinePattern::long_dashes));
  }
  SECTION("a new name and color are the header's at once") {
    int headers = 0;
    QObject::connect(&rig.details, &mov::app::Details::headerChanged,
                     &rig.details, [&] { ++headers; });
    rig.projects.rename(rig.projects.layers()[0].id,
                        QStringLiteral("Coarse mesh"));
    CHECK(headers >= 1);
    CHECK(rig.details.sourceName() == QStringLiteral("Coarse mesh"));
    rig.projects.setOwnColor(0, QStringLiteral("#102030"));
    CHECK(rig.details.sourceColor().own() == QStringLiteral("#102030"));
  }
  CHECK(rig.sent() == 0);
}
