// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// High-water marks in the app (docs/phase6-design.md §4): their layer's row and
// legend, the map's source of them, picking and the ring about one, the card,
// and the form that edits their classes.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "catalog_test_support.hpp"
#include "map_pointer_rig.hpp"
#include "mark_fixtures.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/map_marks.hpp"
#include "mov/app/map_pointer.hpp"
#include "mov/app/mark_breaks.hpp"
#include "mov/app/mark_card.hpp"
#include "mov/app/mark_classes_form.hpp"
#include "mov/app/mark_legend.hpp"
#include "mov/app/mark_words.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/settings_store.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/io/geojson.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/view/layer_id.hpp"
#include "mov/view/mark_payload.hpp"
#include "mov/view/mark_ref.hpp"
#include "mov/view/settings.hpp"
#include "mov/view/station_ref.hpp"

namespace {

using namespace std::chrono_literals;
using mov::app::LayerKey;
using mov::app::MarkLegendRow;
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
[[nodiscard]] QList<MarkLegendRow> legend(const ProjectLayerListModel& layers,
                                          int row = 0) {
  return layers.data(layers.index(row), R::LegendRole)
      .value<QList<MarkLegendRow>>();
}
[[nodiscard]] QStringList ranges_of(const QList<MarkLegendRow>& rows) {
  QStringList out;
  std::ranges::transform(rows, std::back_inserter(out), &MarkLegendRow::range);
  return out;
}
[[nodiscard]] QStringList counts_of(const QList<MarkLegendRow>& rows) {
  QStringList out;
  std::ranges::transform(rows, std::back_inserter(out), &MarkLegendRow::count);
  return out;
}

/// The features of the marks' source that have property `name`.
[[nodiscard]] std::size_t features_with(const ProjectLayerListModel& layers,
                                        const QString& name) {
  const QJsonArray features =
      QJsonDocument::fromJson(layers.marksGeoJson().toUtf8())["features"]
          .toArray();
  return static_cast<std::size_t>(
      std::ranges::count_if(features, [&name](const auto& feature) {
        return feature.toObject()["properties"].toObject().contains(name);
      }));
}

/// One layer of marks with the card and the form.
struct Rig {
  explicit Rig(core::MarkUnit unit = core::MarkUnit::meter)
      : id{add_marks(layers, file, five_marks(), unit)} {}

  [[nodiscard]] view::MarkRef mark(std::uint32_t i) const {
    return {.layer = id, .mark = i};
  }
  [[nodiscard]] const core::ErrorClasses& classes() const {
    return marks_of(*layers.find(id))->payload().classes();
  }
  /// Waits until the layer has other classes than `before`.
  [[nodiscard]] bool reclassified(const core::ErrorClasses& before) const {
    return mov::test::drive_until([&] { return classes() != before; }, 10s);
  }

  ProjectLayerListModel layers;
  mov::app::SettingsStore settings{view::UserSettings{}};
  Selection selection;
  mov::test::ManualTime time{core::Time{}};
  mov::app::NotificationListModel toasts{time};
  mov::app::MarkCard card{layers, selection};
  mov::app::MarkClassesForm form{layers, settings, toasts};
  view::LayerId id;
};

}  // namespace

// ---- The row, its legend and the map's source ----

TEST_CASE("a layer of marks has a legend whose counts add up", "[app][marks]") {
  const Rig rig;
  const QList<MarkLegendRow> rows = legend(rig.layers);
  CHECK(ranges_of(rows) ==
        QStringList{
            QStringLiteral("below −1.5 m"), QStringLiteral("−1.5 to −1.0 m"),
            QStringLiteral("−1.0 to −0.5 m"), QStringLiteral("−0.5 to 0.0 m"),
            QStringLiteral("0.0 to 0.5 m"), QStringLiteral("0.5 to 1.0 m"),
            QStringLiteral("1.0 to 1.5 m"), QStringLiteral("above 1.5 m"),
            QStringLiteral("dry in the model")});
  CHECK(counts_of(rows) ==
        QStringList{"0", "0", "1", "0", "0", "2", "0", "1", "1"});
  CHECK(rows[5].spoken == QStringLiteral("0.5 to 1.0 m, 2 marks"));
  CHECK(rows[2].spoken == QStringLiteral("−1.0 to −0.5 m, 1 mark"));
  CHECK(rows[5].any);
  CHECK_FALSE(rows[0].any);
  // The look: the color's place, and larger the farther from the middle.
  CHECK(rows[0].mark_class.ramp() == 0);
  CHECK(rows[0].mark_class.steps() == 3);
  CHECK(rows[4].mark_class.steps() == 0);
  CHECK(rows[8].mark_class.dry());
  CHECK(rows[8].mark_class.ramp() == -1);
  CHECK(rig.layers.data(rig.layers.index(0), R::DetailRole) ==
        QStringLiteral("5 marks · 1 dry"));
}

TEST_CASE("other units are another legend, and no other class",
          "[app][marks]") {
  Rig rig;
  const QStringList counts = counts_of(legend(rig.layers));
  const QString source = rig.layers.marksGeoJson();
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
  CHECK(rig.layers.marksGeoJson() == source);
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
        view::MarkRef{.layer = id, .mark = 0});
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
  CHECK(rig.selection.mark() == view::MarkRef{.layer = id, .mark = 0});
  CHECK_FALSE(rig.selection.station());
  // One ring, the selection's, as wide as the mark's class says.
  CHECK_FALSE(rig.marks.hovered().shown);
  CHECK(rig.marks.selected().name == QStringLiteral("Mark 1 · +0.55 m"));
  CHECK(rig.marks.selected().geojson.contains(QStringLiteral("\"hwm_5\"")));
  CHECK(rig.marks.selected().more == 0);

  // Its label is in the display units.
  rig.projects.set_units(core::UnitSystem::english);
  CHECK(rig.marks.selected().name == QStringLiteral("Mark 1 · +1.80 ft"));

  // Hidden, it cannot be picked, and its ring goes; removed, it is let go.
  rig.projects.setShown(0, false);
  rig.pointer.hoverAt(at);
  CHECK_FALSE(rig.pointer.hovered());
  rig.projects.remove(0);
  CHECK_FALSE(rig.marks.selected().shown);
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
  QObject::connect(&rig.card, &mov::app::MarkCard::changed, &rig.card,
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
  CHECK(rig.card.markClass().ramp() == 5);
  CHECK(changes == 1);

  SECTION("in other units") {
    rig.layers.set_units(core::UnitSystem::english);
    CHECK(rig.card.observed() == QStringLiteral("9.09 ft"));
    CHECK(rig.card.range() == QStringLiteral("1.64 to 3.28 ft"));
    CHECK(rig.card.markClass().ramp() == 5);
  }
  SECTION("where the model is dry") {
    rig.selection.select(rig.mark(1));
    CHECK(rig.card.markClass().dry());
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

TEST_CASE("the legend's classes lead to their marks, one after another",
          "[app][marks][card]") {
  Rig rig;
  const QList<MarkLegendRow> rows = legend(rig.layers);
  int flights = 0;
  QObject::connect(&rig.selection, &Selection::revealRequested, &rig.selection,
                   [&flights] { ++flights; });
  const LayerKey key{rig.id};
  rig.card.showNext(key, rows[5].mark_class);
  CHECK(rig.selection.mark() == rig.mark(0));
  CHECK(flights == 1);
  rig.card.showNext(key, rows[5].mark_class);
  CHECK(rig.selection.mark() == rig.mark(3));
  // After the last the first again.
  rig.card.showNext(key, rows[5].mark_class);
  CHECK(rig.selection.mark() == rig.mark(0));
  // From the selected one on.
  rig.card.showNext(key, rows[8].mark_class);
  CHECK(rig.selection.mark() == rig.mark(1));
  // The only one of its class, and the last of all: itself.
  rig.card.showNext(key, rows[7].mark_class);
  CHECK(rig.selection.mark() == rig.mark(4));
  rig.card.showNext(key, rows[7].mark_class);
  CHECK(rig.selection.mark() == rig.mark(4));
  // A class without marks, and a layer that is not there.
  rig.card.showNext(key, rows[0].mark_class);
  CHECK(rig.selection.mark() == rig.mark(4));
  rig.card.showNext(LayerKey{}, rows[5].mark_class);
  CHECK(rig.selection.mark() == rig.mark(4));
}

// ---- The classes ----

TEST_CASE("the classes are edited in the unit of the file",
          "[app][marks][classes]") {
  Rig rig{core::MarkUnit::foot};
  CHECK_FALSE(rig.form.active());
  CHECK(rig.form.limits()->problem().isEmpty());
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
  const QList<MarkLegendRow> rows = legend(rig.layers);
  CHECK(counts_of(rows) ==
        QStringList{"0", "0", "1", "0", "1", "1", "0", "1", "1"});
  CHECK(rows[4].range == QStringLiteral("0.00 to 0.58 m"));
  // Only the one that was typed is another.
  CHECK(rig.classes().breaks()[4] == metres(0.58));
  CHECK(rig.classes().breaks()[3] == before.breaks()[3]);
  // The next layer has the defaults.
  CHECK_FALSE(rig.settings.current().preferences.mark_classes.meters);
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

TEST_CASE("classes are kept for new layers when asked, for their unit",
          "[app][marks][classes]") {
  Rig rig;
  const core::ErrorClasses before = rig.classes();
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(6, QStringLiteral("2"));
  rig.form.setForNewLayers(true);
  CHECK(rig.form.forNewLayers());
  // Not before Apply.
  CHECK_FALSE(rig.settings.current().preferences.mark_classes.meters);
  REQUIRE(rig.form.apply());
  const view::MarkClassDefaults& kept =
      rig.settings.current().preferences.mark_classes;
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
  const core::ErrorClasses before = rig.classes();
  for (const char* const top : {"2", "3", "4"}) {
    rig.form.open(LayerKey{rig.id});
    rig.form.limits()->type(6, QString::fromLatin1(top));
    REQUIRE(rig.form.apply());
  }
  // Opened meanwhile, the form has what was asked for.
  rig.form.open(LayerKey{rig.id});
  CHECK(rig.form.limits()->texts().back() == QStringLiteral("4"));
  REQUIRE(rig.reclassified(before));
  CHECK(rig.classes().breaks().back() == metres(4));
}

TEST_CASE("a layer that goes takes its edit along", "[app][marks][classes]") {
  Rig rig;
  rig.form.open(LayerKey{rig.id});
  rig.form.limits()->type(6, QStringLiteral("2"));
  REQUIRE(rig.form.apply());
  rig.layers.remove(0);
  CHECK_FALSE(rig.form.active());
  CHECK_FALSE(rig.form.apply());
  CHECK(rig.form.limits()->texts().isEmpty());
}

// ---- The words ----

TEST_CASE("errors have a sign, and a zero none", "[app][marks]") {
  const QLocale c = QLocale::c();
  constexpr auto m = core::LengthUnit::meter;
  namespace words = mov::app::mark_words;
  CHECK(words::error(c, metres(0.554), m) == QStringLiteral("+0.55 m"));
  CHECK(words::error(c, metres(-0.554), m) == QStringLiteral("−0.55 m"));
  CHECK(words::error(c, metres(0.004), m) == QStringLiteral("0.00 m"));
  CHECK(words::error(c, metres(-0.004), m) == QStringLiteral("0.00 m"));
  CHECK(words::height(c, metres(-0.4), m) == QStringLiteral("−0.40 m"));
  CHECK(words::name(c, 73) == QStringLiteral("Mark 74"));
}
