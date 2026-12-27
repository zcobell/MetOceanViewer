// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The map's keys, Reset, the scale bar and the remembered camera on the
// real map (label gui; docs/gui-design.md §4.10, §5.6): the arrows pan a
// quarter of the view, + and - zoom, a key with Ctrl is left alone, Home
// and the Reset button fly home, a click gives the map the focus (not one
// on the search field or a panel), the keyboard focus shows a ring, the
// scale bar follows the zoom and the units, and the map opens where it
// last settled. No network: local basemaps, no catalogs.

#include <QCoreApplication>
#include <QEvent>
#include <QGeoCoordinate>
#include <QKeyEvent>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

#include "map_beside_details.hpp"
#include "maplibre_provider.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_scale.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/station.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/pointer.hpp"
#include "mov/test/qml_warnings.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/station_ref.hpp"

using namespace std::chrono_literals;

namespace {

[[nodiscard]] QString fixture_url(const char* name) {
  return QUrl::fromLocalFile(QString::fromStdString(
                                 mov::test::fixture(std::string{"ui/"} + name)
                                     .generic_string()))
      .toString();
}

/// The main window in `dir` (its settings file is dir/settings.ini) on the
/// local basemaps, its map ready, the first-run card dismissed.
class KeysRig {
 public:
  explicit KeysRig(const std::filesystem::path& dir)
      : root_{mov::app::AppServicesOptions::in_directory(dir),
              mov::ui::NoMapboxCheck{}},
        warnings_{root_.engine()} {
    const QStringList styles{fixture_url("basemap-light-style.json"),
                             fixture_url("basemap-dark-style.json"),
                             fixture_url("basemap-liberty-style.json")};
    REQUIRE(styles.size() ==
            static_cast<qsizetype>(mov::view::service_styles(
                                       mov::view::BasemapService::openfreemap)
                                       .count));
    const auto loaded = root_.load_main_window(
        QVariantMap{{QStringLiteral("openFreeMapStyles"), styles}});
    INFO((loaded ? QString{} : loaded.error()).toStdString());
    REQUIRE(loaded.has_value());
    window_ = *loaded;
    pointer_.emplace(*window_);
    REQUIRE(
        mov::test::drive_until([this] { return window_->isExposed(); }, 5s));
    root_.state().firstRun()->dismiss();
    map_view_ = window_->findChild<QQuickItem*>(QStringLiteral("mapView"));
    REQUIRE(map_view_ != nullptr);
    map_ = map_view_->property("map").value<QQuickItem*>();
    REQUIRE(map_ != nullptr);
    REQUIRE(mov::test::drive_until(
        [this] { return map_->property("mapReady").toBool(); }, 30s));
  }

  [[nodiscard]] mov::app::AppState& state() { return root_.state(); }
  [[nodiscard]] QQuickWindow& window() { return *window_; }
  [[nodiscard]] QQuickItem& map_view() { return *map_view_; }
  [[nodiscard]] QQuickItem& item(const char* name) {
    auto* const found =
        window_->findChild<QQuickItem*>(QString::fromLatin1(name));
    INFO("item " << name);
    REQUIRE(found != nullptr);
    return *found;
  }

  [[nodiscard]] QGeoCoordinate center() const {
    return map_->property("center").value<QGeoCoordinate>();
  }
  [[nodiscard]] double zoom() const {
    return map_->property("zoomLevel").toDouble();
  }
  void look_at(const QGeoCoordinate& where, double zoom_level) {
    REQUIRE(map_->setProperty("zoomLevel", zoom_level));
    REQUIRE(map_->setProperty("center", QVariant::fromValue(where)));
  }
  /// The coordinate at `point` of the map, in its pixels.
  [[nodiscard]] QGeoCoordinate coordinate_at(QPointF point) {
    QGeoCoordinate at;
    REQUIRE(QMetaObject::invokeMethod(
        map_, "toCoordinate", Q_RETURN_ARG(QGeoCoordinate, at),
        Q_ARG(QPointF, point), Q_ARG(bool, false)));
    return at;
  }
  [[nodiscard]] QPointF middle() const {
    return {map_->width() / 2, map_->height() / 2};
  }

  /// A press and release of `key`, as the platform sends them.
  void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
      QKeyEvent event{type, key, modifiers};
      QCoreApplication::sendEvent(window_, &event);
    }
  }
  [[nodiscard]] mov::test::Pointer& pointer() {
    if (not pointer_) {
      throw std::logic_error{"KeysRig::pointer: no window"};
    }
    return *pointer_;
  }

  /// Waits until the zoom glide (MapZoomer) settles on `zoom_level`.
  [[nodiscard]] bool wait_for_zoom(double zoom_level) const {
    return mov::test::drive_until(
        [&] { return std::abs(zoom() - zoom_level) < 1e-6; }, 5s);
  }
  /// Waits until the map is at `where` and `zoom_level` (the Reset's
  /// flight takes Tokens.durationLong).
  [[nodiscard]] bool wait_for_view(const QGeoCoordinate& where,
                                   double zoom_level) const {
    return mov::test::drive_until(
        [&] {
          return center().distanceTo(where) < 1.0 and
                 std::abs(zoom() - zoom_level) < 1e-6;
        },
        5s);
  }

 private:
  mov::ui::CompositionRoot root_;
  mov::test::QmlWarnings warnings_;
  QQuickWindow* window_ = nullptr;
  QQuickItem* map_view_ = nullptr;
  QQuickItem* map_ = nullptr;
  std::optional<mov::test::Pointer> pointer_;
};

const QGeoCoordinate home{34.0, -83.5};
constexpr double home_zoom = 5.1;
const QGeoCoordinate pensacola{30.4044, -87.2112};

/// The middle of `item`, in the window's pixels.
QPointF centre_of(const QQuickItem& item) {
  return item.mapToScene({item.width() / 2, item.height() / 2});
}

/// Whether the window's focus is `item` or inside it.
bool focus_within(const QQuickWindow& window, const QQuickItem& item) {
  for (const QQuickItem* at = window.activeFocusItem(); at != nullptr;
       at = at->parentItem()) {
    if (at == &item) {
      return true;
    }
  }
  return false;
}

/// The ground meters per pixel the scale bar shows: its distance over its
/// length.
double bar_meters_per_pixel(const mov::app::MapScale& scale) {
  static const QRegularExpression pattern{QStringLiteral(R"(^(\d+) (km|m)$)")};
  const auto match = pattern.match(scale.label());
  INFO(scale.label().toStdString());
  REQUIRE(match.hasMatch());
  const double unit = match.captured(2) == QStringLiteral("km") ? 1000.0 : 1.0;
  REQUIRE(scale.barWidth() > 0.0);
  return match.captured(1).toDouble() * unit / scale.barWidth();
}

}  // namespace

TEST_CASE("The map's keys pan, zoom and reset it", "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  // A first run opens on the home view.
  CHECK(rig.center().distanceTo(home) < 1.0);
  CHECK(rig.zoom() == Catch::Approx(home_zoom));
  rig.map_view().forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(rig.map_view().hasActiveFocus());
  // Keyboard focus shows the ring.
  CHECK(rig.item("mapFocusRing").isVisible());

  // The arrows: the view moves a quarter of its width or height.
  const QPointF middle = rig.middle();
  const QGeoCoordinate east =
      rig.coordinate_at({middle.x() + rig.map_view().width() / 4, middle.y()});
  rig.press(Qt::Key_Right);
  CHECK(rig.center().longitude() ==
        Catch::Approx(east.longitude()).margin(0.01));
  CHECK(rig.center().latitude() == Catch::Approx(home.latitude()).margin(0.01));
  rig.press(Qt::Key_Left);
  CHECK(rig.center().distanceTo(home) < 500.0);
  const QGeoCoordinate north =
      rig.coordinate_at({middle.x(), middle.y() - rig.map_view().height() / 4});
  rig.press(Qt::Key_Up);
  CHECK(rig.center().latitude() ==
        Catch::Approx(north.latitude()).margin(0.01));
  rig.press(Qt::Key_Down);
  CHECK(rig.center().distanceTo(home) < 500.0);

  // + (also = unshifted, and the keypad's), and -.
  rig.press(Qt::Key_Plus, Qt::ShiftModifier);
  CHECK(rig.wait_for_zoom(home_zoom + 1));
  rig.press(Qt::Key_Equal);
  CHECK(rig.wait_for_zoom(home_zoom + 2));
  rig.press(Qt::Key_Minus, Qt::KeypadModifier);
  CHECK(rig.wait_for_zoom(home_zoom + 1));
  // A key with Ctrl is a shortcut's: the map leaves it.
  rig.press(Qt::Key_Minus, Qt::ControlModifier);
  rig.press(Qt::Key_Right, Qt::ControlModifier);
  CHECK(rig.zoom() == Catch::Approx(home_zoom + 1));
  CHECK(rig.center().distanceTo(home) < 500.0);

  // Home flies back to the home view.
  rig.look_at(pensacola, 9);
  rig.press(Qt::Key_Home);
  CHECK(rig.wait_for_view(home, home_zoom));
}

TEST_CASE("The map's controls zoom and reset it; a click focuses the map",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  rig.pointer().click(centre_of(rig.item("zoomInButton")));
  CHECK(rig.wait_for_zoom(home_zoom + 1));
  rig.pointer().click(centre_of(rig.item("zoomOutButton")));
  rig.pointer().click(centre_of(rig.item("zoomOutButton")));
  CHECK(rig.wait_for_zoom(home_zoom - 1));

  rig.look_at(pensacola, 9);
  rig.pointer().click(centre_of(rig.item("resetViewButton")));
  CHECK(rig.wait_for_view(home, home_zoom));

  // A click on the map gives it the focus (its keys work then).
  REQUIRE_FALSE(rig.map_view().hasActiveFocus());
  rig.pointer().click(rig.map_view().mapToScene(rig.middle()));
  CHECK(rig.map_view().hasActiveFocus());
  // No ring for a click's focus, as on a control.
  CHECK(not rig.item("mapFocusRing").isVisible());
  rig.press(Qt::Key_Equal);
  CHECK(rig.wait_for_zoom(home_zoom + 1));

  // The controls keep to the corner a short Details card leaves them.
  const QQuickItem& controls = rig.item("mapControls");
  const double top = controls.mapToScene({0, 0}).y();
  CHECK(top >= rig.window().height() - 240.0);  // Tokens.detailsBottomClearance
}

// docs/chart-design.md §7.1 on the real window: a card that needs the
// corner sends the controls and the scale bar beside it, the focus with
// them; with no room there they hide and the map has the focus.
TEST_CASE("The map's controls stand beside a tall Details card",
          "[map-keys][aside]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  const mov::app::MapScale& scale = *rig.state().mapScale();
  REQUIRE(mov::test::drive_until([&scale] { return scale.shown(); }, 5s));
  const auto rect_of = [&rig](const char* name) {
    return mov::test::scene_rect(rig.item(name));
  };
  const QRectF corner = rect_of("mapControls");
  CHECK(corner.right() == rig.window().width() - 16);

  QQuickItem& zoom_in = rig.item("zoomInButton");
  zoom_in.forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(zoom_in.hasActiveFocus());
  const auto battery =
      mov::core::StationId<mov::core::provider::Coops>::make("8518750");
  REQUIRE(battery.has_value());
  rig.state().selection()->select(
      mov::view::CatalogRef<mov::core::provider::Coops>{.id = *battery});
  const mov::test::HeldHeight held{rig.item("detailsFrame"),
                                   mov::test::two_pane_card};
  const auto beside_the_card = [&] {
    const QRectF card = rect_of("detailsFrame");
    const QRectF controls = rect_of("mapControls");
    const QRectF bar = rect_of("scaleBar");
    CHECK(controls.right() == card.left() - 12);
    CHECK(bar.right() == controls.left() - 12);
    CHECK(controls.bottom() == bar.bottom());
    CHECK(controls.bottom() < rect_of("attribution").top());
    CHECK(card.bottom() < rect_of("attribution").top());
    CHECK(rig.item("mapControls").isVisible());
    CHECK(rig.item("scaleBar").isVisible());
  };
  beside_the_card();
  CHECK(rect_of("detailsFrame").height() == mov::test::two_pane_card);
  // The focus stays on the button that moved, and works.
  CHECK(zoom_in.hasActiveFocus());
  rig.press(Qt::Key_Space);
  CHECK(rig.wait_for_zoom(home_zoom + 1));

  // The least window: the card ends space2 above what the attribution
  // keeps, its height and space1 twice.
  rig.window().resize(960, 600);
  REQUIRE(mov::test::drive_until(
      [&] { return rect_of("detailsFrame").right() == 960 - 16; }, 5s));
  beside_the_card();
  CHECK(rect_of("detailsFrame").bottom() ==
        600 - rect_of("attribution").height() - 16);
  CHECK(zoom_in.hasActiveFocus());

  // The side panel takes the last room.
  rig.state().sidePanel()->setOpen(true);
  REQUIRE(mov::test::drive_until(
      [&] { return not rig.item("mapControls").isVisible(); }, 5s));
  CHECK_FALSE(rig.item("scaleBar").isVisible());
  CHECK(rig.map_view().hasActiveFocus());
  // The keyboard had it: the ring shows where it went.
  CHECK(rig.item("mapFocusRing").isVisible());
  // Details closed: back in the corner.
  rig.state().selection()->clear();
  CHECK(rig.item("mapControls").isVisible());
  CHECK(rig.item("scaleBar").isVisible());
  CHECK(rect_of("mapControls").right() == 960 - 16);
}

// The owner's macOS report: closing a station's Details with a click drew
// the map's focus ring around the whole window. A click's focus shows no
// ring, wherever it lands; a keyboard focus still does.
TEST_CASE("Closing Details with a click gives the map its focus without a ring",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  const auto battery =
      mov::core::StationId<mov::core::provider::Coops>::make("8518750");
  REQUIRE(battery.has_value());
  rig.state().selection()->select(
      mov::view::CatalogRef<mov::core::provider::Coops>{.id = *battery});
  const QQuickItem& frame = rig.item("detailsFrame");
  REQUIRE(mov::test::drive_until([&] { return frame.isVisible(); }, 5s));
  rig.pointer().click(centre_of(rig.item("detailsCloseButton")));
  REQUIRE(mov::test::drive_until([&] { return not frame.isVisible(); }, 5s));
  CHECK(rig.map_view().hasActiveFocus());
  CHECK(not rig.item("mapFocusRing").isVisible());

  // The keyboard's focus shows it again.
  rig.item("searchField").forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(not rig.map_view().hasActiveFocus());
  rig.map_view().forceActiveFocus(Qt::TabFocusReason);
  CHECK(rig.item("mapFocusRing").isVisible());
}

// Decision 145, the owner's report from their Mac: only Details' close button
// closed it. A click on the map off the stations does too, the focus going
// where Close sends it; a drag there pans and leaves it open.
TEST_CASE("A click on empty map closes Details, as its close button does",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  const auto battery =
      mov::core::StationId<mov::core::provider::Coops>::make("8518750");
  REQUIRE(battery.has_value());
  rig.state().selection()->select(
      mov::view::CatalogRef<mov::core::provider::Coops>{.id = *battery});
  const QQuickItem& frame = rig.item("detailsFrame");
  REQUIRE(mov::test::drive_until([&] { return frame.isVisible(); }, 5s));
  rig.item("detailsCloseButton").forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(focus_within(rig.window(), frame));
  // Between the drawer and the card: no catalog, so no station anywhere.
  const QRectF card = mov::test::scene_rect(frame);
  const QRectF drawer = mov::test::scene_rect(rig.item("drawer"));
  REQUIRE(card.left() - drawer.right() > 100.0);
  const QPointF empty{(drawer.right() + card.left()) / 2, card.center().y()};

  rig.pointer().drag(empty, {40.0, 0.0});
  CHECK(rig.state().selection()->active());
  CHECK(frame.isVisible());

  rig.pointer().click(empty);
  CHECK(not rig.state().selection()->active());
  REQUIRE(mov::test::drive_until([&] { return not frame.isVisible(); }, 5s));
  CHECK(rig.map_view().hasActiveFocus());
  CHECK(not rig.item("mapFocusRing").isVisible());
}

// The owner's report: the wheel's zoom jumped. A notch glides one zoom
// level over several frames, about the point under the pointer; notches
// that come before the glide settles add to it.
TEST_CASE("The wheel zooms gliding, about the pointer", "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  rig.look_at(pensacola, 8);
  REQUIRE(rig.wait_for_zoom(8));
  auto* const map = rig.map_view().property("map").value<QQuickItem*>();
  REQUIRE(map != nullptr);

  // Off the middle, so the anchor shows.
  const QPointF at = rig.map_view().mapToScene(
      {rig.map_view().width() * 0.7, rig.map_view().height() * 0.4});
  const QGeoCoordinate under = rig.coordinate_at(map->mapFromScene(at));
  // A slower glide than the app's, so that even a slow renderer (llvmpipe
  // under the coverage build: a few frames a second) draws several frames
  // on the way; the glide's length in frames is the renderer's, not ours.
  auto* const zoomer =
      rig.window().findChild<QObject*>(QStringLiteral("mapZoomer"));
  REQUIRE(zoomer != nullptr);
  REQUIRE(zoomer->setProperty("timeConstant", 0.5));
  rig.pointer().wheel(at, 120);
  // Not there in one step: MapView's own handler zoomed at once.
  CHECK(rig.zoom() < 9 - 0.05);
  // Several frames in between.
  int between = 0;
  REQUIRE(mov::test::drive_until(
      [&] {
        const double zoom = rig.zoom();
        if (zoom > 8 + 1e-3 and zoom < 9 - 1e-3) ++between;
        return std::abs(zoom - 9) < 1e-6;
      },
      15s));
  CHECK(between >= 3);
  const QGeoCoordinate after = rig.coordinate_at(map->mapFromScene(at));
  INFO("the point under the pointer moved " << after.distanceTo(under) << " m");
  CHECK(after.distanceTo(under) < 50.0);

  // Two quick notches out: two levels.
  rig.pointer().wheel(at, -120);
  rig.pointer().wheel(at, -120);
  CHECK(mov::test::drive_until([&] { return std::abs(rig.zoom() - 7) < 1e-6; },
                               15s));
}

// MapView flings with the speed of the hand's last move, however long ago that
// was: StationMap has it lie where a hand at rest put it.
TEST_CASE("A drag of the map runs on, unless the hand came to rest",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  rig.look_at(pensacola, 8);
  REQUIRE(rig.wait_for_zoom(8));
  const QPointF from = rig.map_view().mapToScene(rig.middle());
  const QPointF by{100.0, 0.0};
  rig.pointer().hold_after_drag(from, by);
  const QGeoCoordinate held = rig.center();
  REQUIRE(held.longitude() < pensacola.longitude());

  SECTION("let go in motion") {
    rig.pointer().release(from + by);
    CHECK(mov::test::drive_until(
        [&] { return rig.center().distanceTo(held) > 1000.0; }, 5s));
  }
  SECTION("let go at rest") {
    const auto* const hand =
        rig.window().findChild<QObject*>(QStringLiteral("mapHandMoves"));
    REQUIRE(hand != nullptr);
    REQUIRE(mov::test::drive_until(
        [&] { return not hand->property("running").toBool(); }, 5s));
    rig.pointer().release(from + by);
    // Longer than a flick takes to show, twice over: none is under way.
    static_cast<void>(mov::test::drive_until([] { return false; }, 300ms));
    CHECK(rig.center().distanceTo(held) < 1.0);
    // The next one runs on again.
    rig.pointer().drag(from, by);
    const QGeoCoordinate let_go = rig.center();
    CHECK(mov::test::drive_until(
        [&] { return rig.center().distanceTo(let_go) > 1000.0; }, 5s));
  }
}

TEST_CASE("A click on the search field or a panel keeps the focus off the map",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  const QQuickItem& search = rig.item("searchField");
  rig.pointer().click(centre_of(search));
  CHECK(focus_within(rig.window(), search));
  CHECK(not rig.map_view().hasActiveFocus());
  // An arrow moves the caret, not the map.
  const QGeoCoordinate before = rig.center();
  rig.press(Qt::Key_Right);
  CHECK(rig.center().distanceTo(before) < 1.0);

  // A press on the drawer's card, in its padding.
  const QQuickItem& panel = rig.item("drawer");
  rig.pointer().click(panel.mapToScene({4, panel.height() - 4}));
  CHECK(not rig.map_view().hasActiveFocus());
  CHECK(focus_within(rig.window(), search));
}

TEST_CASE("The scale bar follows the zoom and the units", "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  const mov::app::MapScale& scale = *rig.state().mapScale();
  REQUIRE(mov::test::drive_until([&scale] { return scale.shown(); }, 5s));
  const int room = rig.item("scaleBar").property("room").toInt();
  CHECK(scale.barWidth() <= room);
  CHECK(scale.barWidth() > room / 2.5);

  // Several zooms at Pensacola: one zoom level more halves the meters a
  // pixel shows; the distance stays round. Within 3 %: the bar's row lies
  // about a degree south of the center at zoom level 8, and nearer it
  // deeper in, where a pixel spans a little more ground.
  rig.look_at(pensacola, 8);
  const double at_8 = bar_meters_per_pixel(scale);
  for (const double zoom : {9.0, 12.0, 16.0}) {
    INFO("zoom level " << zoom);
    rig.look_at(pensacola, zoom);
    CHECK(bar_meters_per_pixel(scale) ==
          Catch::Approx(at_8 / std::exp2(zoom - 8)).epsilon(0.03));
    CHECK(scale.barWidth() <= room);
    CHECK(scale.barWidth() > room / 2.5);
  }
  // Below 1 km: meters.
  rig.look_at(pensacola, 16);
  CHECK(scale.label().endsWith(QStringLiteral(" m")));

  // English units: feet here, miles at zoom 8.
  rig.state().displaySetting()->chooseUnits(1);
  CHECK(scale.label().endsWith(QStringLiteral(" ft")));
  rig.look_at(pensacola, 8);
  CHECK(scale.label().endsWith(QStringLiteral(" mi")));
}

TEST_CASE("The map opens where it last settled", "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  {
    KeysRig rig{dir.path()};
    rig.look_at(pensacola, 9);
    // Remembered once the view settles there.
    const mov::core::MercatorPoint there =
        mov::core::to_mercator(*mov::core::Location::make(
            {.lat = pensacola.latitude(), .lon = pensacola.longitude()}));
    CHECK(mov::test::drive_until(
        [&rig, &there] {
          const auto& settled = rig.state().mapCamera()->settled_view();
          return settled.has_value() and
                 std::abs(settled->view.center_x - there.x()) < 1e-6 and
                 std::abs(settled->view.center_y - there.y()) < 1e-6;
        },
        5s));
  }
  // The composition wrote the settings file as it shut down.
  KeysRig next{dir.path()};
  CHECK(next.center().distanceTo(pensacola) < 1.0);
  CHECK(next.zoom() == Catch::Approx(9.0));
  CHECK(next.state().mapCamera()->startZoomLevel() == 9.0);
}

// The owner's macOS report: a drag on the Settings dialog panned the map
// under it. Every surface laid over the map takes the press, the drag and
// the wheel in its empty parts; a drag or a wheel there leaves the camera.
TEST_CASE("A drag or a wheel on an overlay leaves the map's camera",
          "[map-keys][overlay]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state().mapCamera()->current().has_value(); }, 5s));
  const auto unmoved = [&rig](QRectF over) {
    const QGeoCoordinate centre = rig.center();
    const double zoom = rig.zoom();
    // In the surface's padding: none of its controls.
    const QPointF from{over.left() + 4, over.bottom() - 4};
    rig.pointer().drag(from, {over.width() / 2, -over.height() / 2});
    static_cast<void>(mov::test::drive_until([] { return false; }, 50ms));
    INFO("moved " << rig.center().distanceTo(centre) << " m");
    CHECK(rig.center().distanceTo(centre) < 1.0);
    rig.pointer().wheel(from, 360);
    static_cast<void>(mov::test::drive_until([] { return false; }, 50ms));
    CHECK(std::abs(rig.zoom() - zoom) < 1e-6);
  };

  SECTION("the drawer") {
    rig.state().sidePanel()->setOpen(true);
    const QQuickItem& drawer = rig.item("drawer");
    REQUIRE(mov::test::drive_until(
        [&] { return rig.item("sidePanel").isVisible(); }, 5s));
    unmoved(mov::test::scene_rect(drawer));
  }
  SECTION("Details") {
    const auto battery =
        mov::core::StationId<mov::core::provider::Coops>::make("8518750");
    REQUIRE(battery.has_value());
    rig.state().selection()->select(
        mov::view::CatalogRef<mov::core::provider::Coops>{.id = *battery});
    QQuickItem& frame = rig.item("detailsFrame");
    REQUIRE(mov::test::drive_until([&] { return frame.isVisible(); }, 5s));
    // Let the selection's flight end before measuring.
    static_cast<void>(mov::test::drive_until([] { return false; }, 1500ms));
    unmoved(mov::test::scene_rect(frame));
  }
  SECTION("the Range popover") {
    const auto battery =
        mov::core::StationId<mov::core::provider::Coops>::make("8518750");
    REQUIRE(battery.has_value());
    rig.state().selection()->select(
        mov::view::CatalogRef<mov::core::provider::Coops>{.id = *battery});
    const QQuickItem& field = rig.item("rangeField");
    REQUIRE(mov::test::drive_until([&] { return field.isVisible(); }, 5s));
    // Let the selection's flight end before measuring.
    static_cast<void>(mov::test::drive_until([] { return false; }, 1500ms));
    rig.pointer().click(
        field.mapToScene(QPointF{field.width() / 2, field.height() / 2}));
    const auto* const popover =
        field.findChild<QObject*>(QStringLiteral("rangePopover"));
    REQUIRE(popover != nullptr);
    REQUIRE(mov::test::drive_until(
        [&] { return popover->property("opened").toBool(); }, 5s));
    const auto* const content = qobject_cast<QQuickItem*>(
        popover->property("contentItem").value<QObject*>());
    REQUIRE(content != nullptr);
    unmoved(mov::test::scene_rect(*content->parentItem()));
  }
  SECTION("the search panel") {
    const QQuickItem& field = rig.item("searchField");
    rig.pointer().click(
        field.mapToScene(QPointF{field.width() / 2, field.height() / 2}));
    const QQuickItem& panel = rig.item("searchPanel");
    REQUIRE(mov::test::drive_until([&] { return panel.isVisible(); }, 5s));
    unmoved(mov::test::scene_rect(panel));
  }
  SECTION("the Settings dialog") {
    auto* const dialog =
        rig.window().findChild<QObject*>(QStringLiteral("settingsDialog"));
    REQUIRE(dialog != nullptr);
    REQUIRE(
        QMetaObject::invokeMethod(dialog, "openAt", Q_ARG(QString, QString{})));
    REQUIRE(mov::test::drive_until(
        [&] { return dialog->property("opened").toBool(); }, 5s));
    const QRectF rect{dialog->property("x").toDouble(),
                      dialog->property("y").toDouble(),
                      dialog->property("width").toDouble(),
                      dialog->property("height").toDouble()};
    unmoved(rect);
  }
}
