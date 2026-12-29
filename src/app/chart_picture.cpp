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
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_letters.hpp"
#include "mov/app/chart_panes.hpp"
#include "mov/app/chart_values.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/decimate.hpp"
#include "mov/view/letter_column.hpp"
#include "mov/view/series_display.hpp"
#include "mov/view/time_ticks.hpp"

namespace mov::app {
namespace {

using Align = PictureText::Align;

// Lengths in logical pixels; the picture's scale turns them into its units.
constexpr double gap = 6.0;
constexpr double swatch_width = 24.0;
constexpr double swatch_height = 9.0;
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
        scale_{std::isfinite(in.dpi) and in.dpi > 0.0 ? in.dpi / logical_dpi
                                                      : 1.0},
        left_{px(picture_margin_px)},
        right_{in.size.width() - px(picture_margin_px)},
        y_{px(picture_margin_px)},
        height_{in.size.height()} {}

  [[nodiscard]] ChartPicture run() && {
    title_block();
    legend();
    panes();
    footer();
    return {.title = in_.title,
            .size = {in_.size.width(), height_},
            .scale = scale_,
            .rules = std::move(rules_),
            .panes = std::move(panes_),
            .letters = std::move(letters_),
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

  /// `text` and `end`, or as much of the text's start as fits in `room` with
  /// "…" and `end` after it. A file can name its stations at any length, and
  /// its units: an end without room is cut as the text is.
  [[nodiscard]] QString fitted(const QString& text, PictureFont font,
                               double room, const QString& end = {}) const {
    QString whole = text + end;
    if (whole.isEmpty() or size_of(whole, font).width() <= room) {
      return whole;
    }
    if (not end.isEmpty() and size_of(u'…' + end, font).width() > room) {
      return fitted(whole, font, room);
    }
    const auto cut = [&text, &end](qsizetype length) {
      // Not between the halves of a surrogate pair.
      const bool split = length > 0 and text[length - 1].isHighSurrogate();
      return text.first(split ? length - 1 : length).trimmed() + u'…' + end;
    };
    const auto lengths = std::views::iota(qsizetype{0}, text.size());
    const auto too_long =
        std::ranges::partition_point(lengths, [&](qsizetype length) {
          return size_of(cut(length), font).width() <= room;
        });
    return cut(std::max(qsizetype{0}, *too_long - 1));
  }

  /// A line of text at the left margin, cut before its `end` (fitted).
  void text_line(const QString& text, PictureFont font, PictureInk ink,
                 const QString& end = {}) {
    const double height = line_height(font);
    texts_.push_back({.at = {left_, y_ + (height / 2.0)},
                      .align = Align::left,
                      .font = font,
                      .ink = ink,
                      .text = fitted(text, font, right_ - left_, end)});
    y_ += height;
  }

  void title_block() {
    text_line(in_.title, PictureFont::title, PictureInk::text_primary);
    for (const QString& text : in_.title_lines) {
      text_line(text, PictureFont::label, PictureInk::text_secondary);
    }
    y_ += px(gap);
  }

  /// The room the footer takes from the panes.
  [[nodiscard]] double footer_height() const {
    return in_.footer.isEmpty() ? 0.0
                                : line_height(PictureFont::label) + px(gap);
  }

  void footer() {
    if (not in_.footer.isEmpty()) {
      y_ = height_ - px(picture_margin_px) - line_height(PictureFont::label);
      text_line(in_.footer, PictureFont::label, PictureInk::text_secondary);
    }
  }

  /// "B  Shell Beach · NOAA CO-OPS · 8761305": a station's letter, the
  /// series' name and its note, as far as it has them.
  [[nodiscard]] QString legend_name(std::size_t series) const {
    const ChartSeries& s = in_.content.series()[series];
    const QString note = in_.legend_notes.value(static_cast<qsizetype>(series));
    return (s.color.has_letter() ? s.color.letter() + QStringLiteral("  ")
                                 : QString{}) +
           full_label(s) +
           (note.isEmpty() ? QString{} : QStringLiteral(" · ") + note);
  }

  [[nodiscard]] bool has_role(std::size_t series, view::SeriesRole role) const {
    return in_.content.series()[series].series->role() == role;
  }

  /// The shown series in rows of swatch and name. Each swatch has its series'
  /// own pattern until its pane is drawn (follow_lines).
  void legend() {
    const double height = line_height(PictureFont::label);
    double x = left_;
    for (std::size_t i = 0; i < in_.content.series().size(); ++i) {
      if (not in_.visible[i]) {
        continue;
      }
      const ChartSeries& s = in_.content.series()[i];
      // A series that ends before the window has no line to go with its name.
      const bool seen =
          view::visible_range(s.series->plot(), in_.viewport.window())
              .has_value();
      const QString name = fitted(
          legend_name(i), PictureFont::label,
          right_ - left_ - px(swatch_width + gap),
          seen ? QString{} : QStringLiteral(" · no data in this window"));
      const double width =
          px(swatch_width + gap) + size_of(name, PictureFont::label).width();
      if (x > left_ and x + width > right_) {
        x = left_;
        y_ += height + px(gap);
        height_ = std::max(
            height_, std::min(height_ + height + px(gap), in_.max_height));
      }
      const double middle = y_ + (height / 2.0);
      legend_.push_back({.box = {x, middle - (px(swatch_height) / 2.0),
                                 px(swatch_width), px(swatch_height)},
                         .color = s.color,
                         .observed = has_role(i, view::SeriesRole::observed),
                         .shape = PictureSwatch::Shape::line,
                         .pattern = pattern_of(s)});
      legend_series_.push_back(i);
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

  /// The swatches of a pane are as its lines: in the pattern of each, and
  /// blocks in a pane with a line that is a band.
  void follow_lines(const Drawing& drawing, const PaneDrawing& pane) {
    const auto shape =
        std::ranges::any_of(
            pane.series, [&](std::size_t i) { return drawing.series[i].dense; })
            ? PictureSwatch::Shape::block
            : PictureSwatch::Shape::line;
    for (const auto& [swatch, series] :
         std::views::zip(legend_, legend_series_)) {
      if (std::ranges::contains(pane.series, series)) {
        swatch.shape = shape;
        swatch.pattern = drawing.series[series].pattern;
      }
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
    const double axis = line_height(PictureFont::label) + px(picture_margin_px);
    const double room = height_ - y_ - axis - footer_height() -
                        (n * (above_plot() + below_plot()));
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
    return std::ranges::fold_left(
        texts | std::views::transform([&](const QString& text) {
          return size_of(text, font).width();
        }),
        0.0, std::ranges::max);
  }

  /// The room of the widest time label of each kind, over the whole span, so
  /// that the steps depend on the picture's width and not on the window's days.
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
                     .line_widths = {.observed = px(in_.line_widths.observed),
                                     .other = px(in_.line_widths.other)}};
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
        in_.size.width() - from -
        std::max(px(picture_margin_px) + letter_column(), tick_label / 2.0);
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
      follow_lines(drawing, pane);
    }
    line_ends(drawing);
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
    text_line(pane.title, PictureFont::strong, PictureInk::text_primary,
              pane.unit.isEmpty() ? QString{}
                                  : QStringLiteral(" (%1)").arg(pane.unit));
    y_ += below_plot();
    const QRectF plot{from, y_, drawing.width_px, pane.height_px};
    axes(drawing, pane, plot);

    const auto to_page = [&](const QList<QPointF>& points) {
      return page_points(points, drawing, pane, plot.topLeft());
    };
    const auto curves_of = [&](std::size_t i) {
      const SeriesLines& drawn = drawing.series[i];
      return PictureCurves{
          .color = in_.content.series()[i].color,
          .observed = has_role(i, view::SeriesRole::observed),
          .pattern = drawn.pattern,
          .lines = to_list(drawn.lines | std::views::transform(to_page)),
          .markers = to_page(drawn.markers)};
    };
    panes_.push_back({.plot = plot,
                      .series = core::to_vector(
                          pane.series | std::views::transform(curves_of))});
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

  /// The farthest that a point stands above or below its pane, in pixels: far
  /// enough that a line to it is as good as upright inside.
  static constexpr double farthest = 1e6;

  [[nodiscard]] static QList<QPointF> page_points(const QList<QPointF>& points,
                                                  const Drawing& drawing,
                                                  const PaneDrawing& pane,
                                                  QPointF plot_corner) {
    QList<QPointF> out;
    out.reserve(points.size());
    std::ranges::transform(points, std::back_inserter(out), [&](QPointF p) {
      QPointF at = drawing.place(pane, p);
      // A sample just outside the window has any value: the raster engine
      // fills the pane for one some 1e155 px away.
      at.setY(std::clamp(at.y(), -farthest, pane.height_px + farthest));
      return plot_corner + at;
    });
    return out;
  }

  /// The room right of the plots for the letters at the lines' ends; none in a
  /// chart without any.
  [[nodiscard]] double letter_column() const {
    const bool compared = std::ranges::any_of(
        std::views::zip(in_.content.series(), in_.visible),
        [](const auto& shown) {
          return std::get<1>(shown) and std::get<0>(shown).color.has_letter();
        });
    return compared ? px(view::letter_column_px) : 0.0;
  }

  /// The letters at the lines' ends, each at the column's right edge.
  void line_ends(const Drawing& drawing) {
    const double radius = px(view::letter_disc_px) / 2.0;
    const auto on_page = [&](const LineLetter& l) {
      const QRectF& plot = panes_[l.pane].plot;
      const QPointF center{plot.right() + px(view::letter_column_px) - radius,
                           plot.top() + l.y};
      return PictureLetter{.center = center,
                           .leader = l.leader_from.transform([&](QPointF end) {
                             return QLineF{plot.topLeft() + end,
                                           center - QPointF{radius, 0.0}};
                           }),
                           .color = in_.content.series()[l.series].color};
    };
    std::ranges::transform(line_letters(drawing, scale_),
                           std::back_inserter(letters_), on_page);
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
  double height_;

  std::vector<PictureRule> rules_;
  std::vector<PicturePane> panes_;
  std::vector<PictureLetter> letters_;
  std::vector<PictureSwatch> legend_;
  /// Whose each is.
  std::vector<std::size_t> legend_series_;
  std::vector<PictureText> texts_;
};

}  // namespace

ChartPicture chart_picture(const PictureInputs& in) { return Layout{in}.run(); }

}  // namespace mov::app
