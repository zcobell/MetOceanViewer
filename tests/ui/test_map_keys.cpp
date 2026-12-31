// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// The map's keys, Reset, the scale bar and the remembered camera on the
// real map (label gui; docs/gui-design.md §4.10, §5.6): the arrows pan a
// quarter of the view, + and - zoom, a key with Ctrl is left alone, Home
// and the Reset button fly home, a click gives the map the focus (not one
// on the search field or a panel), the keyboard focus shows a ring, the
// scale bar follows the zoom and the units, and the map opens where it
// last settled. No network: local basemaps, fixtures for the providers'
// answers.

#include <QCoreApplication>
#include <QEvent>
#include <QGeoCoordinate>
#include <QImage>
#include <QKeyEvent>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QRegularExpression>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

#include "control_checklist.hpp"
#include "map_beside_details.hpp"
#include "maplibre_provider.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/map_camera.hpp"
#include "mov/app/map_scale.hpp"
#include "mov/app/map_settings.hpp"
#include "mov/app/notification_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/side_panel_state.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/geo.hpp"
#include "mov/core/mercator.hpp"
#include "mov/core/station.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/manual_animation.hpp"
#include "mov/test/pointer.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qml_warnings.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/station_ref.hpp"
#include "station_rig.hpp"
#include "window_activation.hpp"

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
      : root_{options_in(dir), mov::ui::NoMapboxCheck{}},
        warnings_{root_.engine()} {
    const QStringList styles{fixture_url("basemap-light-style.json"),
                             fixture_url("basemap-dark-style.json"),
                             fixture_url("basemap-liberty-style.json")};
    REQUIRE(styles.size() ==
            static_cast<qsizetype>(mov::view::service_styles(
                                       mov::view::BasemapService::openfreemap)
                                       .count));
    const auto loaded = root_.load_main_window(
        QVariantMap{{QStringLiteral("openFreeMapStyles"), styles},
                    {QStringLiteral("motion"), false}});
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
  // The data providers' requests get the fixtures' answers.
  [[nodiscard]] static mov::app::AppServicesOptions options_in(
      const std::filesystem::path& dir) {
    auto options = mov::app::AppServicesOptions::in_directory(dir);
    options.transport = [] {
      return std::make_unique<mov::test::providers::FakeTransport>(
          mov::test::providers::answer);
    };
    return options;
  }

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
}

// Decision 162: the open menu is in nobody's way when a style cannot be shown.
TEST_CASE("The style menu leaves the toast about its pick in sight",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  for (const QSize size : {QSize{1280, 800}, QSize{960, 600}}) {
    INFO(size.width() << " x " << size.height());
    rig.window().resize(size);
    REQUIRE(mov::test::drive_until(
        [&] { return rig.map_view().height() == size.height(); }, 5s));
    const auto* const menu =
        rig.window().findChild<QObject*>(QStringLiteral("basemapMenu"));
    REQUIRE(menu != nullptr);
    rig.pointer().click(centre_of(rig.item("basemapButton")));
    REQUIRE(mov::test::drive_until(
        [&] { return menu->property("opened").toBool(); }, 5s));
    const auto* const rows = menu->property("background").value<QQuickItem*>();
    REQUIRE(rows != nullptr);
    // Satellite needs a token, and there is none.
    rig.state().mapSettings()->chooseIndex(
        mov::app::MapSettings::satelliteRow());
    const mov::app::NotificationListModel& toasts =
        *rig.state().notifications();
    REQUIRE(
        mov::test::drive_until([&] { return toasts.rowCount({}) == 1; }, 10s));
    CHECK(menu->property("opened").toBool());
    const QQuickItem& area = rig.item("toastArea");
    REQUIRE(mov::test::drive_until([&] { return area.height() > 0; }, 5s));
    CHECK_FALSE(
        mov::test::scene_rect(area).intersects(mov::test::scene_rect(*rows)));
    rig.press(Qt::Key_Escape);
    CHECK(mov::test::drive_until(
        [&] { return not menu->property("visible").toBool(); }, 5s));
    rig.state().mapSettings()->followTheme();
    REQUIRE(
        mov::test::drive_until([&] { return toasts.rowCount({}) == 0; }, 5s));
  }
}

namespace {

constexpr std::array map_buttons{"basemapButton", "resetViewButton",
                                 "zoomInButton", "zoomOutButton"};

/// Where the map's buttons are in the window, and what the window shows there:
/// nothing that is drawn over one leaves its picture as it was. The outermost
/// 4 px are left out: a square corner reaches past the card's round one, to the
/// map.
struct ButtonsSeen {
  std::array<QRectF, map_buttons.size()> places;
  std::array<QImage, map_buttons.size()> pictures;
};

[[nodiscard]] ButtonsSeen see_buttons(KeysRig& rig) {
  const QImage window = rig.window().grabWindow();
  REQUIRE(not window.isNull());
  const double ratio = rig.window().devicePixelRatio();
  ButtonsSeen seen;
  std::ranges::transform(map_buttons, seen.places.begin(),
                         [&rig](const char* name) {
                           return mov::test::scene_rect(rig.item(name));
                         });
  std::ranges::transform(
      seen.places, seen.pictures.begin(), [&](const QRectF& place) {
        const QRectF at = place.marginsRemoved({4, 4, 4, 4});
        return window.copy(
            QRectF{at.topLeft() * ratio, at.size() * ratio}.toAlignedRect());
      });
  return seen;
}

/// None of the buttons is hidden or disabled, and no card reaches their row.
/// The row is drawn over the Shell: a card under it shows in no picture.
void check_row_clear(KeysRig& rig) {
  CHECK(std::ranges::all_of(map_buttons, [&rig](const char* name) {
    const QQuickItem& button = rig.item(name);
    return button.isVisible() and button.isEnabled();
  }));
  const QRectF row = mov::test::scene_rect(rig.item("mapControls"));
  for (const char* const card : {"drawer", "detailsFrame", "toastArea",
                                 "firstRunCard", "scaleBar", "attribution"}) {
    INFO(card);
    const QQuickItem& item = rig.item(card);
    CHECK_FALSE(
        (item.isVisible() and mov::test::scene_rect(item).intersects(row)));
  }
  const auto* const menu =
      rig.window().findChild<QObject*>(QStringLiteral("basemapMenu"));
  REQUIRE(menu != nullptr);
  CHECK_FALSE(
      (menu->property("visible").toBool() and
       mov::test::scene_rect(*mov::test::face_of(*menu)).intersects(row)));
}

/// The buttons are as `before`, and clear of every card.
void check_buttons(KeysRig& rig, const ButtonsSeen& before) {
  const ButtonsSeen now = see_buttons(rig);
  CHECK(now.places == before.places);
  CHECK(now.pictures == before.pictures);
  check_row_clear(rig);
}

/// The welcome card, a toast and the style menu, each in turn.
void check_passing_cards(KeysRig& rig, const ButtonsSeen& before) {
  mov::app::NotificationListModel& toasts = *rig.state().notifications();
  const QQuickItem& area = rig.item("toastArea");
  // The test's own, and those of what it did before.
  const auto dismiss_toasts = [&] {
    REQUIRE(mov::test::drive_until(
        [&] {
          toasts.dismiss(0);
          return toasts.rowCount({}) == 0 and area.height() == 0;
        },
        5s));
  };
  dismiss_toasts();
  QQuickItem& shell = rig.item("shell");
  REQUIRE(shell.setProperty("firstRunCardRequested", true));
  REQUIRE(rig.item("firstRunCard").isVisible());
  check_buttons(rig, before);

  // It lifts the welcome card, which goes first.
  mov::test::IdleToasts source;
  toasts.post(mov::test::toast_with_two_actions(source));
  REQUIRE(mov::test::drive_until([&] { return area.height() > 0; }, 5s));
  check_buttons(rig, before);
  REQUIRE(shell.setProperty("firstRunCardRequested", false));
  check_buttons(rig, before);
  dismiss_toasts();

  auto* const menu =
      rig.window().findChild<QObject*>(QStringLiteral("basemapMenu"));
  REQUIRE(menu != nullptr);
  REQUIRE(QMetaObject::invokeMethod(menu, "open"));
  REQUIRE(mov::test::drive_until(
      [&] { return menu->property("opened").toBool(); }, 5s));
  // Its own button may look pressed.
  CHECK(see_buttons(rig).places == before.places);
  check_row_clear(rig);
  REQUIRE(QMetaObject::invokeMethod(menu, "close"));
  REQUIRE(mov::test::drive_until(
      [&] { return not menu->property("visible").toBool(); }, 5s));
}

void resize(KeysRig& rig, QSize size) {
  rig.window().resize(size);
  REQUIRE(mov::test::drive_until(
      [&] {
        return rig.map_view().height() == size.height() and
               rig.map_view().width() == size.width();
      },
      5s));
}

[[nodiscard]] mov::view::StationRef coops(const char* id) {
  const auto made = mov::core::StationId<mov::core::provider::Coops>::make(id);
  REQUIRE(made.has_value());
  return mov::view::CatalogRef<mov::core::provider::Coops>{.id = *made};
}

}  // namespace

// Opening Data or Details never moves, hides or covers one of the map's
// buttons, in any window.
TEST_CASE("The map's buttons stay whatever opens", "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  mov::app::SidePanelState& data = *rig.state().sidePanel();
  for (const char* const id :
       {"8729840", "8735180", "8729108", "8737048", "8729210"}) {
    rig.state().compare().set().add(coops(id));
  }
  for (const QSize size : {QSize{960, 600}, QSize{1000, 627}, QSize{1280, 800},
                           QSize{1920, 1080}}) {
    INFO(size.width() << " x " << size.height());
    resize(rig, size);
    const ButtonsSeen before = see_buttons(rig);
    CHECK(before.places.front().topLeft() ==
          QPointF{20.0, size.height() - 54.0});

    data.setOpen(true);
    check_buttons(rig, before);
    // The panel ends 8 px above the row.
    CHECK(mov::test::scene_rect(rig.item("drawer")).bottom() ==
          size.height() - 66.0);
    data.setOpen(false);
    check_buttons(rig, before);
    check_passing_cards(rig, before);

    // A station's Details, as tall as the window lets it be.
    rig.state().selection()->select(coops("8518750"));
    {
      const mov::test::HeldHeight tall{rig.item("detailsFrame"),
                                       mov::test::two_pane_card};
      check_buttons(rig, before);
      data.setOpen(true);
      check_buttons(rig, before);
    }
    // Compare with five stations, beside Data.
    rig.state().comparePanel()->setComparing(true);
    REQUIRE(rig.item("compareContent").isVisible());
    check_buttons(rig, before);

    rig.state().comparePanel()->setComparing(false);
    rig.state().selection()->clear();
    data.setOpen(false);
    check_buttons(rig, before);
  }
}

// The same in every frame on the way. The clock comes before the first window:
// hence the tag, whose cases run in a process of their own.
TEST_CASE("The map's buttons stay in every frame of the drawer's motion",
          "[chart_motion]") {
  mov::test::require_maplibre_provider();
  mov::test::ManualAnimation clock;
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  resize(rig, {960, 600});
  REQUIRE(rig.window().setProperty("motion", true));
  const auto& growth = *rig.item("drawer").property("motion").value<QObject*>();
  const ButtonsSeen before = see_buttons(rig);
  for (const bool open : {true, false}) {
    INFO((open ? "opening" : "closing"));
    rig.state().sidePanel()->setOpen(open);
    const double end = open ? 1.0 : 0.0;
    int on_the_way = 0;
    CHECK(clock.pass_until([&] {
      check_buttons(rig, before);
      const double grown = growth.property("growth").toDouble();
      on_the_way += grown > 0.0 and grown < 1.0 ? 1 : 0;
      return grown == end and growth.property("pageOpacity").toDouble() == end;
    }));
    CHECK(on_the_way >= 3);
  }
}

TEST_CASE("The map's buttons work beside the open Data panel", "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  resize(rig, {960, 600});
  rig.state().sidePanel()->setOpen(true);
  rig.look_at(pensacola, 9);
  rig.pointer().click(centre_of(rig.item("zoomInButton")));
  CHECK(rig.wait_for_zoom(10));
  rig.pointer().click(centre_of(rig.item("zoomOutButton")));
  CHECK(rig.wait_for_zoom(9));
  // Their pointer never came to the map or to the panel.
  CHECK(rig.center().distanceTo(pensacola) < 1.0);

  // Between the buttons, on the line there, and in the card's margin.
  const QRectF row = mov::test::scene_rect(rig.item("mapControls"));
  const QRectF styles = mov::test::scene_rect(rig.item("basemapButton"));
  rig.item("searchField").forceActiveFocus(Qt::OtherFocusReason);
  for (const QPointF& at : {QPointF{styles.right() + 4, row.center().y()},
                            QPointF{row.center().x(), row.bottom() - 2}}) {
    rig.pointer().click(at);
    CHECK_FALSE(rig.map_view().hasActiveFocus());
    CHECK(rig.center().distanceTo(pensacola) < 1.0);
    CHECK(rig.zoom() == Catch::Approx(9));
  }

  rig.pointer().click(centre_of(rig.item("resetViewButton")));
  CHECK(rig.wait_for_view(home, home_zoom));
  CHECK(rig.state().sidePanel()->open());
  CHECK(rig.item("sidePanel").isVisible());
}

// Its last rows, Satellite and Labels, are nearest the buttons.
TEST_CASE("The style menu over Data and beside Details, in the least window",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  resize(rig, {960, 600});
  rig.state().sidePanel()->setOpen(true);
  rig.state().selection()->select(coops("8518750"));
  auto* const menu =
      rig.window().findChild<QObject*>(QStringLiteral("basemapMenu"));
  REQUIRE(menu != nullptr);
  rig.pointer().click(centre_of(rig.item("basemapButton")));
  REQUIRE(mov::test::drive_until(
      [&] { return menu->property("opened").toBool(); }, 5s));

  const QRectF face = mov::test::scene_rect(*mov::test::face_of(*menu));
  CHECK(QRectF{0, 0, 960, 600}.contains(face));
  CHECK(face.bottom() < mov::test::scene_rect(rig.item("mapControls")).top());
  const mov::app::MapSettings& settings = *rig.state().mapSettings();
  QList<QQuickItem*> rows = mov::test::container_items(*menu);
  rows.removeIf([](const QQuickItem* row) {
    return row->inherits("QQuickMenuSeparator");
  });
  REQUIRE(rows.size() == mov::app::MapSettings::satelliteRow() + 3);
  CHECK(std::ranges::all_of(rows, [&face](const QQuickItem* row) {
    return face.contains(mov::test::scene_rect(*row));
  }));
  // Each by a click: Satellite's, the last but one, enables Labels.
  const QQuickItem* const labels = rows.takeLast();
  for (int row = 0; row < rows.size(); ++row) {
    INFO("row " << row);
    rig.pointer().click(centre_of(*rows.at(row)));
    CHECK(settings.chosenIndex() == row - 1);
  }
  rig.pointer().click(centre_of(*labels));
  CHECK_FALSE(settings.satelliteLabels());
  CHECK(menu->property("opened").toBool());
  CHECK(rig.item("sidePanel").isVisible());
}

// Between the longest card and the attribution, at the least window.
TEST_CASE("Details and the scale bar share the window's right end",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  resize(rig, {960, 600});
  const mov::app::MapScale& scale = *rig.state().mapScale();
  REQUIRE(mov::test::drive_until([&scale] { return scale.shown(); }, 5s));
  const auto rect_of = [&rig](const char* name) {
    return mov::test::scene_rect(rig.item(name));
  };
  const QRectF bar = rect_of("scaleBar");
  const QRectF attribution = rect_of("attribution");
  CHECK(bar.right() == attribution.left() - 12);
  CHECK(bar.bottom() == attribution.bottom());

  rig.state().sidePanel()->setOpen(true);
  rig.state().selection()->select(coops("8518750"));
  const mov::test::HeldHeight held{rig.item("detailsFrame"),
                                   mov::test::two_pane_card};
  CHECK(rig.item("scaleBar").isVisible());
  CHECK(rect_of("scaleBar") == bar);
  // The card ends space2 above what the attribution keeps, its height and
  // space1 twice.
  const QRectF card = rect_of("detailsFrame");
  CHECK(card.bottom() == 600 - attribution.height() - 16);
  CHECK(card.bottom() < bar.top());
  CHECK(rect_of("drawer").bottom() < bar.top());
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

// The owner's macOS report: after a click on the map, going to another
// application and back drew its focus ring around the whole window.
TEST_CASE("The focus and its ring are as they were when the user comes back",
          "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  mov::test::return_to_application(rig.window());
  rig.pointer().click(rig.map_view().mapToScene(rig.middle()));
  REQUIRE(rig.map_view().hasActiveFocus());
  mov::test::leave_application(rig.window());
  mov::test::return_to_application(rig.window());
  CHECK(rig.map_view().hasActiveFocus());
  CHECK(not rig.item("mapFocusRing").isVisible());

  rig.item("searchField").forceActiveFocus(Qt::TabFocusReason);
  rig.map_view().forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(rig.item("mapFocusRing").isVisible());
  mov::test::leave_application(rig.window());
  mov::test::return_to_application(rig.window());
  CHECK(rig.map_view().hasActiveFocus());
  CHECK(rig.item("mapFocusRing").isVisible());

  // A focus in Details stays there: it was not lost.
  const auto battery =
      mov::core::StationId<mov::core::provider::Coops>::make("8518750");
  REQUIRE(battery.has_value());
  rig.state().selection()->select(
      mov::view::CatalogRef<mov::core::provider::Coops>{.id = *battery});
  const QQuickItem& frame = rig.item("detailsFrame");
  REQUIRE(mov::test::drive_until([&] { return frame.isVisible(); }, 5s));
  QQuickItem& close = rig.item("detailsCloseButton");
  close.forceActiveFocus(Qt::TabFocusReason);
  REQUIRE(close.hasActiveFocus());
  mov::test::leave_application(rig.window());
  mov::test::return_to_application(rig.window());
  CHECK(close.hasActiveFocus());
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
// under it. Every surface laid over the map takes the press, the drag, the
// wheel and a touchpad's pinch in its empty parts, and the camera stays.
TEST_CASE("A drag, a wheel or a pinch on an overlay leaves the map's camera",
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
    rig.pointer().pinch(from, 1.5);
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
    // On the scrim beside it.
    const double zoom = rig.zoom();
    rig.pointer().pinch({4, 4}, 1.5);
    CHECK(std::abs(rig.zoom() - zoom) < 1e-6);
  }
}

namespace {

/// The card's Flickable around the Details chart.
const QQuickItem& card_scroller(const QQuickItem& chart) {
  const QQuickItem* at = chart.parentItem();
  while (at != nullptr and not at->inherits("QQuickFlickable")) {
    at = at->parentItem();
  }
  REQUIRE(at != nullptr);
  return *at;
}

/// Pensacola's Details with their chart drawn, zoomed to the middle quarter of
/// its time: there is room to pan it either way.
void open_zoomed_chart(KeysRig& rig) {
  using mov::core::provider::Coops;
  REQUIRE(mov::test::drive_until(
      [&] { return rig.state().mapCamera()->current().has_value(); }, 5s));
  rig.state().stationLayers()->install<Coops>(mov::test::four_coops_layer());
  const auto id = mov::core::StationId<Coops>::make("8729840");
  REQUIRE(id.has_value());
  rig.state().selection()->select(mov::view::CatalogRef<Coops>{.id = *id});
  REQUIRE(mov::test::drive_until(
      [&] {
        const auto* const plots = rig.window().findChild<QQuickItem*>(
            QStringLiteral("chartGestures"));
        return rig.state().details()->kind() ==
                   mov::app::Details::Kind::Ready and
               plots != nullptr and plots->width() > 0 and plots->height() > 0;
      },
      30s));
  rig.state().details()->chart()->zoomAt(0.5, 0.25);
  // Let the selection's flight end before measuring.
  static_cast<void>(mov::test::drive_until([] { return false; }, 1500ms));
}

}  // namespace

// The owner's macOS report: a drag on the chart in Details panned the map
// under it. The chart's DragHandler takes the press over from the item that
// holds it; the map's took it over from the chart's in the same event.
TEST_CASE("The pointer on a chart leaves the map's camera",
          "[map-keys][overlay]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  open_zoomed_chart(rig);
  mov::app::Chart& chart = *rig.state().details()->chart();

  const auto check_plots = [&rig, &chart](const QQuickItem& plots) {
    const QPointF from = centre_of(plots);
    const auto start = [&chart] {
      const auto viewport = chart.viewport();
      REQUIRE(viewport.has_value());
      return viewport->window().begin();
    };
    const auto map_stays = [&rig](const char* what, const auto& gesture) {
      const QGeoCoordinate centre = rig.center();
      const double zoom = rig.zoom();
      gesture();
      static_cast<void>(mov::test::drive_until([] { return false; }, 50ms));
      INFO(what << ": moved " << rig.center().distanceTo(centre) << " m");
      CHECK(rig.center().distanceTo(centre) < 1.0);
      CHECK(std::abs(rig.zoom() - zoom) < 1e-6);
    };
    // The chart goes with the hand, and comes back with it.
    map_stays("right", [&] {
      const auto before = start();
      rig.pointer().hold_after_drag(from, {90, 0});
      CHECK(start() < before);
      rig.pointer().release(from + QPointF{90, 0});
    });
    map_stays("left", [&] {
      const auto before = start();
      rig.pointer().hold_after_drag(from, {-90, 0});
      CHECK(start() > before);
      rig.pointer().release(from + QPointF{-90, 0});
    });
    map_stays("slanted", [&] { rig.pointer().drag(from, {60, 50}); });
    map_stays("sideways, then down", [&] {
      rig.pointer().hold_after_drag(from, {40, 0});
      rig.pointer().drag_to(from + QPointF{40, 30});
      rig.pointer().drag_to(from + QPointF{40, 60});
      rig.pointer().release(from + QPointF{40, 60});
    });
    map_stays("down, then sideways", [&] {
      rig.pointer().hold_after_drag(from, {0, 40});
      rig.pointer().drag_to(from + QPointF{30, 40});
      rig.pointer().drag_to(from + QPointF{60, 40});
      rig.pointer().release(from + QPointF{60, 40});
    });
    // Not the chart's: at most the card scrolls.
    static_cast<void>(mov::test::drive_until([] { return false; }, 700ms));
    const auto still = start();
    map_stays("up", [&] { rig.pointer().drag(from, {0, -60}); });
    map_stays("down", [&] { rig.pointer().drag(from, {0, 60}); });
    CHECK(start() == still);
    map_stays("the wheel", [&] { rig.pointer().wheel(from, 360); });
    map_stays("the wheel with Ctrl",
              [&] { rig.pointer().wheel(from, 120, Qt::ControlModifier); });
    map_stays("two fingers", [&] {
      rig.pointer().scroll(from, 120);
      rig.pointer().scroll(from, -120);
    });
    map_stays("a pinch", [&] { rig.pointer().pinch(from, 1.5); });
  };

  SECTION("in a card that shows it all") {
    const QQuickItem& scroller = card_scroller(rig.item("detailsChart"));
    REQUIRE_FALSE(scroller.property("interactive").toBool());
    check_plots(rig.item("chartGestures"));
  }
  SECTION("in a card that scrolls") {
    rig.window().resize(960, 600);
    const QQuickItem& scroller = card_scroller(rig.item("detailsChart"));
    REQUIRE(mov::test::drive_until(
        [&] { return scroller.property("interactive").toBool(); }, 5s));
    check_plots(rig.item("chartGestures"));
  }
  SECTION("in the expanded chart") {
    auto* const expanded =
        rig.window().findChild<QObject*>(QStringLiteral("expandedChart"));
    REQUIRE(expanded != nullptr);
    REQUIRE(QMetaObject::invokeMethod(expanded, "open"));
    const QQuickItem* plots = nullptr;
    REQUIRE(mov::test::drive_until(
        [&] {
          plots =
              expanded->findChild<QQuickItem*>(QStringLiteral("chartGestures"));
          return expanded->property("opened").toBool() and plots != nullptr and
                 plots->width() > 0 and plots->height() > 0;
        },
        5s));
    check_plots(*plots);
  }
}

// So that the cases above fail where nothing pans or pinches the map.
TEST_CASE("A drag and a pinch on the bare map move it", "[map-keys]") {
  mov::test::require_maplibre_provider();
  const mov::test::ScratchDir dir;
  KeysRig rig{dir.path()};
  const QGeoCoordinate centre = rig.center();
  rig.pointer().hold_after_drag(rig.middle(), {80, 40});
  CHECK(rig.center().distanceTo(centre) > 1000.0);
  rig.pointer().release(rig.middle() + QPointF{80, 40});
  const double zoom = rig.zoom();
  rig.pointer().pinch(rig.middle(), 1.5);
  CHECK(rig.zoom() - zoom == Catch::Approx(std::log2(1.5)));
}
