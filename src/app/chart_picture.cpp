// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart_picture.hpp"

#include <QLineF>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/view/dash.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_ticks.hpp"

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
  void text_line(const QString& text, PictureFont font, PictureInk ink) {
    const double height = line_height(font);
    texts_.push_back({.at = {left_, y_ + (height / 2.0)},
                      .align = Align::left,
                      .font = font,
                      .ink = ink,
                      .text = text});
    y_ += height;
  }

  void title_block() {
    text_line(in_.title, PictureFont::title, PictureInk::text_primary);
    for (const QString& text : in_.title_lines) {
      text_line(text, PictureFont::label, PictureInk::text_secondary);
    }
    y_ += px(gap);
  }

  [[nodiscard]] PictureCurves curves_of(std::size_t series) const {
    const ChartSeries& s = in_.content.series()[series];
    return {.color = s.color,
            .observed = s.series->role() == view::SeriesRole::observed,
            .dashed = s.series->role() == view::SeriesRole::predicted,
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

  [[nodiscard]] PaneChoice all_panes() const {
    return {.content = in_.content,
            .visible = in_.visible,
            .layout = in_.layout,
            .max_panes = std::nullopt};
  }

  [[nodiscard]] Drawing draw(const DrawingSize& size) const {
    return make_drawing({.panes = all_panes(),
                         .viewport = in_.viewport,
                         .size = size,
                         .now = in_.now,
                         .previous = nullptr,
                         .locale = in_.locale});
  }

  [[nodiscard]] double widest(const QStringList& texts,
                              PictureFont font) const {
    double width = 0.0;
    for (const QString& text : texts) {
      width = std::max(width, size_of(text, font).width());
    }
    return width;
  }

  /// The room of the widest time label of each kind, as a surface has it: over
  /// the whole span, so the image has the steps of the chart it is of.
  [[nodiscard]] view::TimeLabelSpacing time_labels() const {
    const TimeLabelSamples samples = chart_words::widest_ticks(
        in_.locale, in_.content.span(), in_.content.zone());
    return {.time_px = widest(samples.times, PictureFont::label),
            .day_px = widest(samples.days, PictureFont::strong),
            .month_px = widest(samples.months, PictureFont::strong)};
  }

  void panes() {
    const std::size_t count = chosen_panes(all_panes()).drawn.size();
    const double label_height = line_height(PictureFont::label);
    // An image has no zoom pill: its first pane has room for "Now" alone.
    const double now_room =
        now_and_window(in_.viewport.window(), in_.now).inside
            ? label_height + px(gap)
            : 0.0;
    DrawingSize size{.width_px = 0.0,
                     .device_pixel_ratio = 1.0,
                     .pane_heights_px = plot_heights(count),
                     .time_labels = {},
                     .min_value_spacing_px = 2.0 * label_height,
                     .free_top_px = now_room,
                     .min_dashed_swing_px = px(view::min_dashed_swing_px)};
    if (count == 0 or size.pane_heights_px.back() < px(least_plot)) {
      return;
    }
    // The value ticks do not depend on the width, and the width depends on
    // their labels: one drawing to measure them, and then the one to show.
    const Drawing measured = draw(size);
    const view::TimeLabelSpacing labels = time_labels();
    const double tick_label =
        std::max({labels.time_px, labels.day_px, labels.month_px});
    const double from = left_ + gutter_width(measured, tick_label);
    const double width =
        in_.size.width() - from - std::max(px(page_margin), tick_label / 2.0);
    if (width < px(least_plot)) {
      return;
    }
    size.width_px = width;
    size.time_labels = {.time_px = labels.time_px + px(label_gap),
                        .day_px = labels.day_px + px(label_gap),
                        .month_px = labels.month_px + px(label_gap)};
    const Drawing drawing = draw(size);
    for (const PaneDrawing& pane : drawing.panes) {
      place(drawing, pane, from);
    }
    if (drawing.now_in_window.inside) {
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
    text_line(pane.unit.isEmpty()
                  ? pane.title
                  : QStringLiteral("%1 (%2)").arg(pane.title, pane.unit),
              PictureFont::strong, PictureInk::text_primary);
    y_ += below_plot();
    const QRectF plot{from, y_, drawing.width_px, pane.height_px};
    axes(drawing, pane, plot);

    PicturePane out{.plot = plot, .series = {}};
    for (const std::size_t i : pane.series) {
      PictureCurves curves = curves_of(i);
      curves.dashed = drawing.series[i].dashed;
      const auto to_page = [&](const QList<QPointF>& points) {
        return page_points(points, drawing, pane, plot.topLeft());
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
  void axes(const Drawing& drawing, const PaneDrawing& pane,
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
    if (drawing.now_in_window.inside) {
      down(plot.left() + drawing.x_of(in_.now), PictureInk::now);
    }
  }

  [[nodiscard]] static QList<QPointF> page_points(const QList<QPointF>& points,
                                                  const Drawing& drawing,
                                                  const PaneDrawing& pane,
                                                  QPointF plot_corner) {
    QList<QPointF> out;
    out.reserve(points.size());
    std::ranges::transform(points, std::back_inserter(out), [&](QPointF p) {
      return plot_corner + drawing.place(pane, p);
    });
    return out;
  }

  /// "Now", at the top of the first plot, right of its line or left of it
  /// near the right edge.
  void now_label(const Drawing& drawing) {
    const QRectF& plot = panes_.front().plot;
    const QString text = chart_words::now();
    const QSizeF size = size_of(text, PictureFont::label);
    const double x = plot.left() + drawing.x_of(in_.now);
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
