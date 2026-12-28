// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// A chart drawn by LineLayers, for the tests of the chart's lines
// (src/ui/qml/chart/LineLayer.qml, src/ui/chart/): LineLayerProbe.qml over an
// app::Chart whose time the test moves, and what the tests measure in its
// pictures. Shared by test_line_layer.cpp (label qt: the software renderer)
// and test_line_layer_pixels.cpp (label gui).

#include <QColor>
#include <QImage>
#include <QObject>
#include <QPointF>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QVariant>
#include <QVariantMap>
#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "../app/chart_test_support.hpp"
#include "control_checklist.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_models.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/core/sample.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/test/design.hpp"
#include "mov/test/manual_time.hpp"
#include "mov/test/qt_drive.hpp"
#include "mov/test/quick_harness.hpp"
#include "mov/ui/chart/line_feeder.hpp"

namespace mov::test::lines {

using namespace std::chrono_literals;

/// Pictures of the chart's lines: LineLayerProbe in a window of its own.
class LineView {
 public:
  explicit LineView(app::Chart& chart, const QVariantMap& properties = {}) {
    QVariantMap all = properties;
    all.insert(QStringLiteral("chart"),
               QVariant::fromValue(static_cast<QObject*>(&chart)));
    static_cast<void>(
        require_loaded(harness_.load(QStringLiteral("MetOceanViewerTests"),
                                     QStringLiteral("LineLayerProbe"), all)));
    REQUIRE(harness_.expose());
  }

  [[nodiscard]] QuickHarness& harness() noexcept { return harness_; }

  /// The LineLayer of a pane, or "overview".
  [[nodiscard]] QQuickItem& layer(const QString& name) {
    QQuickItem* const item = harness_.find(name);
    INFO(name.toStdString());
    REQUIRE(item != nullptr);
    return *item;
  }
  [[nodiscard]] QQuickItem& pane(int row) {
    return layer(QStringLiteral("pane%1").arg(row));
  }

  /// A layer's feeder.
  [[nodiscard]] static ui::LineFeeder& feeder(const QQuickItem& layer) {
    auto* const found =
        layer.findChild<ui::LineFeeder*>(QStringLiteral("feeder"));
    REQUIRE(found != nullptr);
    return *found;
  }

  /// A layer, which is its plot, in the window.
  [[nodiscard]] static QRectF plot(const QQuickItem& layer) {
    return layer.mapRectToScene(layer.boundingRect());
  }

  /// The window as drawn now.
  [[nodiscard]] QImage grab() { return harness_.window().grabWindow(); }

  /// Sets an input of Tokens: "dark", "highContrast".
  void set_token(const char* input, bool on) {
    REQUIRE(design_tokens(harness_).setProperty(input, on));
  }
  [[nodiscard]] QColor token(const char* name) {
    return token_color(harness_, name);
  }

 private:
  QuickHarness harness_;
};

/// A chart in a LineView.
class LineRig {
 public:
  /// Now is the end of the gauge's three days (chart_test_support.hpp).
  explicit LineRig(app::ChartContent content,
                   const QVariantMap& properties = {}) {
    chart_.set_content(std::move(content), app::Reset{});
    view_.emplace(chart_, properties);
    turn();
  }

  [[nodiscard]] app::Chart& chart() noexcept { return chart_; }
  [[nodiscard]] app::ChartSurface& surface() noexcept {
    return *chart_.panel();
  }
  [[nodiscard]] LineView& view() noexcept {
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access): the constructor's.
    return *view_;
  }

  /// The event-loop turn in which the surface computes and publishes a frame.
  void turn() { time_.advance(0ms); }

 private:
  ManualTime time_{chart::t0 + 72h};
  app::Chart chart_{time_, time_};
  std::optional<LineView> view_;
};

/// Where the readout puts the dot on series `index` for a crosshair at
/// `fraction` of the window: the pixel, in its pane, that the view-model has
/// for the sample there.
[[nodiscard]] inline QPointF dot_at(LineRig& rig, double fraction,
                                    int index = 0) {
  rig.surface().setHover(fraction);
  rig.turn();
  const app::ReadoutListModel& rows = *rig.surface().readout();
  const auto cell = [&](int role) {
    return rows.data(rows.index(index), role);
  };
  REQUIRE(cell(app::ReadoutListModel::DotShownRole).toBool());
  return {cell(app::ReadoutListModel::DotXRole).toDouble(),
          cell(app::ReadoutListModel::DotYRole).toDouble()};
}

/// dot_at() for sample `sample` of a series of six-minute steps
/// (chart::SeriesSpec's default).
[[nodiscard]] inline QPointF dot_of_sample(LineRig& rig, std::size_t sample) {
  const app::ChartWindow& window = rig.surface().window();
  const auto at = std::chrono::duration<double, std::milli>{
      (chart::t0 + (sample * 6min)).time_since_epoch()};
  return dot_at(
      rig, (at.count() - window.start_ms) / (window.end_ms - window.start_ms));
}

/// How much of a pixel `ink` covers over `paper`, 0 to 1, in the channel where
/// the two differ most.
[[nodiscard]] inline double coverage(QColor pixel, QColor ink, QColor paper) {
  const std::array channels{&QColor::red, &QColor::green, &QColor::blue};
  const auto contrast = [&](auto channel) {
    return std::abs((ink.*channel)() - (paper.*channel)());
  };
  const auto best = *std::ranges::max_element(channels, {}, contrast);
  return std::clamp(static_cast<double>((pixel.*best)() - (paper.*best)()) /
                        static_cast<double>((ink.*best)() - (paper.*best)()),
                    0.0, 1.0);
}

/// Ink met along a straight row or column of pixels, in logical px.
struct Stroke {
  /// Of its ink, from the start of the walk.
  double centre = 0.0;
  /// The ink's sum: a stroke crossed at a right angle has its width.
  double width = 0.0;
};

/// A plot in a picture: pixels by their place on the plot, whatever the
/// picture's device pixel ratio.
class PlotShot {
 public:
  PlotShot(QImage image, QRectF plot, QColor paper)
      : image_{std::move(image)},
        plot_{plot},
        paper_{paper},
        ratio_{image_.devicePixelRatio()} {}

  /// The ink of `ink` down the column of pixels at `x`. It reads another
  /// line's color as some of it: near() looks at one line of several.
  [[nodiscard]] Stroke down(double x, QColor ink) const {
    return walk(0.0, plot_.height(), plot_.y(), ink,
                [&](double y) { return pixel(x, y); });
  }

  /// down(), only within `reach` px of `at.y()`.
  [[nodiscard]] Stroke near(QPointF at, QColor ink, double reach = 8.0) const {
    return walk(at.y() - reach, at.y() + reach, plot_.y(), ink,
                [&](double y) { return pixel(at.x(), y); });
  }

  /// How much `ink` covers of the pixel that holds this point of the plot.
  [[nodiscard]] double share(QPointF at, QColor ink) const {
    return coverage(pixel(at.x(), at.y()), ink, paper_);
  }

  /// The ink along the row of pixels at `y`, between two x.
  [[nodiscard]] Stroke along(double y, double from, double to,
                             QColor ink) const {
    return walk(from, to, plot_.x(), ink,
                [&](double x) { return pixel(x, y); });
  }

  /// From the top of the first row of pixels with some of `ink` to the bottom
  /// of the last; nullopt without any. What digits are high.
  [[nodiscard]] std::optional<std::pair<double, double>> rows_of(
      QColor ink) const {
    // The middles of the pixels along `extent`.
    const auto middles = [half = 0.5 * step()](double extent) {
      return std::views::iota(0) | std::views::transform([half](int i) {
               return half * ((2 * i) + 1);
             }) |
             std::views::take_while(
                 [extent](double at) { return at < extent; });
    };
    const std::vector<double> inked = core::to_vector(
        middles(plot_.height()) | std::views::filter([&](double y) {
          return std::ranges::any_of(middles(plot_.width()), [&](double x) {
            return share({x, y}, ink) > 0.4;
          });
        }));
    if (inked.empty()) {
      return std::nullopt;
    }
    return std::pair{inked.front() - (0.5 * step()),
                     inked.back() + (0.5 * step())};
  }

  /// The pixel that holds this point of the plot; paper past the picture.
  [[nodiscard]] QColor pixel(double x, double y) const {
    const QPoint at{static_cast<int>(std::floor((plot_.x() + x) * ratio_)),
                    static_cast<int>(std::floor((plot_.y() + y) * ratio_))};
    return image_.valid(at) ? image_.pixelColor(at) : paper_;
  }

  /// How far a line may lie from its place, along x and along y: the renderer's
  /// 0.25 px, or, where the plot's corner is between two device pixels, the
  /// half of one by which Qt moves the lines then (LineLayer.qml).
  [[nodiscard]] double off_x() const { return off(plot_.x()); }
  [[nodiscard]] double off_y() const { return off(plot_.y()); }

  /// Logical px per pixel.
  [[nodiscard]] double step() const noexcept { return 1.0 / ratio_; }
  [[nodiscard]] QColor paper() const { return paper_; }

 private:
  [[nodiscard]] double off(double corner) const {
    const double pixels = corner * ratio_;
    return std::abs(pixels - std::round(pixels)) < 0.01 ? 0.25
                                                        : (0.5 * step()) + 0.1;
  }

  /// Over whole pixels, from the one that holds `from`: `origin` is the plot's
  /// place in the window. Between pixels, a centre would be off by up to half
  /// of one.
  template <class PixelAt>
  [[nodiscard]] Stroke walk(double from, double to, double origin, QColor ink,
                            PixelAt pixel_at) const {
    Stroke s;
    double moment = 0.0;
    const double first = std::floor((origin + from) * ratio_);
    const int pixels = static_cast<int>(std::floor((to - from) * ratio_));
    for (int i = 0; i < pixels; ++i) {
      const double middle = ((first + i + 0.5) * step()) - origin;
      const double share = coverage(pixel_at(middle), ink, paper_) * step();
      s.width += share;
      moment += share * middle;
    }
    s.centre = s.width > 0.0 ? moment / s.width : 0.0;
    return s;
  }

  QImage image_;
  QRectF plot_;
  QColor paper_;
  double ratio_;
};

/// The plot of `layer` as drawn now.
[[nodiscard]] inline PlotShot shoot(LineView& view, const QQuickItem& layer) {
  return {view.grab(), LineView::plot(layer), view.token("surfaceSolid")};
}

/// Observed water levels on steps of 50 samples (five hours): 0, 0.7, 0.2,
/// 0.9, 0.4 m and again.
[[nodiscard]] inline chart::SeriesSpec steps() {
  return {.sample = [](std::size_t i) {
    constexpr std::array levels{0.0, 0.7, 0.2, 0.9, 0.4};
    return core::finite_or_missing(levels[(i / 50) % levels.size()]);
  }};
}

/// `spec` without its samples where `gone` says so: outages.
[[nodiscard]] inline chart::SeriesSpec with_outages(
    chart::SeriesSpec spec, std::function<bool(std::size_t)> gone) {
  spec.sample = [sample = std::move(spec.sample),
                 gone = std::move(gone)](std::size_t i) {
    return gone(i) ? core::Sample{core::Missing{}} : sample(i);
  };
  return spec;
}

}  // namespace mov::test::lines
