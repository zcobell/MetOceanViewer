// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/plot_picture.hpp"

#include <QLineF>
#include <QList>
#include <QLocale>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

#include "mov/app/chart_picture.hpp"
#include "mov/app/fitted_text.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_keys.hpp"
#include "mov/app/hwm_plot_shown.hpp"
#include "mov/app/hwm_plot_surface.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/image_page.hpp"
#include "mov/app/to_list.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/time.hpp"
#include "mov/fetch/describe.hpp"

namespace mov::app {
namespace {

using Align = PictureText::Align;

// Lengths in logical pixels; the picture's scale turns them into its units.
constexpr double gap = 6.0;
constexpr double part_gap = 16.0;
/// Of what stands beside the plot: its width, and how far from the plot.
constexpr double column_width = 288.0;
constexpr double column_gap = 32.0;
/// Between the lines of text there.
constexpr double line_gap = 5.0;
constexpr double swatch_width = 16.0;
constexpr double swatch_height = 9.0;
constexpr double bar_height = 8.0;
/// A plot smaller than this is not worth drawing.
constexpr double least_plot = 96.0;

/// Lays one picture out: the title and the foot first, then the plot in the
/// height that is left, then the column beside it, from top to bottom.
class Layout {
 public:
  explicit Layout(const PlotPictureInputs& in)
      : in_{in},
        scale_{std::isfinite(in.dpi) and in.dpi > 0.0 ? in.dpi / logical_dpi
                                                      : 1.0},
        label_{line_height(PictureFont::label)} {}

  [[nodiscard]] std::optional<PlotPicture> run() && {
    const double margin = px(picture_margin_px);
    const double room = in_.size.width() - (2.0 * margin);
    double y = margin;
    y += line({margin, y}, in_.shown.title, PictureFont::title,
              PictureInk::text_primary, room);
    y += line({margin, y}, in_.shown.facts, PictureFont::label,
              PictureInk::text_secondary, room);
    const double foot = in_.size.height() - margin - label_;
    line({margin, foot}, in_.footer, PictureFont::label,
         PictureInk::text_secondary, room);
    if (not plot(y + px(part_gap), foot - px(part_gap))) {
      return std::nullopt;
    }
    column();
    return {{.title = in_.shown.title,
             .size = in_.size,
             .scale = scale_,
             .plot = plot_,
             .bands = std::move(bands_),
             .rules = std::move(rules_),
             .lines = std::move(lines_),
             .discs = std::move(discs_),
             .bars = std::move(bars_),
             .texts = std::move(texts_)}};
  }

 private:
  [[nodiscard]] double px(double logical) const { return logical * scale_; }
  [[nodiscard]] double width_of(const QString& text, PictureFont font) const {
    return in_.text_size(text, font).width();
  }
  [[nodiscard]] double line_height(PictureFont font) const {
    return in_.text_size(QStringLiteral("0"), font).height();
  }

  /// A line of text whose upper left corner is at `corner`, cut to `room`. Its
  /// height.
  double line(QPointF corner, const QString& text, PictureFont font,
              PictureInk ink, double room) {
    const double height = line_height(font);
    texts_.push_back({.at = corner + QPointF{0.0, height / 2.0},
                      .align = Align::left,
                      .font = font,
                      .ink = ink,
                      .text = fitted_text(in_.text_size, text, font, room)});
    return height;
  }
  /// A short text of the label's size, centered in height on `at`.
  void label(QPointF at, Align align, PictureInk ink, const QString& text,
             PictureFont font = PictureFont::label) {
    texts_.push_back(
        {.at = at, .align = align, .font = font, .ink = ink, .text = text});
  }

  // ---- The plot ----

  /// "Observed" and its unit, beginning at `left`.
  void axis_name(QPointF left, const QString& name) {
    label(left, Align::left, PictureInk::text_primary, name,
          PictureFont::strong);
    label(left + QPointF{width_of(name, PictureFont::strong) + px(gap), 0.0},
          Align::left, PictureInk::text_secondary, in_.shown.unit);
  }

  [[nodiscard]] double widest_tick() const {
    return std::ranges::fold_left(
        in_.shown.lines.ticks |
            std::views::transform([this](const HwmPlotTick& tick) {
              return width_of(tick.text, PictureFont::label);
            }),
        0.0, std::ranges::max);
  }

  /// A place in shares of the side, on the page.
  [[nodiscard]] QPointF on_page(QPointF share) const {
    return plot_.topLeft() + (share * plot_.width());
  }

  /// The plot between `top` and `bottom`, or none without room.
  [[nodiscard]] bool plot(double top, double bottom) {
    const double tick = widest_tick();
    const double left = px(picture_margin_px) + tick + px(gap);
    // The highest label of the axis at the left reaches over the plot.
    const double above = (1.5 * label_) + px(gap);
    const double below = 2.0 * (label_ + px(gap));
    const double across = in_.size.width() - px(picture_margin_px) -
                          px(column_width) - px(column_gap) - left;
    const double side = std::min(across, bottom - top - above - below);
    if (side < px(least_plot)) {
      return false;
    }
    plot_ = {left, top + above, side, side};
    axis_name({px(picture_margin_px), top + (label_ / 2.0)},
              hwm_plot_keys::modeled());
    const QString observed = hwm_plot_keys::observed();
    axis_name({plot_.right() - width_of(observed, PictureFont::strong) -
                   px(gap) - width_of(in_.shown.unit, PictureFont::label),
               plot_.bottom() + below - (label_ / 2.0)},
              observed);
    axes();
    under_the_discs();
    marks();
    return true;
  }

  void axes() {
    for (const HwmPlotTick& tick : in_.shown.lines.ticks) {
      const PictureInk ink =
          tick.share == 0.0 ? PictureInk::axis : PictureInk::grid;
      const double x = plot_.left() + (tick.share * plot_.width());
      const double y = plot_.bottom() - (tick.share * plot_.height());
      rules_.push_back(
          {.line = {plot_.left(), y, plot_.right(), y}, .ink = ink});
      rules_.push_back(
          {.line = {x, plot_.top(), x, plot_.bottom()}, .ink = ink});
      label({plot_.left() - px(gap), y}, Align::right,
            PictureInk::text_secondary, tick.text);
      label({x, plot_.bottom() + px(gap) + (label_ / 2.0)}, Align::center,
            PictureInk::text_secondary, tick.text);
    }
  }

  /// Nothing for an empty line.
  void meaningful_line(const QList<QPointF>& ends, PlotLine::Kind kind) {
    if (ends.size() == 2) {
      lines_.push_back({.line = {on_page(ends.front()), on_page(ends.back())},
                        .kind = kind});
    }
  }

  void under_the_discs() {
    const HwmPlotLines& lines = in_.shown.lines;
    if (not lines.band.isEmpty()) {
      bands_.push_back(to_list(
          lines.band |
          std::views::transform([this](QPointF at) { return on_page(at); })));
    }
    meaningful_line(lines.band_upper, PlotLine::Kind::band_limit);
    meaningful_line(lines.band_lower, PlotLine::Kind::band_limit);
    meaningful_line({{0.0, 1.0}, {1.0, 0.0}}, PlotLine::Kind::agreement);
    meaningful_line(lines.regression, PlotLine::Kind::regression);
  }

  /// Of marks of one class whose centers are nearer than half a logical pixel
  /// there is one disc: the others would not be seen, on paper either.
  void marks() {
    const double side = 2.0 * plot_.width() / scale_;
    const auto place = [this, step = plot_.width() / side](QPointF at) {
      return plot_.topLeft() + (at * step);
    };
    std::ranges::transform(
        discs_of(in_.content, side), std::back_inserter(discs_),
        [&](const HwmPlotDiscs& of) {
          return PlotDiscs{
              .hwm_class = of.hwm_class,
              .centers = to_list(of.centers | std::views::transform(place))};
        });
  }

  // ---- The column beside it ----

  void column() {
    const double left = plot_.right() + px(column_gap) + (widest_tick() / 2.0);
    const double right = std::min(in_.size.width() - px(picture_margin_px),
                                  left + px(column_width));
    // Its first line beside the plot's top.
    double y = plot_.top();
    y = statistics(left, right, y) + px(part_gap);
    y = keys(left, right, y) + px(part_gap);
    classes(left, right, y);
  }

  [[nodiscard]] double line_step() const { return label_ + px(line_gap); }

  [[nodiscard]] double statistics(double left, double right, double y) {
    for (const HwmStatistic& row : in_.shown.statistics) {
      const double middle = y + (label_ / 2.0);
      label({left, middle}, Align::left, PictureInk::text_secondary, row.label);
      label({right, middle}, Align::right, PictureInk::text_primary, row.value);
      y += line_step();
    }
    return y;
  }

  /// A piece of each line, and what it means.
  [[nodiscard]] double keys(double left, double right, double y) {
    const HwmPlotKeys& keys = in_.shown.keys;
    const auto key = [&](const QString& meaning, const auto& piece) {
      if (meaning.isEmpty()) {
        return;
      }
      piece(QRectF{left, y + ((label_ - px(swatch_height)) / 2.0),
                   px(swatch_width), px(swatch_height)});
      const double from = left + px(swatch_width) + px(gap);
      y += line({from, y}, meaning, PictureFont::label,
                PictureInk::text_secondary, right - from) +
           px(line_gap);
    };
    const auto middle = [this](PlotLine::Kind kind) {
      return [this, kind](const QRectF& box) {
        lines_.push_back({.line = {box.left(), box.center().y(), box.right(),
                                   box.center().y()},
                          .kind = kind});
      };
    };
    key(keys.regression, middle(PlotLine::Kind::regression));
    key(keys.agreement, middle(PlotLine::Kind::agreement));
    key(keys.band, [this](const QRectF& box) {
      bands_.push_back(
          {box.topLeft(), box.topRight(), box.bottomRight(), box.bottomLeft()});
      lines_.push_back({.line = {box.topLeft(), box.topRight()},
                        .kind = PlotLine::Kind::band_limit});
      lines_.push_back({.line = {box.bottomLeft(), box.bottomRight()},
                        .kind = PlotLine::Kind::band_limit});
    });
    if (not in_.shown.problem.isEmpty()) {
      y += line({left, y}, in_.shown.problem, PictureFont::label,
                PictureInk::text_secondary, right - left) +
           px(line_gap);
    }
    return y;
  }

  /// The classes with how many marks each has. The dry marks, which are not in
  /// the plot, are among the statistics.
  void classes(double left, double right, double y) {
    y += line({left, y}, hwm_plot_keys::difference(), PictureFont::strong,
              PictureInk::text_primary, right - left) +
         px(gap);
    const auto rows =
        core::filter_map(in_.shown.legend, [](const HwmLegendRow& row) {
          return row.hwm_class.dry() ? std::nullopt : std::optional{row};
        });
    const auto widest = [&](QString HwmLegendRow::* text) {
      return std::ranges::fold_left(
          rows | std::views::transform([this, text](const HwmLegendRow& row) {
            return width_of(row.*text, PictureFont::label);
          }),
          0.0, std::ranges::max);
    };
    const double range = left + px(swatch_width) + px(gap);
    const double bar = range + widest(&HwmLegendRow::range) + px(2.0 * gap);
    const double longest =
        std::max(0.0, right - bar - px(gap) - widest(&HwmLegendRow::count));
    for (const HwmLegendRow& row : rows) {
      const double middle = y + (label_ / 2.0);
      discs_.push_back({.hwm_class = row.hwm_class,
                        .centers = {{left + px(swatch_width / 2.0), middle}}});
      label({range, middle}, Align::left,
            row.any ? PictureInk::text_primary : PictureInk::text_secondary,
            row.range);
      // One mark among many still has a bar.
      const double length =
          row.any ? std::max(px(bar_height), longest * row.bar_share) : 0.0;
      if (row.any) {
        bars_.push_back({.box = {bar, middle - (px(bar_height) / 2.0), length,
                                 px(bar_height)},
                         .hwm_class = row.hwm_class});
      }
      label({bar + length + (row.any ? px(gap) : 0.0), middle}, Align::left,
            PictureInk::text_secondary, row.count);
      y += line_step();
    }
  }

  const PlotPictureInputs& in_;
  double scale_;
  /// The height of a line of labels.
  double label_;
  QRectF plot_;
  std::vector<QList<QPointF>> bands_;
  std::vector<PictureRule> rules_;
  std::vector<PlotLine> lines_;
  std::vector<PlotDiscs> discs_;
  std::vector<PlotBar> bars_;
  std::vector<PictureText> texts_;
};

}  // namespace

std::optional<PlotPicture> plot_picture(const PlotPictureInputs& in) {
  return Layout{in}.run();
}

ImageJob plot_job(HwmPlotShown shown, HwmPlotContent content,
                  const PlotPage& page, core::Time made) {
  // The user or a file gave it.
  shown.title =
      QString::fromStdString(fetch::printable(shown.title.toStdString()));
  return image_job<PlotPicture>(
      [in = PlotPictureInputs{.shown = std::move(shown),
                              .content = std::move(content),
                              .size = page.size,
                              .dpi = page.dpi,
                              .footer = made_line(QLocale{}, made),
                              .text_size = page.text_size}] {
        return plot_picture(in);
      },
      page);
}

}  // namespace mov::app
