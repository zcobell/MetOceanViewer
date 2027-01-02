// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// High-water marks in the app: their layer's row and legend, the map's source
// of them, picking and the ring about one, the card, and the form that edits
// their classes.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "hwm_fixtures.hpp"
#include "map_pointer_rig.hpp"
#include "mov/app/hwm_breaks.hpp"
#include "mov/app/hwm_card.hpp"
#include "mov/app/hwm_classes_form.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_walk.hpp"
#include "mov/app/hwm_words.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/shared.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/fetch/thrown.hpp"
#include "mov/io/geojson.hpp"
#include "mov/test/must.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/class_limits.hpp"
#include "mov/view/hwm_payload.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::HwmLegendRow;
using mov::app::LayerKey;
using mov::app::ProjectLayerListModel;
using mov::app::Selection;
using mov::test::app::add_marks;
using mov::test::app::five_marks;
using mov::test::app::metres;
using mov::test::app::PointerRig;
using R = ProjectLayerListModel::Role;
namespace core = mov::core;
namespace view = mov::view;

const QString file = QStringLiteral("Ivan high-water marks");

/// The legend of row `row`.
[[nodiscard]] QList<HwmLegendRow> legend(const ProjectLayerListModel& layers,
                                         int row = 0) {
  return layers.data(layers.index(row), R::LegendRole)
      .value<QList<HwmLegendRow>>();
}
[[nodiscard]] QStringList ranges_of(const QList<HwmLegendRow>& rows) {
  QStringList out;
  std::ranges::transform(rows, std::back_inserter(out), &HwmLegendRow::range);
  return out;
}
[[nodiscard]] QStringList counts_of(const QList<HwmLegendRow>& rows) {
  QStringList out;
  std::ranges::transform(rows, std::back_inserter(out), &HwmLegendRow::count);
  return out;
}

/// The features of the marks' source that have property `name`.
[[nodiscard]] std::size_t features_with(const ProjectLayerListModel& layers,
                                        const QString& name) {
  const QJsonArray features =
      QJsonDocument::fromJson(layers.hwmGeoJson().toUtf8())["features"]
          .toArray();
  return static_cast<std::size_t>(
      std::ranges::count_if(features, [&name](const auto& feature) {
        return feature.toObject()["properties"].toObject().contains(name);
      }));
}

/// Until what the pool was given is done and its answers have come.
void let_the_pool_answer() {
  REQUIRE(mov::test::drive_until(
      [] { return QThreadPool::globalInstance()->activeThreadCount() == 0; },
      10s));
  // The answers are posted already, so this comes after them.
  QObject here;
  bool come = false;
  QMetaObject::invokeMethod(
      &here, [&come] { come = true; }, Qt::QueuedConnection);
  REQUIRE(mov::test::drive_until([&come] { return come; }, 10s));
}

/// `classes` with the highest limit at `top` meters.
[[nodiscard]] core::ErrorClasses with_top(const core::ErrorClasses& classes,
                                          double top) {
  core::ErrorClasses::Breaks breaks{};
  std::ranges::copy(classes.breaks(), breaks.begin());
  breaks.back() = metres(top);
  return core::ErrorClasses::make(breaks).value();
}

/// One layer of marks with the card and the form.
struct Rig {
  explicit Rig(core::MarkUnit unit = core::MarkUnit::meter)
      : id{add_marks(layers, file, five_marks(), unit)} {}

  [[nodiscard]] view::HwmRef mark(std::uint32_t i) const {
    return {.layer = id, .mark = i};
  }
  /// The classes the layer is shown in.
  [[nodiscard]] const core::ErrorClasses& classes() const {
    return marks_of(*layers.find(id))->payload().classes();
  }
  /// Its marks in `classes`, as the pool sorts them.
  [[nodiscard]] core::Shared<view::HwmPayload> sorted(
      const core::ErrorClasses& classes) const {
    return mov::app::sort_marks(*marks_of(*layers.find(id))->data(), classes)
        .value();
  }
  /// Waits until the layer is shown in other classes than `before`.
  [[nodiscard]] bool reclassified(const core::ErrorClasses& before) const {
    return mov::test::drive_until([&] { return classes() != before; }, 10s);
  }

  ProjectLayerListModel layers;
  mov::app::SettingsStore settings{view::UserSettings{}};
  Selection selection;
  mov::test::ManualTime time{core::Time{}};
  mov::app::NotificationListModel toasts{time};
  mov::app::HwmCard card{layers, selection};
  mov::app::HwmWalk walk{layers, selection};
  mov::app::HwmClassesForm form{layers, settings, toasts};
  view::LayerId id;
};

}  // namespace

// ---- The row, its legend and the map's source ----

TEST_CASE("a layer of marks has a legend whose counts add up", "[app][marks]") {
  const Rig rig;
  const QList<HwmLegendRow> rows = legend(rig.layers);
  CHECK(ranges_of(rows) ==
        QStringList{
            QStringLiteral("below −1.5 m"), QStringLiteral("−1.5 to −1.0 m"),
            QStringLiteral("−1.0 to −0.5 m"), QStringLiteral("−0.5 to 0.0 m"),
            QStringLiteral("0.0 to 0.5 m"), QStringLiteral("0.5 to 1.0 m"),
            QStringLiteral("1.0 to 1.5 m"), QStringLiteral("1.5 m or more"),
            QStringLiteral("dry in the model")});
  CHECK(counts_of(rows) ==
        QStringList{"0", "0", "1", "0", "0", "2", "0", "1", "1"});
  CHECK(rows[5].spoken == QStringLiteral("0.5 to 1.0 m, 2 marks"));
  CHECK(rows[2].spoken == QStringLiteral("−1.0 to −0.5 m, 1 mark"));
  CHECK(rows[5].any);
  CHECK_FALSE(rows[0].any);
  // The look: the color's place, and larger the farther from the middle.
  CHECK(rows[0].hwm_class.ramp() == 0);
  CHECK(rows[0].hwm_class.share() == 1.0);
  CHECK(rows[4].hwm_class.share() < rows[5].hwm_class.share());
  CHECK(rows[8].hwm_class.dry());
  CHECK(rows[8].hwm_class.ramp() == -1);
  CHECK(rig.layers.data(rig.layers.index(0), R::DetailRole) ==
        QStringLiteral("5 marks · 1 dry"));
}

TEST_CASE("the most frequent class has the longest bar, however many are dry",
          "[app][marks]") {
  ProjectLayerListModel layers;
  std::vector<mov::core::HighWaterMark> marks(
      60, mov::test::app::observed_mark(2.0, std::nullopt));
  marks.push_back(mov::test::app::observed_mark(2.0, 2.2));
  marks.push_back(mov::test::app::observed_mark(3.0, 3.2));
  marks.push_back(mov::test::app::observed_mark(3.0, 3.7));
  add_marks(layers, file, std::move(marks));
  const QList<HwmLegendRow> rows = legend(layers);
  CHECK(rows[4].bar_share == 1.0);
  CHECK(rows[5].bar_share == 0.5);
  CHECK(rows[0].bar_share == 0.0);
  CHECK(rows[8].bar_share == 0.0);
}

TEST_CASE("other units are another legend, and no other class",
          "[app][marks]") {
  Rig rig;
  const QStringList counts = counts_of(legend(rig.layers));
  const QString source = rig.layers.hwmGeoJson();
  int told = 0;
  QObject::connect(&rig.layers, &ProjectLayerListModel::dataChanged,
                   &rig.layers,
                   [&told](const auto&, const auto&, const QList<int>& roles) {
                     told += roles.contains(R::LegendRole) ? 1 : 0;
                   });
  rig.layers.set_units(core::UnitSystem::english);
  CHECK(told == 1);
  CHECK(ranges_of(legend(rig.layers)).front() ==
        QStringLiteral("below −4.92 ft"));
  CHECK(counts_of(legend(rig.layers)) == counts);
  CHECK(rig.layers.hwmGeoJson() == source);
}

TEST_CASE("the marks have a source of their own", "[app][marks]") {
  Rig rig;
  const mov::io::PropertyName property = view::project_property(rig.id);
  const QString layer = mov::app::to_qstring(property.view());
  REQUIRE(mov::test::drive_until(
      [&] { return features_with(rig.layers, layer) == 5; }, 10s));
  CHECK(features_with(rig.layers, QStringLiteral("hwm_dry")) == 1);
  CHECK(features_with(rig.layers, QStringLiteral("hwm_5")) == 2);
  // Not among the stations: neither their source nor their colors.
  CHECK(rig.layers.mapLayers().isEmpty());
  CHECK_FALSE(rig.layers.geoJson().contains(layer));
  // Hidden, its property goes and its features stay.
  CHECK(rig.layers.shownMarks() == QStringList{layer});
  rig.layers.setShown(0, false);
  CHECK(rig.layers.shownMarks().isEmpty());
  CHECK(features_with(rig.layers, layer) == 5);
  // Removed, they go too.
  rig.layers.remove(0);
  CHECK(mov::test::drive_until(
      [&] { return features_with(rig.layers, layer) == 0; }, 10s));
}

// ---- Picking, and the ring about a mark ----

TEST_CASE("a tap selects the mark under it", "[app][marks][pointer]") {
  PointerRig rig;
  const view::LayerId id = add_marks(rig.projects, file, five_marks());
  rig.show();
  const QPointF at = PointerRig::pixel_of(five_marks()[0].location);

  rig.pointer.hoverAt(at);
  CHECK(view::selected_mark(rig.pointer.hovered()) ==
        view::HwmRef{.layer = id, .mark = 0});
  CHECK(rig.marks.hovered().name == QStringLiteral("Mark 1 · +0.55 m"));

  // It is not compared.
  rig.pointer.tapAt(at, int{Qt::ShiftModifier});
  CHECK_FALSE(rig.selection.active());
  CHECK(std::ranges::none_of(rig.compared.members(), [](const auto& member) {
    return member.has_value();
  }));
  int taps = 0;
  QObject::connect(&rig.pointer, &mov::app::MapPointer::stationTapped,
                   &rig.pointer, [&taps] { ++taps; });
  rig.pointer.tapAt(at);
  CHECK(taps == 1);
  CHECK(rig.selection.mark() == view::HwmRef{.layer = id, .mark = 0});
  CHECK_FALSE(rig.selection.station());
  // One ring, the selection's, as wide as the mark's class says.
  CHECK_FALSE(rig.marks.hovered().shown);
  CHECK(rig.marks.selected().name == QStringLiteral("Mark 1 · +0.55 m"));
  CHECK(rig.marks.selected().geojson.contains(QStringLiteral("\"hwm_5\"")));
  CHECK(rig.marks.selected().more == 0);

  // Its label is in the display units.
  rig.projects.set_units(core::UnitSystem::english);
  CHECK(rig.marks.selected().name == QStringLiteral("Mark 1 · +1.80 ft"));

  // Hidden, it cannot be picked. It stays the selected one, with its ring, as a
  // project station does: the card still tells it. Removed, it is let go.
  rig.projects.setShown(0, false);
  rig.pointer.hoverAt(at);
  CHECK_FALSE(rig.pointer.hovered());
  CHECK(rig.marks.selected().shown);
  rig.projects.remove(0);
  CHECK_FALSE(rig.marks.selected().shown);
}

TEST_CASE("a click finds the mark that is drawn on top",
          "[app][marks][pointer]") {
  PointerRig rig;
  const core::LatLon place{.lat = 30.475, .lon = -87.17};
  const auto of = [&place](double modeled) {
    return mov::test::app::mark_at(place, modeled);
  };
  // Two at one place in one file, and the same again in a second one: the
  // source has the one on top last.
  const view::LayerId first =
      add_marks(rig.projects, file, {of(4.57), of(2.07)});
  add_marks(rig.projects, QStringLiteral("Again"), {of(3.32)});
  rig.show();
  REQUIRE(mov::test::drive_until(
      [&] { return features_with(rig.projects, QStringLiteral("hwm_5")) == 1; },
      10s));
  const QJsonArray drawn =
      QJsonDocument::fromJson(rig.projects.hwmGeoJson().toUtf8())["features"]
          .toArray();
  REQUIRE(drawn.size() == 3);
  CHECK(
      drawn.last()["properties"].toObject().contains(QStringLiteral("hwm_7")));
  const QPointF at =
      PointerRig::pixel_of(mov::test::app::mark_at(place, 0).location);
  rig.pointer.tapAt(at);
  CHECK(rig.selection.mark() == view::HwmRef{.layer = first, .mark = 0});
}

TEST_CASE("a dry mark's label says so", "[app][marks][pointer]") {
  PointerRig rig;
  add_marks(rig.projects, file, five_marks());
  rig.show();
  rig.pointer.hoverAt(PointerRig::pixel_of(five_marks()[1].location));
  CHECK(rig.marks.hovered().name == QStringLiteral("Mark 2 · dry"));
}

// ---- The card ----

TEST_CASE("the card tells the selected mark", "[app][marks][card]") {
  Rig rig;
  CHECK_FALSE(rig.card.active());
  int changes = 0;
  QObject::connect(&rig.card, &mov::app::HwmCard::changed, &rig.card,
                   [&changes] { ++changes; });
  rig.selection.select(rig.mark(0));
  CHECK(rig.card.active());
  CHECK(rig.card.title() == QStringLiteral("Mark 1 of ivan_marks.csv"));
  CHECK(rig.card.position() == QStringLiteral("30.475° N, 87.170° W"));
  CHECK(rig.card.error() == QStringLiteral("+0.55 m"));
  CHECK(rig.card.range() == QStringLiteral("0.5 to 1.0 m"));
  CHECK(rig.card.observed() == QStringLiteral("2.77 m"));
  CHECK(rig.card.modeled() == QStringLiteral("3.32 m"));
  CHECK(rig.card.ground() == QStringLiteral("0.50 m"));
  CHECK(rig.card.depth() == QStringLiteral("2.27 m"));
  CHECK(rig.card.hwmClass().ramp() == 5);
  CHECK(changes == 1);

  SECTION("where the ground is above the water") {
    auto marks = five_marks();
    marks[0].ground = metres(3);
    marks[1].ground = metres(2.774);
    const view::LayerId high = add_marks(rig.layers, file, std::move(marks));
    rig.selection.select(view::HwmRef{.layer = high, .mark = 0});
    CHECK(rig.card.ground() == QStringLiteral("3.00 m"));
    CHECK(rig.card.depth().isEmpty());
    // As high as it, as both are written.
    rig.selection.select(view::HwmRef{.layer = high, .mark = 1});
    CHECK(rig.card.depth() == QStringLiteral("0.00 m"));
  }
  SECTION("in other units") {
    rig.layers.set_units(core::UnitSystem::english);
    CHECK(rig.card.observed() == QStringLiteral("9.09 ft"));
    CHECK(rig.card.range() == QStringLiteral("1.64 to 3.28 ft"));
    CHECK(rig.card.hwmClass().ramp() == 5);
  }
  SECTION("where the model is dry") {
    rig.selection.select(rig.mark(1));
    CHECK(rig.card.hwmClass().dry());
    CHECK(rig.card.error().isEmpty());
    CHECK(rig.card.modeled().isEmpty());
    CHECK(rig.card.range() == QStringLiteral("dry in the model"));
    CHECK(rig.card.observed() == QStringLiteral("2.77 m"));
  }
  SECTION("not of a station") {
    rig.selection.select(mov::test::app::ref<mov::test::app::Ndbc>("42040"));
    CHECK_FALSE(rig.card.active());
    CHECK(rig.card.title().isEmpty());
  }
  SECTION("not once its layer has gone") {
    rig.layers.remove(0);
    CHECK_FALSE(rig.card.active());
  }
}

TEST_CASE("an error on a limit is told as the class above it has it",
          "[app][marks][card]") {
  ProjectLayerListModel layers;
  Selection selection;
  const mov::app::HwmCard card{layers, selection};
  const view::LayerId id =
      add_marks(layers, file,
                {mov::test::app::mark_at({.lat = 30, .lon = -87}, 2.77 + 1.5)});
  selection.select(view::HwmRef{.layer = id, .mark = 0});
  CHECK(card.error() == QStringLiteral("+1.50 m"));
  CHECK(card.range() == QStringLiteral("1.5 m or more"));
}

TEST_CASE("layers of one mark, and of one class", "[app][marks]") {
  ProjectLayerListModel layers;
  Selection selection;
  mov::app::HwmWalk walk{layers, selection};
  const auto low = mov::test::app::mark_at({.lat = 30, .lon = -87}, 2.8);
  SECTION("one mark") {
    const view::LayerId id = add_marks(layers, file, {low});
    CHECK(counts_of(legend(layers)) ==
          QStringList{"0", "0", "0", "0", "1", "0", "0", "0", "0"});
    CHECK(layers.data(layers.index(0), R::DetailRole) ==
          QStringLiteral("1 mark"));
    CHECK(layers.data(layers.index(0), R::CanZoomRole).toBool());
    walk.showNext(LayerKey{id}, legend(layers)[4].hwm_class);
    walk.showNext(LayerKey{id}, legend(layers)[4].hwm_class);
    CHECK(selection.mark() == view::HwmRef{.layer = id, .mark = 0});
  }
  SECTION("every mark in one class") {
    const view::LayerId id = add_marks(layers, file, {low, low, low});
    const QList<HwmLegendRow> rows = legend(layers);
    CHECK(counts_of(rows) ==
          QStringList{"0", "0", "0", "0", "3", "0", "0", "0", "0"});
    CHECK(std::ranges::count_if(rows, &HwmLegendRow::any) == 1);
    walk.showNext(LayerKey{id}, rows[8].hwm_class);
    CHECK_FALSE(selection.active());
  }
}

TEST_CASE("the legend's classes lead to their marks, one after another",
          "[app][marks][card]") {
  Rig rig;
  const QList<HwmLegendRow> rows = legend(rig.layers);
  int flights = 0;
  QObject::connect(&rig.selection, &Selection::revealRequested, &rig.selection,
                   [&flights] { ++flights; });
  const LayerKey key{rig.id};
  rig.walk.showNext(key, rows[5].hwm_class);
  CHECK(rig.selection.mark() == rig.mark(0));
  CHECK(flights == 1);
  rig.walk.showNext(key, rows[5].hwm_class);
  CHECK(rig.selection.mark() == rig.mark(3));
  // After the last the first again.
  rig.walk.showNext(key, rows[5].hwm_class);
  CHECK(rig.selection.mark() == rig.mark(0));
  // From the selected one on.
  rig.walk.showNext(key, rows[8].hwm_class);
  CHECK(rig.selection.mark() == rig.mark(1));
  // The only one of its class, and the last of all: itself.
  rig.walk.showNext(key, rows[7].hwm_class);
  CHECK(rig.selection.mark() == rig.mark(4));
  rig.walk.showNext(key, rows[7].hwm_class);
  CHECK(rig.selection.mark() == rig.mark(4));
  // A class without marks, and a layer that is not there.
  rig.walk.showNext(key, rows[0].hwm_class);
  CHECK(rig.selection.mark() == rig.mark(4));
  rig.walk.showNext(LayerKey{}, rows[5].hwm_class);
  CHECK(rig.selection.mark() == rig.mark(4));
}

// ---- The classes ----

TEST_CASE("the classes are edited in the unit of the file",
          "[app][marks][classes]") {
  Rig rig{core::MarkUnit::foot};
  CHECK_FALSE(rig.form.active());
  CHECK(rig.form.limits()->problem().isEmpty());
  CHECK_FALSE(rig.form.canApply());
  rig.form.open(LayerKey{});
  CHECK_FALSE(rig.form.active());
  rig.form.open(LayerKey{rig.id});
  REQUIRE(rig.form.active());
  CHECK(rig.form.layerName() == file);
  CHECK(rig.form.limits()->unit() == QStringLiteral("ft"));
  const core::ErrorClasses defaults =
      core::ErrorClasses::defaults(core::MarkUnit::foot);
  REQUIRE(std::cmp_equal(rig.form.limits()->texts().size(),
                         defaults.breaks().size()));
  CHECK(rig.form.limits()->problemAt() == -1);
  CHECK(rig.form.limits()->classAt(0).ramp() == 0);
  CHECK(rig.form.limits()->classAt(7).ramp() == 7);
  CHECK(rig.form.limits()->classAt(8).dry());
  CHECK(rig.form.limits()->classAt(-1).dry());
  // Applied as they are, nothing changes: not the breaks by a rounding.
  CHECK(rig.form.canApply());
  CHECK(rig.form.apply());
  CHECK(rig.classes() == defaults);
}

TEST_CASE("an edit moves the map and the legend in one turn",
          "[app][marks][classes]") {
  Rig rig;
  const core::ErrorClasses before = rig.classes();
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(4, QStringLiteral("0.58"));
  REQUIRE(rig.form.limits()->problem().isEmpty());
  // What the map had when the legend changed.
  std::optional<std::size_t> on_map;
  QObject::connect(
      &rig.layers, &ProjectLayerListModel::dataChanged, &rig.layers,
      [&](const auto&, const auto&, const QList<int>& roles) {
        if (roles.contains(R::LegendRole)) {
          on_map = features_with(rig.layers, QStringLiteral("hwm_5"));
        }
      });
  REQUIRE(rig.form.apply());
  REQUIRE(rig.reclassified(before));
  CHECK(features_with(rig.layers, QStringLiteral("hwm_4")) == 1);
  CHECK(on_map == 1);
  const QList<HwmLegendRow> rows = legend(rig.layers);
  CHECK(counts_of(rows) ==
        QStringList{"0", "0", "1", "0", "1", "1", "0", "1", "1"});
  CHECK(rows[4].range == QStringLiteral("0.00 to 0.58 m"));
  // Only the one that was typed is another.
  CHECK(rig.classes().breaks()[4] == metres(0.58));
  CHECK(rig.classes().breaks()[3] == before.breaks()[3]);
  // The next layer has the defaults.
  CHECK_FALSE(rig.settings.current().preferences.hwm_classes.meters);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("a list of breaks that does not rise is refused at its field",
          "[app][marks][classes]") {
  Rig rig;
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(2, QStringLiteral("-1.2"));
  CHECK(rig.form.limits()->problemAt() == 2);
  CHECK(rig.form.limits()->problem() ==
        QStringLiteral("This limit must be above the one before it, −1."));
  CHECK_FALSE(rig.form.canApply());
  CHECK_FALSE(rig.form.apply());
  rig.form.limits()->type(2, QStringLiteral("-0.6"));
  CHECK(rig.form.limits()->problemAt() == -1);
  // A minus sign as the form writes it.
  rig.form.limits()->type(2, QStringLiteral("−0.7"));
  CHECK(rig.form.limits()->problemAt() == -1);
  rig.form.limits()->type(6, QStringLiteral("high"));
  CHECK(rig.form.limits()->problemAt() == 6);
  CHECK(rig.form.limits()->problem() == QStringLiteral("Enter a number."));
  rig.form.limits()->type(5, QString{});
  CHECK(rig.form.limits()->problemAt() == 5);
  rig.form.limits()->type(5, QStringLiteral("1e30"));
  CHECK(rig.form.limits()->problem() == QStringLiteral("This is too large."));
  // No such field.
  const QStringList now = rig.form.limits()->texts();
  rig.form.limits()->type(-1, QStringLiteral("1"));
  rig.form.limits()->type(7, QStringLiteral("1"));
  CHECK(rig.form.limits()->texts() == now);
  // The app's own again.
  rig.form.limits()->reset();
  CHECK(rig.form.limits()->problemAt() == -1);
  CHECK(rig.form.limits()->texts().front() == QStringLiteral("−1.5"));
}

TEST_CASE("a limit above a thousand is there again when the form is reopened",
          "[app][marks][classes]") {
  // In this program's locale it is written "1,500", which no typed number may
  // be.
  REQUIRE(QLocale{}.toString(1500) == QStringLiteral("1,500"));
  Rig rig;
  const core::ErrorClasses before = rig.classes();
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(6, QStringLiteral("1500"));
  REQUIRE(rig.form.apply());
  REQUIRE(rig.reclassified(before));
  rig.form.open(LayerKey{rig.id});
  CHECK(rig.form.limits()->problem().isEmpty());
  CHECK(rig.form.canApply());
  CHECK(rig.form.limits()->texts().back() == QStringLiteral("1500"));
  CHECK(rig.form.limits()->classes() == rig.classes());
  // Nor is one that a digit is added to.
  rig.form.limits()->type(6, QStringLiteral("1500.5"));
  CHECK(rig.form.canApply());
}

TEST_CASE("a limit nobody typed keeps every digit", "[app][marks][classes]") {
  Rig rig;
  const core::ErrorClasses thirds =
      core::ErrorClasses::make({metres(-1.5), metres(-1), metres(-1.0 / 3),
                                metres(0), metres(1.0 / 3), metres(1),
                                metres(1.5)})
          .value();
  mov::app::HwmBreaks* const limits = rig.form.limits();
  limits->show(view::limits_of(thirds, core::MarkUnit::meter));
  CHECK(limits->texts()[2] == QStringLiteral("−0.333"));
  // The text of a field, typed as it stands, is no edit.
  limits->type(2, QStringLiteral("−0.333"));
  CHECK(limits->classes() == thirds);
  limits->type(6, QStringLiteral("2"));
  const core::ErrorClasses with_two = mov::test::must(limits->classes());
  CHECK(with_two.breaks()[2] == metres(-1.0 / 3));
  CHECK(with_two.breaks()[6] == metres(2));
}

TEST_CASE("classes are kept for new layers when asked, for their unit",
          "[app][marks][classes]") {
  Rig rig;
  const core::ErrorClasses before = rig.classes();
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(6, QStringLiteral("2"));
  rig.form.setForNewLayers(true);
  CHECK(rig.form.forNewLayers());
  // Not before Apply.
  CHECK_FALSE(rig.settings.current().preferences.hwm_classes.meters);
  REQUIRE(rig.form.apply());
  const view::HwmClassDefaults& kept =
      rig.settings.current().preferences.hwm_classes;
  const core::ErrorClasses of_meters = kept.for_unit(core::MarkUnit::meter);
  CHECK(of_meters.breaks().back() == metres(2));
  CHECK_FALSE(kept.feet);
  REQUIRE(rig.reclassified(before));
  CHECK(rig.classes() == kept.for_unit(core::MarkUnit::meter));
  // The next edit does not begin with it.
  rig.form.open(LayerKey{rig.id});
  CHECK_FALSE(rig.form.forNewLayers());
}

TEST_CASE("the last classes asked for are the ones a layer gets",
          "[app][marks][classes]") {
  Rig rig;
  for (const char* const top : {"2", "3", "4"}) {
    rig.form.open(LayerKey{rig.id});
    rig.form.limits()->type(6, QString::fromLatin1(top));
    REQUIRE(rig.form.apply());
  }
  // The layer has them at once, for who keeps it.
  const mov::app::HwmLayer& layer = *marks_of(*rig.layers.find(rig.id));
  CHECK(layer.classes().breaks().back() == metres(4));
  let_the_pool_answer();
  CHECK(rig.classes().breaks().back() == metres(4));
}

// The next two sort by hand: the pool may answer before apply() returns, or
// long after, and these are about the time between.
TEST_CASE("a layer is shown in the last classes it was given, however late",
          "[app][marks][classes]") {
  Rig rig;
  const core::ErrorClasses before = rig.classes();
  const std::array asked{with_top(before, 2), with_top(before, 3),
                         with_top(before, 4)};
  std::ranges::for_each(asked, [&rig](const core::ErrorClasses& classes) {
    rig.layers.set_classes(rig.id, classes);
  });
  CHECK(rig.classes() == before);
  // Opened meanwhile, the form has what was asked for.
  rig.form.open(LayerKey{rig.id});
  CHECK(rig.form.limits()->texts().back() == QStringLiteral("4"));
  rig.layers.set_payload(rig.sorted(asked[1]));
  CHECK(rig.classes() == before);
  rig.layers.set_payload(rig.sorted(asked[2]));
  CHECK(rig.classes() == asked[2]);
  rig.layers.set_payload(rig.sorted(asked[0]));
  CHECK(rig.classes() == asked[2]);
}

TEST_CASE("an edit taken back before it is shown leaves what is shown",
          "[app][marks][classes]") {
  Rig rig;
  const mov::app::HwmLayer before = *marks_of(*rig.layers.find(rig.id));
  const core::ErrorClasses other = with_top(before.classes(), 2);
  rig.layers.set_classes(rig.id, other);
  int shown = 0;
  QObject::connect(&rig.layers, &ProjectLayerListModel::layersChanged,
                   &rig.layers, [&shown] { ++shown; });
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(6, QStringLiteral("1.5"));
  REQUIRE(rig.form.apply());
  rig.layers.set_payload(rig.sorted(other));
  // Nor was anything given to the pool.
  let_the_pool_answer();
  CHECK(shown == 0);
  CHECK(rig.classes() == before.classes());
  // As a session asks whether anything changed.
  CHECK(*marks_of(*rig.layers.find(rig.id)) == before);
}

TEST_CASE("a layer that goes takes its edit along", "[app][marks][classes]") {
  const bool alone = GENERATE(true, false);  // or with all others
  CAPTURE(alone);
  Rig rig;
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(6, QStringLiteral("2"));
  REQUIRE(rig.form.apply());
  if (alone) {
    rig.layers.remove(0);
  } else {
    static_cast<void>(rig.layers.replace(mov::app::PreparedLayers{}));
  }
  CHECK_FALSE(rig.form.active());
  CHECK_FALSE(rig.form.apply());
  CHECK(rig.form.limits()->texts().isEmpty());
  // The pool's answer comes to nobody.
  int told = 0;
  QObject::connect(&rig.layers, &ProjectLayerListModel::layersChanged,
                   &rig.layers, [&told] { ++told; });
  let_the_pool_answer();
  CHECK(told == 0);
  CHECK(rig.toasts.rowCount({}) == 0);
}

TEST_CASE("an edit of one layer while others come and go",
          "[app][marks][classes]") {
  Rig rig;
  add_marks(rig.layers, QStringLiteral("Going"), five_marks());
  const core::ErrorClasses before = rig.classes();
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(6, QStringLiteral("2"));
  REQUIRE(rig.form.apply());
  // Its row is another once the pool answers, and a join is due already.
  rig.layers.remove(1);
  const view::LayerId later = add_marks(rig.layers, file, five_marks());
  REQUIRE(rig.reclassified(before));
  CHECK(rig.classes().breaks().back() == metres(2));
  CHECK(marks_of(*rig.layers.find(later))->payload().classes() == before);
  // The source has both layers, each once, in its own classes: a fifth mark at
  // +1.80 m is below 2 m.
  CHECK(features_with(rig.layers, QStringLiteral("hwm_6")) == 1);
  CHECK(features_with(rig.layers, QStringLiteral("hwm_7")) == 1);
  CHECK(features_with(rig.layers, QStringLiteral("hwm_5")) == 4);
}

TEST_CASE("the classes go to no other layer when theirs goes meanwhile",
          "[app][marks][classes]") {
  Rig rig;
  const view::LayerId other =
      add_marks(rig.layers, QStringLiteral("Other"), five_marks());
  const core::ErrorClasses before = rig.classes();
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(6, QStringLiteral("2"));
  rig.form.setForNewLayers(true);
  QObject::connect(&rig.settings, &mov::app::SettingsStore::changed,
                   &rig.layers, [&rig] { rig.layers.remove(0); });
  CHECK(rig.form.apply());
  REQUIRE(rig.layers.count() == 1);
  let_the_pool_answer();
  CHECK(marks_of(*rig.layers.find(other))->classes() == before);
  CHECK(marks_of(*rig.layers.find(other))->payload().classes() == before);
  CHECK(rig.settings.current().preferences.hwm_classes !=
        view::UserSettings{}.preferences.hwm_classes);
}

TEST_CASE("classes that could not be had are taken back, with a toast",
          "[app][marks][classes]") {
  Rig rig;
  mov::app::HwmClassesForm form{
      rig.layers, rig.settings, rig.toasts,
      [](const mov::app::HwmData&,
         const core::ErrorClasses&) noexcept -> mov::app::HwmSorted {
        return std::unexpected{mov::fetch::Thrown::out_of_memory};
      }};
  const core::ErrorClasses before = rig.classes();
  form.open(LayerKey{rig.id});
  form.limits()->type(6, QStringLiteral("2"));
  REQUIRE(form.apply());
  REQUIRE(mov::test::drive_until([&] { return rig.toasts.rowCount({}) == 1; },
                                 10s));
  CHECK(rig.classes() == before);
  CHECK(marks_of(*rig.layers.find(rig.id))->classes() == before);
  form.open(LayerKey{rig.id});
  CHECK(form.limits()->texts().back() == QStringLiteral("1.5"));
}

// ---- The words ----

TEST_CASE("errors have a sign, and a zero none", "[app][marks]") {
  const QLocale c = QLocale::c();
  constexpr auto m = core::LengthUnit::meter;
  namespace words = mov::app::hwm_words;
  CHECK(words::error(c, metres(0.554), m) == QStringLiteral("+0.55 m"));
  CHECK(words::error(c, metres(-0.554), m) == QStringLiteral("−0.55 m"));
  CHECK(words::error(c, metres(0.004), m) == QStringLiteral("0.00 m"));
  CHECK(words::error(c, metres(-0.004), m) == QStringLiteral("0.00 m"));
  CHECK(words::height(c, metres(-0.4), m) == QStringLiteral("−0.40 m"));
  CHECK(words::name(c, 73) == QStringLiteral("Mark 74"));
}
