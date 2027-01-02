// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// --self-test=render (mov/ui/self_test.hpp, docs/packaging.md).

#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QIODevice>
#include <QImage>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <QtLogging>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <expected>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/zone_offsets.hpp"
#include "mov/core/meta.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/timeseries.hpp"
#include "mov/core/units.hpp"
#include "mov/ui/application.hpp"
#include "mov/ui/map_graphics.hpp"
#include "mov/ui/self_test.hpp"
#include "mov/view/basemap.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/station_ref.hpp"

namespace mov::ui {

namespace {

using namespace std::chrono_literals;

// What a check saw: a detail to print, or why it has not passed yet.
using Outcome = std::expected<std::string, std::string>;

bool report(std::ostream& out, std::string_view name, const Outcome& outcome) {
  out << (outcome ? "ok   " : "FAIL ") << name << ": "
      << (outcome ? *outcome : outcome.error()) << '\n'
      << std::flush;
  return outcome.has_value();
}

// The color of the render check's style, and how close a pixel must be.
constexpr std::string_view render_style_json = R"({
  "version": 8,
  "name": "MetOceanViewer self-test: one opaque color, no sources",
  "sources": {},
  "layers": [{"id": "background", "type": "background",
              "paint": {"background-color": "#12ab34"}}]
})";
const QColor render_colour{0x12, 0xab, 0x34};

[[nodiscard]] bool same_colour(const QColor& a, const QColor& b) {
  constexpr int tolerance = 2;
  return std::abs(a.red() - b.red()) <= tolerance and
         std::abs(a.green() - b.green()) <= tolerance and
         std::abs(a.blue() - b.blue()) <= tolerance;
}

// Whether `seen` is `color` over white, at least half of it: a line's pixel,
// which the line may cover in part.
[[nodiscard]] bool is_tint(const QColor& seen, const QColor& color) {
  const auto inked = [](const QColor& c) {
    return (3 * 255) - c.red() - c.green() - c.blue();
  };
  const double share =
      static_cast<double>(inked(seen)) / std::max(inked(color), 1);
  const auto mixed = [share](int channel) {
    return static_cast<int>(
        std::lround(255.0 - (share * static_cast<double>(255 - channel))));
  };
  return share >= 0.5 and share <= 1.05 and
         same_colour(seen, QColor{std::clamp(mixed(color.red()), 0, 255),
                                  std::clamp(mixed(color.green()), 0, 255),
                                  std::clamp(mixed(color.blue()), 0, 255)});
}

// The main window with a map of one color, from a style of its own.
class MapCheck {
 public:
  explicit MapCheck(CompositionRoot& root) {
    const QString path = style_dir_.filePath(QStringLiteral("style.json"));
    QFile style(path);
    if (not style_dir_.isValid() or not style.open(QIODevice::WriteOnly) or
        style.write(render_style_json.data(),
                    static_cast<qint64>(render_style_json.size())) < 0) {
      error_ = "cannot write a style to " + path.toStdString();
      return;
    }
    style.close();
    // The same style for every basemap, so the theme does not matter.
    const QStringList styles(
        static_cast<qsizetype>(
            view::service_styles(view::BasemapService::openfreemap).count),
        map_style_address(path));
    if (const auto loaded = root.load_main_window(
            {{QStringLiteral("openFreeMapStyles"), styles}})) {
      window_ = *loaded;
    } else {
      error_ = loaded.error().toStdString();
    }
  }

  /// What the window is drawn with (graphics_description).
  [[nodiscard]] std::string graphics() const {
    return window_ ? graphics_description(*window_).toStdString() : "no window";
  }

  /// Why the window did not load; empty if it did.
  [[nodiscard]] const std::string& error() const { return error_; }

  /// Whether a frame shows the color now. MapLibre draws it on its first
  /// frames after the map is ready, and a later re-render may blank it again
  /// (tests/ui/test_main_window.cpp), so any frame showing it will do. It looks
  /// between the top bar and a first start's welcome card, which reaches up to
  /// the window's middle.
  [[nodiscard]] Outcome outcome() const {
    const QImage frame = window_ ? window_->grabWindow() : QImage{};
    const QColor seen = frame.isNull() ? QColor{}
                                       : frame.pixelColor(frame.width() / 2,
                                                          frame.height() / 4);
    if (seen.isValid() and same_colour(seen, render_colour)) {
      return seen.name().toStdString() + " on the map";
    }
    return std::unexpected{
        "no frame showed " + render_colour.name().toStdString() + " (last " +
        (seen.isValid() ? seen.name().toStdString() : std::string{"none"}) +
        ")"};
  }

 private:
  QTemporaryDir style_dir_;
  QPointer<QQuickWindow> window_;
  std::string error_;
};

// Two hours of one level: a horizontal line across the chart.
[[nodiscard]] app::ChartContent level_line() {
  constexpr core::Time start{
      std::chrono::sys_days{std::chrono::year{2026} / 1 / 1}};
  auto series = core::TimeSeries::make(
      {start, start + 1h, start + 2h},
      std::vector(3, core::finite_or_missing(1.0)),
      core::SeriesMeta::make({.quantity = core::Quantity::water_level,
                              .label = {},
                              .unit = core::LengthUnit::meter}));
  // Neither can fail: as many increasing times as samples, and a zone made
  // for them.
  auto shown =
      std::make_shared<const view::ShownSeries>(view::ShownSeries::make(
          std::move(series).value(), view::SeriesRole::observed, 0));
  const view::SeriesColor color = shown->color();
  const auto span = core::TimeRange::make(start, start + 3h).value();
  return app::ChartContent::make(
             {.series = {{.series = std::move(shown),
                          .owner =
                              view::ProjectStationRef{.layer = view::LayerId{1},
                                                      .station = 0},
                          .color = color,
                          .label = {},
                          .starts_visible = true}},
              .zone = app::zone_offsets(QTimeZone::utc(), span),
              .span = span})
      .value();
}

// A chart's line, drawn by the application's LineLayer in a window of its own.
// The basic self-test loads the QML that draws it; that Qt Quick Shapes and the
// graphics driver then put it on the screen, only a frame can tell.
class LineCheck {
 public:
  explicit LineCheck(QQmlEngine& engine) {
    app::ChartSurface& surface = *chart_.panel();
    surface.setGeometry({.width_px = width, .pane_heights_px = {height}});
    surface.setActive(true);
    chart_.set_content(level_line(), app::Reset{});
    QQmlComponent component(&engine);
    component.setData(R"(import QtQuick
import MetOceanViewer
import MetOceanViewer.Design
Window {
    id: window
    required property ChartSurface surface
    // The one line is an observed series'.
    readonly property color lineColor: Tokens.observed
    color: "#ffffff"
    visible: true
    LineLayer {
        anchors.fill: parent
        surface: window.surface
        pane: 0
    }
}
)",
                      QUrl{});
    window_.reset(
        qobject_cast<QQuickWindow*>(component.createWithInitialProperties(
            {{QStringLiteral("width"), width},
             {QStringLiteral("height"), height},
             {QStringLiteral("surface"), QVariant::fromValue(&surface)}})));
    if (window_ == nullptr) {
      const std::string why = component.errorString().trimmed().toStdString();
      error_ = why.empty() ? "its QML made no window" : why;
    }
  }

  void close() { window_.reset(); }

  /// What was wrong with the QML; empty if nothing.
  [[nodiscard]] const std::string& error() const { return error_; }

  /// The line's color, once a frame shows it halfway across the window and
  /// nothing else there: the level is halfway up, so one unbroken run of
  /// pixels that holds the middle row.
  [[nodiscard]] Outcome outcome() const {
    const QImage frame = window_ ? window_->grabWindow() : QImage{};
    const auto pixel = [&frame](int y) {
      return frame.pixelColor(frame.width() / 2, y);
    };
    const auto blank = [&](int y) { return same_colour(pixel(y), Qt::white); };
    const auto rows = std::views::iota(0, frame.height());
    const auto first = std::ranges::find_if_not(rows, blank);
    const auto last = std::ranges::find_if(first, rows.end(), blank);
    const int middle = frame.height() / 2;
    // A window that was never painted is no line either.
    if (first == rows.end() or last == rows.end() or *first > middle or
        *last <= middle or
        std::ranges::find_if_not(last, rows.end(), blank) != rows.end()) {
      return std::unexpected{std::string{"no frame showed one level line"}};
    }
    const auto color = window_->property("lineColor").value<QColor>();
    if (const QColor seen = pixel(middle); not is_tint(seen, color)) {
      return std::unexpected{std::format("the line is {}, not {}",
                                         seen.name().toStdString(),
                                         color.name().toStdString())};
    }
    return color.name().toStdString() + " halfway up";
  }

 private:
  static constexpr int width = 200;
  static constexpr int height = 100;

  app::SteadyWallClock clock_;
  app::QtTimerSource timers_;
  app::Chart chart_{clock_, timers_};
  std::unique_ptr<QQuickWindow> window_;  // shows chart_
  std::string error_;
};

// The messages of Qt and of MapLibre, which logs through it and from threads of
// its own, while one of these lives; each still goes to the handler before. A
// Windows program without a console shows them nowhere, so a failure tells
// them.
class LogKeeper {
 public:
  LogKeeper() { shared().previous = qInstallMessageHandler(&LogKeeper::keep); }
  ~LogKeeper() { qInstallMessageHandler(shared().previous); }
  LogKeeper(const LogKeeper&) = delete;
  LogKeeper& operator=(const LogKeeper&) = delete;
  LogKeeper(LogKeeper&&) = delete;
  LogKeeper& operator=(LogKeeper&&) = delete;

  [[nodiscard]] static std::vector<std::string> lines() {
    const std::scoped_lock lock(shared().mutex);
    return shared().lines;
  }

 private:
  // Qt's handler is a plain function.
  struct Shared {
    std::mutex mutex;
    std::vector<std::string> lines;
    QtMessageHandler previous = nullptr;
  };
  static Shared& shared() {
    static Shared state;
    return state;
  }
  static void keep(QtMsgType type, const QMessageLogContext& context,
                   const QString& message) {
    constexpr std::size_t most = 50;
    {
      const std::scoped_lock lock(shared().mutex);
      if (shared().lines.size() < most) {
        shared().lines.push_back(message.toStdString());
      }
    }
    if (shared().previous != nullptr) {
      shared().previous(type, context, message);
    }
  }
};

// A check that is asked until it passes, and then no more.
template <class Check>
class Pending {
 public:
  Pending(std::string_view name, Check check)
      : name_{name}, check_{std::move(check)} {}

  /// Whether it has passed, now or before; reports to `out` when it does.
  [[nodiscard]] bool passes(std::ostream& out) {
    if (not passed_) {
      outcome_ = check_->outcome();
      passed_ = outcome_ and report(out, name_, outcome_);
    }
    return passed_;
  }
  void report_failure(std::ostream& out) const {
    if (not passed_) {
      report(out, name_, outcome_);
    }
  }

 private:
  std::string_view name_;
  Check check_;
  Outcome outcome_ = std::unexpected{std::string{"not asked"}};
  bool passed_ = false;
};

}  // namespace

bool start_render_self_test(CompositionRoot& root, std::ostream& out) {
  constexpr std::string_view map_name = "map renders";
  constexpr std::string_view line_name = "chart line renders";
  // Before the map, which would end the program there.
  if (const auto problem = map_graphics_problem()) {
    return report(out, map_name, std::unexpected{problem->toStdString()});
  }
  auto log = std::make_shared<LogKeeper>();
  auto map = std::make_shared<MapCheck>(root);
  if (not map->error().empty()) {
    return report(out, map_name, std::unexpected{map->error()});
  }
  auto line = std::make_shared<LineCheck>(root.engine());
  if (not line->error().empty()) {
    return report(out, line_name, std::unexpected{line->error()});
  }

  // Polled from the event loop (no nested loop).
  QElapsedTimer elapsed;
  elapsed.start();
  // Its parent, the engine, deletes it.
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
  auto* const poll = new QTimer(&root.engine());
  // The poll goes with the engine, which the line's window must not outlive.
  QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit,
                   poll, [line] { line->close(); });
  QObject::connect(
      poll, &QTimer::timeout, poll,
      // `map` is copied, not moved, where two captures read it: in which order
      // captures are made is up to the compiler, and Microsoft's makes the
      // later one first.
      [poll, log = std::move(log), graphics = map, map = Pending{map_name, map},
       line = Pending{line_name, line}, elapsed, &out]() mutable {
        constexpr auto deadline = 30s;
        const bool map_passes = map.passes(out);
        const bool passed = line.passes(out) and map_passes;
        if (not passed and elapsed.durationElapsed() <= deadline) {
          return;
        }
        poll->stop();
        map.report_failure(out);
        line.report_failure(out);
        // Flushed line by line: a crash would take what is still held with it.
        out << "graphics: " << graphics->graphics() << '\n' << std::flush;
        if (not passed) {
          std::ranges::for_each(LogKeeper::lines(),
                                [&out](const std::string& text) {
                                  out << "log: " << text << '\n' << std::flush;
                                });
        }
        out << (passed ? "self-test passed\n" : "self-test FAILED\n")
            << std::flush;
        QCoreApplication::exit(passed ? EXIT_SUCCESS : EXIT_FAILURE);
      });
  constexpr auto interval = 50ms;
  poll->start(interval);
  return true;
}

}  // namespace mov::ui
