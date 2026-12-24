// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_picture.hpp"

#include <QLineF>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {
namespace {

using Align = PictureText::Align;

// Lengths in logical pixels; the picture's scale turns them into its units.
constexpr double page_margin = 16.0;
constexpr double gap = 6.0;
constexpr double swatch_width = 24.0;
constexpr double entry_gap = 18.0;
constexpr double label_gap = 16.0;
/// A plot narrower or lower than this is not worth drawing.
constexpr double least_plot = 24.0;

/// Lays one picture out from top to bottom: each step adds what it places
/// and moves `y_` below it.
class Layout {
 public:
  explicit Layout(const PictureInputs& in)
      : in_{in},
        scale_{std::isfinite(in.dpi) and in.dpi > 0.0 ? in.dpi / 96.0 : 1.0},
        left_{px(page_margin)},
        right_{in.size.width() - px(page_margin)},
        y_{px(page_margin)} {}

  [[nodiscard]] ChartPicture run() && {
    title_block();
    legend();
    panes();
    return {.size = in_.size,
            .scale = scale_,
            .rules = std::move(rules_),
            .panes = std::move(panes_),
            .legend = std::move(legend_),
            .texts = std::move(texts_)};
  }

 private:
  [[nodiscard]] double px(double logical) const { return logical * scale_; }
  [[nodiscard]] QSizeF size_of(const QString& text, PictureFont font) const {
    return in_.text_size(text, font);
  }
  [[nodiscard]] double line_height(PictureFont font) const {
    return size_of(QStringLiteral("0"), font).height();
  }

  /// A line of text at the left margin.
  void line(const QString& text, PictureFont font, PictureInk ink) {
    const double height = line_height(font);
    texts_.push_back({.at = {left_, y_ + (height / 2.0)},
                      .align = Align::left,
                      .font = font,
                      .ink = ink,
                      .text = text});
    y_ += height;
  }

  void title_block() {
    line(in_.title, PictureFont::title, PictureInk::text_primary);
    for (const QString& text : in_.title_lines) {
      line(text, PictureFont::label, PictureInk::text_secondary);
    }
    y_ += px(gap);
  }

  [[nodiscard]] PictureCurves curves_of(std::size_t series) const {
    const ChartSeries& s = in_.content.series()[series];
    return {.color = s.color,
            .observed = s.series->role() == view::SeriesRole::observed,
            .predicted = s.series->role() == view::SeriesRole::predicted,
            .lines = {},
            .markers = {}};
  }

  /// The shown series in rows of swatch and name.
  void legend() {
    const double height = line_height(PictureFont::label);
    double x = left_;
    for (std::size_t i = 0; i < in_.content.series().size(); ++i) {
      if (not in_.visible[i]) {
        continue;
      }
      const ChartSeries& s = in_.content.series()[i];
      const QString letter = letter_of(s.color);
      const QString name =
          letter.isEmpty() ? s.label : letter + QStringLiteral("  ") + s.label;
      const double width =
          px(swatch_width + gap) + size_of(name, PictureFont::label).width();
      if (x > left_ and x + width > right_) {
        x = left_;
        y_ += height + px(gap);
      }
      const double middle = y_ + (height / 2.0);
      PictureCurves swatch = curves_of(i);
      swatch.lines = {{{x, middle}, {x + px(swatch_width), middle}}};
      legend_.push_back(std::move(swatch));
      texts_.push_back({.at = {x + px(swatch_width + gap), middle},
                        .align = Align::left,
                        .font = PictureFont::label,
                        .ink = PictureInk::text_primary,
                        .text = name});
      x += width + px(entry_gap);
    }
    if (not legend_.empty()) {
      y_ += height + px(gap);
    }
  }

  // ---- The panes ----

  /// The room above a plot: its title, clear of the highest value label.
  [[nodiscard]] double above_plot() const {
    return line_height(PictureFont::strong) + below_plot();
  }
  /// The room a value label at the plot's edge takes past it.
  [[nodiscard]] double below_plot() const {
    return (line_height(PictureFont::label) / 2.0) + px(gap);
  }

  /// Stacked plots are equal; else the first of several is twice as tall as
  /// each other one.
  [[nodiscard]] QList<double> plot_heights(std::size_t count) const {
    if (count == 0) {
      return {};
    }
    const auto n = static_cast<double>(count);
    const double axis = line_height(PictureFont::label) + px(page_margin);
    const double room =
        in_.size.height() - y_ - axis - (n * (above_plot() + below_plot()));
    const double first =
        count == 1 or in_.layout == PaneLayout::stacked ? 1.0 : 2.0;
    const double part = room / (first + n - 1.0);
    QList<double> heights(static_cast<qsizetype>(count), part);
    heights.front() = first * part;
    return heights;
  }

  [[nodiscard]] Drawing draw(const SurfaceGeometry& geometry) const {
    return make_drawing({.content = in_.content,
                         .visible = in_.visible,
                         .layout = in_.layout,
                         .viewport = in_.viewport,
                         .geometry = geometry,
                         .now = in_.now,
                         .max_panes = std::nullopt,
                         .previous = nullptr,
                         .locale = in_.locale});
  }

  /// The widest time label there can be: a date, or a repeated time with the
  /// name of its zone.
  [[nodiscard]] double tick_label_width(const QString& zone) const {
    const auto width = [this](const QString& text) {
      return size_of(text, PictureFont::strong).width();
    };
    const double date = width(QStringLiteral("Mmm 0000"));
    return zone.contains(QLatin1Char('/'))
               ? std::max(date, width(QStringLiteral("00:00 ") + zone))
               : date;
  }

  void panes() {
    const std::size_t count =
        view::shown_groups(in_.content.panes(in_.layout), in_.visible).size();
    const double label_height = line_height(PictureFont::label);
    // Free of lines at the first pane's top, whether zoomed or not: "Now".
    const double now_room =
        now_and_window(in_.viewport.window(), in_.now).inside
            ? label_height + px(gap)
            : 0.0;
    SurfaceGeometry geometry{.width_px = 0.0,
                             .device_pixel_ratio = 1.0,
                             .pane_heights_px = plot_heights(count),
                             .min_tick_spacing_px = 0.0,
                             .min_value_spacing_px = 2.0 * label_height,
                             .zoom_pill_px = now_room,
                             .now_label_px = now_room,
                             .overview_width_px = 0.0};
    if (count == 0 or geometry.pane_heights_px.back() < px(least_plot)) {
      return;
    }
    // The value ticks do not depend on the width, and the width depends on
    // their labels: one drawing to measure them, and then the one to show.
    const Drawing measured = draw(geometry);
    const double tick_label = tick_label_width(measured.zone);
    const double from = left_ + gutter_width(measured, tick_label);
    const double width =
        in_.size.width() - from - std::max(px(page_margin), tick_label / 2.0);
    if (width < px(least_plot)) {
      return;
    }
    geometry.width_px = width;
    geometry.min_tick_spacing_px = tick_label + px(label_gap);
    const Drawing drawing = draw(geometry);
    for (const PaneDrawing& pane : drawing.panes) {
      place(drawing, pane, from);
    }
    if (drawing.now.inside) {
      now_label(drawing);
    }
    time_axis(drawing, from);
  }

  /// The room left of the plots: for the widest value label, and for the
  /// zone's name beside a time label at the plot's very edge.
  [[nodiscard]] double gutter_width(const Drawing& drawing,
                                    double tick_label) const {
    double widest =
        size_of(drawing.zone, PictureFont::label).width() + (tick_label / 2.0);
    for (const PaneDrawing& pane : drawing.panes) {
      for (const ValueTickMark& tick : pane.ticks) {
        widest =
            std::max(widest, size_of(tick.text, PictureFont::label).width());
      }
    }
    return widest + px(gap);
  }

  void place(const Drawing& drawing, const PaneDrawing& pane, double from) {
    line(pane.unit.isEmpty()
             ? pane.title
             : QStringLiteral("%1 (%2)").arg(pane.title, pane.unit),
         PictureFont::strong, PictureInk::text_primary);
    y_ += below_plot();
    const QRectF plot{from, y_, drawing.width_px, pane.height_px};
    grid(drawing, pane, plot);

    PicturePane out{.plot = plot, .series = {}};
    for (const std::size_t i : pane.series) {
      PictureCurves curves = curves_of(i);
      const auto to_page = [&](const QList<QPointF>& points) {
        return page_points(points, drawing.viewport, pane.range, plot);
      };
      std::ranges::transform(drawing.series[i].lines,
                             std::back_inserter(curves.lines), to_page);
      curves.markers = to_page(drawing.series[i].markers);
      out.series.push_back(std::move(curves));
    }
    panes_.push_back(std::move(out));
    if (not pane.empty_text.isEmpty()) {
      texts_.push_back({.at = plot.center(),
                        .align = Align::center,
                        .font = PictureFont::label,
                        .ink = PictureInk::text_secondary,
                        .text = pane.empty_text});
    }
    y_ = plot.bottom() + below_plot();
  }

  /// The gridlines with the value labels, the axis and the line at now.
  void grid(const Drawing& drawing, const PaneDrawing& pane,
            const QRectF& plot) {
    const auto across = [&](double y, PictureInk ink) {
      rules_.push_back({.line = {plot.left(), y, plot.right(), y}, .ink = ink});
    };
    const auto down = [&](double x, PictureInk ink) {
      rules_.push_back({.line = {x, plot.top(), x, plot.bottom()}, .ink = ink});
    };
    for (const TimeTickMark& tick : drawing.ticks) {
      down(plot.left() + tick.x, PictureInk::grid);
    }
    for (const ValueTickMark& tick : pane.ticks) {
      across(plot.top() + tick.y,
             tick.zero_line ? PictureInk::axis : PictureInk::grid);
      texts_.push_back({.at = {plot.left() - px(gap), plot.top() + tick.y},
                        .align = Align::right,
                        .font = PictureFont::label,
                        .ink = PictureInk::text_secondary,
                        .text = tick.text});
    }
    across(plot.bottom(), PictureInk::axis);
    if (drawing.now.inside) {
      down(plot.left() + (drawing.viewport.fraction_of(in_.now) * plot.width()),
           PictureInk::now);
    }
  }

  [[nodiscard]] static QList<QPointF> page_points(
      const QList<QPointF>& points, const view::Viewport& viewport,
      const view::PlotRange& range, const QRectF& plot) {
    const auto begin = static_cast<double>(
        viewport.window().begin().time_since_epoch().count());
    const auto end =
        static_cast<double>(viewport.window().end().time_since_epoch().count());
    QList<QPointF> out;
    out.reserve(points.size());
    std::ranges::transform(points, std::back_inserter(out), [&](QPointF p) {
      return QPointF{
          plot.left() + ((p.x() - begin) / (end - begin) * plot.width()),
          plot.bottom() - (range.fraction_of(p.y()) * plot.height())};
    });
    return out;
  }

  /// "Now", at the top of the first plot, right of its line or left of it
  /// near the right edge.
  void now_label(const Drawing& drawing) {
    const QRectF& plot = panes_.front().plot;
    const QString text = QStringLiteral("Now");
    const QSizeF size = size_of(text, PictureFont::label);
    const double x =
        plot.left() + (drawing.viewport.fraction_of(in_.now) * plot.width());
    const bool fits = x + px(gap) + size.width() <= plot.right();
    texts_.push_back({.at = {fits ? x + px(gap) : x - px(gap),
                             plot.top() + (size.height() / 2.0)},
                      .align = fits ? Align::left : Align::right,
                      .font = PictureFont::label,
                      .ink = PictureInk::text_secondary,
                      .text = text});
  }

  /// The time labels under the last plot, and the zone's name before them.
  void time_axis(const Drawing& drawing, double from) {
    const double middle = y_ + (line_height(PictureFont::label) / 2.0);
    texts_.push_back({.at = {left_, middle},
                      .align = Align::left,
                      .font = PictureFont::label,
                      .ink = PictureInk::text_secondary,
                      .text = drawing.zone});
    for (const TimeTickMark& tick : drawing.ticks) {
      texts_.push_back(
          {.at = {from + tick.x, middle},
           .align = Align::center,
           .font = tick.names_date ? PictureFont::strong : PictureFont::label,
           .ink = PictureInk::text_secondary,
           .text = tick.text});
    }
  }

  const PictureInputs& in_;
  double scale_;
  double left_;
  double right_;
  /// Where the next thing goes.
  double y_;

  std::vector<PictureRule> rules_;
  std::vector<PicturePane> panes_;
  std::vector<PictureCurves> legend_;
  std::vector<PictureText> texts_;
};

}  // namespace

ChartPicture chart_picture(const PictureInputs& in) { return Layout{in}.run(); }

}  // namespace mov::app
