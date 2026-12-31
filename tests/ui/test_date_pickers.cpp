// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// What looks like a calendar in the main window opens one, by hand and by keys
// (label gui): the Range button over a station and over compared ones, the two
// date fields of its popover, "Show its days" in a compared file's row, and the
// date of a run's start in Add data. What is chosen there is what is fetched,
// or written. No network: a local basemap, and fixtures for the providers'
// answers; the clock starts on October 1, 2026.

#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <array>
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../app/project_layer_fixtures.hpp"
#include "control_checklist.hpp"
#include "maplibre_provider.hpp"
#include "mov/app/add_data.hpp"
#include "mov/app/app_services.hpp"
#include "mov/app/app_state.hpp"
#include "mov/app/appearance.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/compare_panel.hpp"
#include "mov/app/compare_set.hpp"
#include "mov/app/details.hpp"
#include "mov/app/display_setting.hpp"
#include "mov/app/first_run.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/run_options.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/station_layers.hpp"
#include "mov/core/station.hpp"
#include "mov/test/fixture.hpp"
#include "mov/test/pointer.hpp"
#include "mov/test/providers/fake_transport.hpp"
#include "mov/test/providers/provider_test_support.hpp"
#include "mov/test/providers/station_answers.hpp"
#include "mov/test/qml_warnings.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/scratch_dir.hpp"
#include "mov/ui/application.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/station_ref.hpp"
#include "station_rig.hpp"

using namespace std::chrono_literals;

namespace {

using mov::app::Details;
using mov::core::provider::Coops;
using mov::core::provider::Ndbc;
using mov::test::drive_until;
using mov::test::item_in;
using mov::test::part;
using mov::test::wait_until_closed;
using mov::test::wait_until_opened;

constexpr QSize usual{1280, 800};
constexpr QSize smallest{960, 600};

/// Two gauges with predictions.
constexpr std::string_view gauges =
    R"({"id":"8729840","name":"Pensacola","lon":-87.2112,"lat":30.4044,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}},
{"id":"8735180","name":"Dauphin Island","lon":-88.075,"lat":30.25,"coops":{"observed":["six_minute"],"predictions":"any_interval","datums_offered":["MLLW"]}})";

/// Whose Range button.
enum class Bar : std::uint8_t { station, compare };

/// The first in `item`'s visual tree that `wanted` holds for; null without one.
template <typename Wanted>
[[nodiscard]] QQuickItem* first_where(QQuickItem& item, const Wanted& wanted) {
  if (wanted(item)) {
    return &item;
  }
  for (QQuickItem* const child : item.childItems()) {
    if (QQuickItem* const found = first_where(*child, wanted)) {
      return found;
    }
  }
  return nullptr;
}

[[nodiscard]] std::string text_of(const QObject& item) {
  return item.property("text").toString().toStdString();
}

/// A Range button and what it opens.
struct RangePicker {
  QQuickItem* field;
  QObject* popover;

  /// What is `name` in the popover.
  [[nodiscard]] QQuickItem& in_popover(const char* name) const {
    return *item_in(*part(*popover, "contentItem"), name);
  }
  [[nodiscard]] std::string text() const { return text_of(*field); }
};

/// The main window as it starts, in UTC, with two gauges, of which Pensacola
/// is selected and shows its last three days.
class Window {
 public:
  explicit Window(QSize size = usual)
      : root_{options(), mov::ui::NoMapboxCheck{}}, warnings_{root_.engine()} {
    const QString style =
        QUrl::fromLocalFile(QString::fromStdString(
                                mov::test::fixture("ui/background-style.json")
                                    .generic_string()))
            .toString();
    const auto styles = static_cast<qsizetype>(
        mov::view::service_styles(mov::view::BasemapService::openfreemap)
            .count);
    const auto loaded = root_.load_main_window(QVariantMap{
        // Parentheses: braces would make a list of these two values.
        {QStringLiteral("openFreeMapStyles"), QStringList(styles, style)},
        {QStringLiteral("motion"), false}});
    INFO((loaded ? QString{} : loaded.error()).toStdString());
    REQUIRE(loaded.has_value());
    window_ = *loaded;
    window_->resize(size);
    REQUIRE(drive_until(
        [&] { return window_->isExposed() and window_->size() == size; }, 5s));
    pointer_ = std::make_unique<mov::test::Pointer>(*window_);
    state().firstRun()->dismiss();
    state().displaySetting()->chooseQuickZone(1);
    state().stationLayers()->install<Coops>(
        mov::test::four_coops_layer(gauges));
    select(gauge("8729840"));
  }

  [[nodiscard]] mov::app::AppState& state() { return root_.state(); }
  [[nodiscard]] QQuickWindow& window() { return *window_; }

  [[nodiscard]] static mov::view::StationRef gauge(const char* id) {
    return mov::view::CatalogRef<Coops>{
        .id = mov::test::providers::station<Coops>(id)};
  }
  /// The first station of a file of July 1, 2015.
  [[nodiscard]] mov::view::StationRef file() {
    return mov::view::ProjectStationRef{
        .layer = mov::test::app::add_project(*state().projectLayers(),
                                             "io/imeds/msl_small.imeds",
                                             QStringLiteral("small.imeds")),
        .station = 0};
  }
  void select(const mov::view::StationRef& station) {
    state().selection()->select(station);
    settle();
  }
  /// Compares Pensacola with Dauphin Island.
  void compare_two() {
    for (const char* const id : {"8729840", "8735180"}) {
      state().compare().set().add(gauge(id));
    }
    state().comparePanel()->setComparing(true);
    wait_for_lines(2);
  }
  void wait_for_lines(std::size_t count) {
    REQUIRE(drive_until(
        [&] {
          return state().comparePanel()->chart()->content().series().size() ==
                 count;
        },
        30s));
    lay_out();
  }
  /// Waits for the data of the station that is selected.
  void settle() {
    static_cast<void>(drive_until([] { return false; }, 20ms));
    REQUIRE(drive_until(
        [&] { return state().details()->kind() == Details::Kind::Ready; },
        30s));
    lay_out();
  }
  /// Places every item now: a layout does so only as the next frame is made.
  void lay_out() { REQUIRE(not window_->grabWindow().isNull()); }

  template <typename Found = QQuickItem>
  [[nodiscard]] Found& named(const char* name) {
    auto* const found = window_->findChild<Found*>(QString::fromLatin1(name));
    INFO(name);
    REQUIRE(found != nullptr);
    return *found;
  }
  /// The Range button that is in sight.
  [[nodiscard]] RangePicker range() {
    const bool comparing = state().comparePanel()->comparing();
    QQuickItem& field =
        *item_in(named(comparing ? "compareBar" : "queryBar"), "rangeField");
    REQUIRE(field.isVisible());
    auto* const popover =
        field.findChild<QObject*>(QStringLiteral("rangePopover"));
    REQUIRE(popover != nullptr);
    return {.field = &field, .popover = popover};
  }

  /// Clicks `item` at `from_left` of its width, in the middle of its height.
  void click(const QQuickItem& item, double from_left) {
    REQUIRE(item.isVisible());
    const QPointF at = item.mapToScene({from_left, item.height() / 2});
    REQUIRE(window_->contentItem()->contains(at));
    pointer_->click(at);
  }
  void click(const QQuickItem& item) { click(item, item.width() / 2); }
  void click_times(const QQuickItem& item, int times) {
    for (int i = 0; i < times; ++i) {
      click(item);
    }
  }
  /// On the map, away from every card.
  void click_map() {
    pointer_->click(QPointF{window_->width() * 0.25, window_->height() * 0.6});
  }
  void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
             const QString& text = {}) {
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
      QKeyEvent event{type, key, modifiers, text};
      QCoreApplication::sendEvent(window_, &event);
    }
  }
  /// Types `text` in place of what the field with the focus holds.
  void retype(const QString& text) {
    press(Qt::Key_A, Qt::ControlModifier);
    std::ranges::for_each(text, [this](QChar c) {
      press(Qt::Key_unknown, Qt::NoModifier, QString{c});
    });
  }

  [[nodiscard]] std::size_t sent() const { return log_->requests.size(); }
  /// Waits until gauge `id` was asked, after the first `before` requests, for
  /// the days from `begin` to `end` ("20260910").
  [[nodiscard]] bool asked(std::size_t before, const char* id,
                           const char* begin, const char* end) const {
    const auto is_it = [&](const mov::test::providers::HttpRequest& r) {
      const QUrlQuery query{r.url};
      const auto has = [&query](const char* name, const char* value) {
        return query
            .queryItemValue(QString::fromLatin1(name), QUrl::FullyDecoded)
            .startsWith(QLatin1String{value});
      };
      return mov::test::providers::is_coops(r) and has("station", id) and
             has("begin_date", begin) and has("end_date", end);
    };
    return drive_until(
        [&] {
          return std::ranges::any_of(log_->requests | std::views::drop(before),
                                     is_it);
        },
        5s);
  }

 private:
  [[nodiscard]] mov::app::AppServicesOptions options() {
    mov::test::require_maplibre_provider();
    auto made = mov::app::AppServicesOptions::in_directory(dir_.path());
    made.clock_start = mov::test::providers::at(
        std::chrono::year{2026} / std::chrono::October / 1, 3h);
    made.transport = [this] {
      auto transport = std::make_unique<mov::test::providers::FakeTransport>(
          mov::test::providers::answer);
      log_ = transport->log();
      return transport;
    };
    return made;
  }

  mov::test::ScratchDir dir_;
  std::shared_ptr<mov::test::providers::FakeLog> log_;
  mov::ui::CompositionRoot root_;
  mov::test::QmlWarnings warnings_;
  QQuickWindow* window_ = nullptr;
  std::unique_ptr<mov::test::Pointer> pointer_;
};

/// All of `popup`, open, is inside the window.
void check_inside(Window& rig, const QObject& popup) {
  rig.lay_out();
  const QQuickItem& face = *mov::test::face_of(popup);
  const QRectF box = face.mapRectToScene({0, 0, face.width(), face.height()});
  INFO(box.left() << ", " << box.top() << " to " << box.right() << ", "
                  << box.bottom());
  CHECK(QRectF{QPointF{0, 0}, QSizeF{rig.window().size()}}.contains(box));
}

/// Opens the popover of `range` with a click, and lays it out.
void open(Window& rig, const RangePicker& range) {
  rig.click(*range.field);
  REQUIRE(wait_until_opened(*range.popover));
  rig.lay_out();
}

/// Where a user presses a button that shows a calendar: on the picture, on the
/// text and on the arrow.
[[nodiscard]] std::array<double, 3> spots(const QQuickItem& field) {
  return {20.0, field.width() / 2, field.width() - 16.0};
}

}  // namespace

TEST_CASE("The Range button opens its calendar wherever it is pressed",
          "[date-pickers]") {
  const auto bar = GENERATE(Bar::station, Bar::compare);
  const auto size = GENERATE(usual, smallest);
  INFO((bar == Bar::station ? "station, " : "compare, ") << size.width());
  Window rig{size};
  if (bar == Bar::compare) {
    rig.compare_two();
  }
  const RangePicker range = rig.range();
  CHECK(range.text() == "Last 3 days");
  for (const double spot : spots(*range.field)) {
    INFO("at " << spot << " of " << range.field->width());
    rig.click(*range.field, spot);
    REQUIRE(wait_until_opened(*range.popover));
    check_inside(rig, *range.popover);
    // The arrows of the years leave the month its room.
    CHECK_FALSE(
        range.in_popover("calendarTitle").property("truncated").toBool());
    rig.press(Qt::Key_Escape);
    REQUIRE(wait_until_closed(*range.popover));
  }
  // By keys: the focus came back to it.
  CHECK(range.field->hasActiveFocus());
  rig.press(Qt::Key_Space);
  CHECK(wait_until_opened(*range.popover));
}

TEST_CASE("The range chosen on the calendar is the one fetched",
          "[date-pickers]") {
  const auto bar = GENERATE(Bar::station, Bar::compare);
  INFO((bar == Bar::station ? "station" : "compare"));
  Window rig;
  if (bar == Bar::compare) {
    rig.compare_two();
  }
  const auto asked = [&](std::size_t before, const char* begin,
                         const char* end) {
    return rig.asked(before, "8729840", begin, end) and
           (bar == Bar::station or rig.asked(before, "8735180", begin, end));
  };
  const RangePicker range = rig.range();
  open(rig, range);
  const std::size_t before = rig.sent();

  SECTION("a preset, at once") {
    QQuickItem* const preset = first_where(
        *part(*range.popover, "contentItem"), [](const QQuickItem& item) {
          return item.property("chosen").isValid() and
                 text_of(item) == "Last 5 days";
        });
    REQUIRE(preset != nullptr);
    rig.click(*preset);
    REQUIRE(wait_until_closed(*range.popover));
    CHECK(range.text() == "Last 5 days");
    CHECK(asked(before, "20260926", "20261001"));
  }
  SECTION("a day for each end, by month and by year") {
    rig.click_times(range.in_popover("calendarPreviousYear"), 2);
    rig.click(range.in_popover("calendarNextYear"));
    rig.click_times(range.in_popover("calendarPrevious"), 2);
    rig.click(range.in_popover("calendarNext"));
    CHECK(text_of(range.in_popover("calendarTitle")) == "September 2025");
    rig.click(range.in_popover("day10"));
    CHECK(text_of(range.in_popover("rangeFrom")) == "Sep 10, 2025 03:00");
    // Then the calendar has To's.
    rig.click(range.in_popover("day12"));
    CHECK(text_of(range.in_popover("rangeTo")) == "Sep 12, 2025 03:00");
    CHECK(rig.sent() == before);
    rig.click(range.in_popover("rangeFetch"));
    REQUIRE(wait_until_closed(*range.popover));
    CHECK(range.text() == "Sep 10 – 12, 2025");
    CHECK(asked(before, "20250910", "20250912"));
  }
  SECTION("typed, and Enter") {
    rig.click(range.in_popover("rangeFrom"));
    rig.retype(QStringLiteral("2026-08-10 00:00"));
    CHECK(text_of(range.in_popover("calendarTitle")) == "August 2026");
    rig.press(Qt::Key_Tab);
    CHECK(range.in_popover("rangeTo").hasActiveFocus());
    rig.retype(QStringLiteral("2026-08-12 12:00"));
    rig.press(Qt::Key_Return);
    REQUIRE(wait_until_closed(*range.popover));
    CHECK(range.text() == "Aug 10 – 12");
    CHECK(asked(before, "20260810", "20260812"));
  }
  SECTION("not one that was left") {
    rig.click(range.in_popover("day1"));
    const auto way = GENERATE(0, 1, 2);
    INFO("way " << way);
    if (way == 0) {
      rig.press(Qt::Key_Escape);
    } else if (way == 1) {
      rig.click_map();
    } else {
      rig.click(range.in_popover("rangeCancel"));
    }
    REQUIRE(wait_until_closed(*range.popover));
    CHECK(range.text() == "Last 3 days");
    CHECK(rig.sent() == before);
  }
}

TEST_CASE("A press at the end of a date field has the calendar edit that field",
          "[date-pickers]") {
  Window rig{GENERATE(usual, smallest)};
  const RangePicker range = rig.range();
  open(rig, range);
  const QQuickItem& from = range.in_popover("rangeFrom");
  const QQuickItem& to = range.in_popover("rangeTo");
  const auto press_at_the_end = [&rig](const QQuickItem& field) {
    rig.click(field, field.width() - 16.0);
  };
  const auto outlined = [](const QQuickItem& field) {
    return item_in(field, "dateFieldOutline")->isVisible();
  };
  CHECK(outlined(from));

  press_at_the_end(to);
  CHECK(outlined(to));
  CHECK_FALSE(outlined(from));
  CHECK(to.hasActiveFocus());
  rig.click(range.in_popover("day1"));
  CHECK(text_of(to) == "Oct 1, 2026 03:00");
  CHECK(text_of(from) == "Sep 28, 2026 03:00");

  press_at_the_end(from);
  CHECK(outlined(from));
  CHECK_FALSE(outlined(to));
  CHECK(from.hasActiveFocus());
  rig.click(range.in_popover("calendarPrevious"));
  rig.click(range.in_popover("day20"));
  CHECK(text_of(from) == "Sep 20, 2026 03:00");
}

TEST_CASE("The Range calendar's years stop at the days that have no data",
          "[date-pickers]") {
  Window rig;
  const RangePicker range = rig.range();
  const auto reason = [&range] {
    return text_of(range.in_popover("calendarReason"));
  };
  // A day there cannot be picked, and the calendar says why.
  const auto check_off = [&](const char* day, const char* why) {
    const std::string from = text_of(range.in_popover("rangeFrom"));
    rig.click(range.in_popover(day));
    CHECK(text_of(range.in_popover("rangeFrom")) == from);
    CHECK(reason() == why);
  };

  SECTION("with predictions, two years ahead") {
    open(rig, range);
    rig.click_times(range.in_popover("calendarNextYear"), 2);
    CHECK(text_of(range.in_popover("calendarTitle")) == "October 2028");
    check_off("day2", "Predictions reach 2 years ahead");
    rig.click(range.in_popover("day1"));
    CHECK(text_of(range.in_popover("rangeFrom")) == "Oct 1, 2028 03:00");
  }
  SECTION("of a buoy, today and 1970") {
    rig.select(mov::view::CatalogRef<Ndbc>{
        .id = mov::test::providers::station<Ndbc>("41002")});
    open(rig, range);
    rig.click(range.in_popover("calendarNextYear"));
    check_off("day1", "After today");
    rig.click_times(range.in_popover("calendarPreviousYear"), 58);
    CHECK(text_of(range.in_popover("calendarTitle")) == "October 1969");
    check_off("day31", "NDBC data begin in 1970");
    rig.click_times(range.in_popover("calendarNext"), 3);
    rig.click(range.in_popover("day1"));
    CHECK(text_of(range.in_popover("rangeFrom")) == "Jan 1, 1970 03:00");
  }
}

TEST_CASE("The Range button of a file's station reads the time of its data",
          "[date-pickers]") {
  const auto bar = GENERATE(Bar::station, Bar::compare);
  INFO((bar == Bar::station ? "station" : "compare"));
  Window rig;
  if (bar == Bar::station) {
    rig.select(rig.file());
  } else {
    rig.state().compare().set().add(rig.file());
    rig.state().comparePanel()->setComparing(true);
    rig.wait_for_lines(1);
  }
  const RangePicker range = rig.range();
  CHECK(range.text() == "Jul 1, 2015");
  CHECK(range.field->property("spoken").toString() ==
        QStringLiteral("Range: Jul 1, 2015 00:00 to Jul 1, 2015 00:42 UTC"));
  // It is off, and a press or a key says why.
  const QString why =
      bar == Bar::station
          ? QStringLiteral("A file's series cover their own times")
          : QStringLiteral("The data come from a file");
  CHECK(mov::test::accessible_description(*range.field) == why);
  for (const double spot : spots(*range.field)) {
    rig.click(*range.field, spot);
    CHECK_FALSE(range.popover->property("visible").toBool());
  }
  range.field->forceActiveFocus(Qt::TabFocusReason);
  rig.press(Qt::Key_Space);
  CHECK_FALSE(range.popover->property("visible").toBool());

  // With a gauge the range is what was asked for.
  if (bar == Bar::station) {
    rig.select(Window::gauge("8735180"));
    CHECK(rig.range().text() == "Last 3 days");
    return;
  }
  rig.state().compare().set().add(Window::gauge("8735180"));
  rig.wait_for_lines(1);
  REQUIRE(drive_until([&] { return range.text() == "Last 3 days"; }, 5s));
  // "Show its days" takes the range there.
  QQuickItem& show = *item_in(rig.named("compareMembers"), "compareAction");
  REQUIRE(drive_until([&] { return show.isVisible(); }, 30s));
  rig.lay_out();
  const std::size_t before = rig.sent();
  rig.click(show);
  CHECK(range.text() == "Jul 1, 2015");
  CHECK(rig.asked(before, "8735180", "20150701", "20150701"));
}

namespace {

/// Shows the pane of an ADCIRC output in Add data, its start in sight.
QQuickItem& open_run(Window& rig) {
  rig.state().addData()->addFiles({QUrl::fromLocalFile(QString::fromStdString(
      mov::test::fixture("io/adcirc/legacy/fort.61").generic_string()))});
  REQUIRE(drive_until(
      [&] { return rig.state().addData()->pendingCount() == 0; }, 30s));
  auto& dialog = rig.named<QObject>("addDataDialog");
  REQUIRE(wait_until_opened(dialog));
  QQuickItem& date = *item_in(*part(dialog, "contentItem"), "startDate");
  date.forceActiveFocus(Qt::TabFocusReason);  // which scrolls to it
  rig.lay_out();
  return date;
}

[[nodiscard]] QObject& calendar_of(const QQuickItem& date) {
  auto* const popover =
      date.findChild<QObject*>(QStringLiteral("calendarPopover"));
  REQUIRE(popover != nullptr);
  return *popover;
}

}  // namespace

TEST_CASE("The start of a run is chosen on a calendar in the main window",
          "[date-pickers]") {
  const auto size = GENERATE(usual, smallest);
  INFO(size.width());
  Window rig{size};
  const QQuickItem& date = open_run(rig);
  const QObject& popover = calendar_of(date);
  const auto in_calendar = [&popover](const char* name) -> QQuickItem& {
    return *item_in(*part(popover, "contentItem"), name);
  };
  const mov::app::RunOptions& run = *rig.state().addData()->run();
  // On the picture.
  rig.click(date, date.width() - 16.0);
  REQUIRE(wait_until_opened(popover));
  check_inside(rig, popover);
  CHECK(text_of(in_calendar("calendarTitle")) == "October 2026");
  rig.click_times(in_calendar("calendarPreviousYear"), 22);
  rig.click(in_calendar("calendarPrevious"));
  CHECK(text_of(in_calendar("calendarTitle")) == "September 2004");

  SECTION("a day is written in the field") {
    rig.click(in_calendar("day5"));
    REQUIRE(wait_until_closed(popover));
    CHECK(run.startDate() == QStringLiteral("Sep 5, 2004"));
    CHECK(text_of(date) == "Sep 5, 2004");
  }
  SECTION("Escape closes the calendar only") {
    rig.press(Qt::Key_Escape);
    REQUIRE(wait_until_closed(popover));
    CHECK(run.startDate().isEmpty());
  }
  CHECK(mov::test::is_open(rig.named<QObject>("addDataDialog")));
}

// For review: date-pickers-<what>-<size>-<theme>.png, of the Range popover, of
// a file's station and its Range button, alone and compared, and of the start
// of a run, with its calendar and without.
TEST_CASE("Pictures of the date pickers", "[.][screenshot][date-pictures]") {
  const auto size = GENERATE(usual, smallest);
  Window rig{size};
  const auto shoot = [&](const std::string& what) {
    using Theme = mov::app::Appearance::Theme;
    for (const auto& [theme, name] :
         {std::pair{Theme::Dark, "dark"}, std::pair{Theme::Light, "light"}}) {
      rig.state().appearance()->setTheme(theme);
      static_cast<void>(drive_until([] { return false; }, 500ms));
      const QString path =
          QStringLiteral(MOV_SCREENSHOT_DIR "/date-pickers-%1-%2-%3.png")
              .arg(QString::fromStdString(what))
              .arg(size.width())
              .arg(QString::fromLatin1(name));
      CHECK(rig.window().grabWindow().save(path));
    }
  };
  const RangePicker range = rig.range();
  open(rig, range);
  rig.click(range.in_popover("calendarPrevious"));
  shoot("range");
  rig.press(Qt::Key_Escape);
  REQUIRE(wait_until_closed(*range.popover));
  const mov::view::StationRef file = rig.file();
  rig.select(file);
  shoot("file");
  rig.state().compare().set().add(file);
  rig.state().comparePanel()->setComparing(true);
  rig.wait_for_lines(1);
  shoot("file-compared");
  const QQuickItem& date = open_run(rig);
  rig.state().addData()->run()->setStartDate(QStringLiteral("Sep 5, 2004"));
  shoot("start");
  rig.click(date, date.width() - 16.0);
  REQUIRE(wait_until_opened(calendar_of(date)));
  shoot("start-calendar");
}
