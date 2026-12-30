// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/hwm_plot_panel.hpp"

#include <QList>
#include <QLocale>
#include <QObject>
#include <QPointF>
#include <QString>
#include <array>
#include <cassert>
#include <cstdint>
#include <optional>
#include <ranges>
#include <utility>
#include <variant>

#include "mov/app/chart_words.hpp"
#include "mov/app/hover.hpp"
#include "mov/app/hwm_legend.hpp"
#include "mov/app/hwm_plot_surface.hpp"
#include "mov/app/hwm_plot_types.hpp"
#include "mov/app/hwm_plot_words.hpp"
#include "mov/app/hwm_words.hpp"
#include "mov/app/layer_key.hpp"
#include "mov/app/layer_words.hpp"
#include "mov/app/project_layer.hpp"
#include "mov/app/project_layer_list_model.hpp"
#include "mov/app/selection.hpp"
#include "mov/app/timer.hpp"
#include "mov/app/to_list.hpp"
#include "mov/app/to_qstring.hpp"
#include "mov/core/hwm.hpp"
#include "mov/core/hwm_stats.hpp"
#include "mov/core/unit_system.hpp"
#include "mov/core/units.hpp"
#include "mov/view/hwm_plot.hpp"
#include "mov/view/hwm_ref.hpp"
#include "mov/view/layer_id.hpp"

namespace mov::app {

namespace {

[[nodiscard]] QPointF point_of(const view::PlotPlace& at) {
  return {at.across, 1.0 - at.up};
}
/// From end to end; empty without a line.
[[nodiscard]] QList<QPointF> line_of(
    const std::optional<view::PlotSegment>& line) {
  return line ? QList{point_of(line->from), point_of(line->to)}
              : QList<QPointF>{};
}

[[nodiscard]] HwmPlotLines lines_of(const QLocale& locale,
                                    const view::HwmPlot& plot) {
  if (not plot.axes) {
    return {};
  }
  const view::HwmAxes& axes = *plot.axes;
  const auto tick = [&](double value) {
    return HwmPlotTick{
        .share = axes.range.fraction_of(value),
        .text = chart_words::number(locale, value, axes.ticks.notation())};
  };
  return {.plotted = true,
          .ticks = to_list(axes.ticks.values() | std::views::transform(tick)),
          .regression = line_of(plot.regression),
          .band = to_list(plot.band | std::views::transform(point_of)),
          .band_upper = line_of(plot.band_limits[0]),
          .band_lower = line_of(plot.band_limits[1])};
}

[[nodiscard]] view::PlotStep plot_step(HwmPlotPanel::Step step) {
  switch (step) {
    case HwmPlotPanel::Step::Left:
      return view::PlotStep::left;
    case HwmPlotPanel::Step::Right:
      return view::PlotStep::right;
    case HwmPlotPanel::Step::Down:
      return view::PlotStep::down;
    case HwmPlotPanel::Step::Up:
      return view::PlotStep::up;
    case HwmPlotPanel::Step::First:
      return view::PlotStep::first;
    case HwmPlotPanel::Step::Last:
      return view::PlotStep::last;
  }
  std::unreachable();
}

}  // namespace

HwmPlotPanel::HwmPlotPanel(ProjectLayerListModel& layers, Selection& selection,
                           Hover& hover, TimerSource& timers, QObject* parent)
    : QObject{parent},
      layers_{layers},
      selection_{selection},
      hover_{hover},
      keys_rest_{timers.make_timer([this] { announce(); })} {
  QObject::connect(&layers_, &ProjectLayerListModel::layersChanged, this,
                   &HwmPlotPanel::update);
  QObject::connect(&layers_, &ProjectLayerListModel::unitsChanged, this,
                   &HwmPlotPanel::update);
  QObject::connect(&layers_, &ProjectLayerListModel::plotChanged, this,
                   &HwmPlotPanel::update);
  QObject::connect(&layers_, &ProjectLayerListModel::removed, this,
                   [this](view::LayerId gone) {
                     if (layer_ == gone) {
                       close();
                     }
                   });
  QObject::connect(&selection_, &Selection::changed, this,
                   &HwmPlotPanel::on_selected);
  QObject::connect(&hover_, &Hover::changed, this, &HwmPlotPanel::update_marks);
}

HwmPlotPanel::~HwmPlotPanel() = default;

void HwmPlotPanel::open(const LayerKey& layer) {
  if (layers_.marks(layer) != nullptr) {
    plot(layer.id());
  }
}

void HwmPlotPanel::openSelected() {
  if (const auto mark = selection_.mark()) {
    open(mark->layer);
  }
}

void HwmPlotPanel::close() {
  if (layer_) {
    stopPointing();
    plot(std::nullopt);
  }
}

void HwmPlotPanel::plot(std::optional<view::LayerId> layer) {
  const bool other = std::exchange(layer_, layer) != layer;
  update();
  if (other) {
    Q_EMIT activeChanged();
  }
}

const HwmLayer* HwmPlotPanel::marks() const noexcept {
  return layers_.marks(layer());
}

// Without a selection the map has nothing to show in the plot's place.
void HwmPlotPanel::on_selected() {
  if (selection_.active()) {
    close();
  }
  update_marks();
}

// ---- The settings ----

bool HwmPlotPanel::throughZero() const noexcept {
  return shown_.settings.intercept == core::Intercept::through_origin;
}

void HwmPlotPanel::setThroughZero(bool through_zero) {
  view::HwmPlotSettings settings = shown_.settings;
  settings.intercept =
      through_zero ? core::Intercept::through_origin : core::Intercept::free;
  set(settings);
}

int HwmPlotPanel::band() const noexcept {
  return shown_.settings.band
      .transform([](core::MarkBand band) { return static_cast<int>(band); })
      .value_or(0);
}

void HwmPlotPanel::setBand(int deviations) {
  constexpr std::array bands{core::MarkBand::one, core::MarkBand::two,
                             core::MarkBand::three};
  const auto* const found = std::ranges::find(
      bands, deviations,
      [](core::MarkBand band) { return static_cast<int>(band); });
  view::HwmPlotSettings settings = shown_.settings;
  settings.band = found != bands.end() ? std::optional{*found} : std::nullopt;
  set(settings);
}

void HwmPlotPanel::set(const view::HwmPlotSettings& settings) {
  if (layer_) {
    layers_.set_plot(*layer_, settings);
  }
}

// ---- The marks ----

std::optional<std::uint32_t> HwmPlotPanel::mark_of(
    const std::optional<view::Selected>& what) const {
  const std::optional<view::HwmRef> ref = view::selected_mark(what);
  return ref and ref->layer == layer_ ? std::optional{ref->mark} : std::nullopt;
}

void HwmPlotPanel::point(std::optional<std::uint32_t> mark) {
  hover_.point(Hover::By::plot,
               mark and layer_ ? std::optional<view::Selected>{view::HwmRef{
                                     .layer = *layer_, .mark = *mark}}
                               : std::nullopt);
}

void HwmPlotPanel::pointAt(const HwmPlotSurface* surface, double x, double y) {
  keys_rest_->stop();
  point(surface != nullptr ? surface->mark_at(x, y) : std::nullopt);
}

void HwmPlotPanel::step(Step step) {
  const HwmLayer* const plotted = marks();
  if (plotted == nullptr) {
    return;
  }
  const std::optional<std::uint32_t> from =
      mark_of(hover_.current()).or_else([this] {
        return mark_of(selection_.current());
      });
  if (const auto to = view::stepped_mark(plotted->data()->content.marks, from,
                                         plot_step(step))) {
    point(to);
    keys_rest_->start(announce_time);
  }
}

bool HwmPlotPanel::stopPointing() {
  keys_rest_->stop();
  const bool pointing = mark_of(hover_.current()).has_value();
  point(std::nullopt);
  return pointing;
}

bool HwmPlotPanel::choosePointed() {
  const std::optional<std::uint32_t> mark = mark_of(hover_.current());
  if (not mark or not layer_) {
    return false;
  }
  const view::HwmRef ref{.layer = *layer_, .mark = *mark};
  // This closes the plot, with the mark's card there already: without a card
  // in between the focus would leave for the map. A mark that is the selected
  // one is no change to follow.
  selection_.select(ref, Selection::Reveal::fly_to);
  close();
  return true;
}

HwmPlotMark HwmPlotPanel::told(
    const std::optional<view::Selected>& what) const {
  const HwmLayer* const plotted = marks();
  const std::optional<std::uint32_t> place = mark_of(what);
  if (plotted == nullptr or not place or not axes_) {
    return {};
  }
  const core::HighWaterMark& mark = plotted->data()->content.marks[*place];
  const auto* const wet = std::get_if<core::Wet>(&mark.modeled);
  const std::optional<view::PlotPlace> at = axes_->place(mark);
  if (wet == nullptr or not at) {
    return {};
  }
  const QLocale locale;
  return {.shown = true,
          .at = point_of(*at),
          .hwm_class = HwmClass{plotted->payload().categories()[*place]},
          .name = hwm_words::name(locale, *place),
          .observed = hwm_words::height(locale, mark.observed, axes_->unit),
          .modeled = hwm_words::height(locale, wet->elevation, axes_->unit),
          .error = hwm_words::error(locale, wet->elevation - mark.observed,
                                    axes_->unit)};
}

void HwmPlotPanel::announce() {
  if (pointed_.shown) {
    Q_EMIT announced(QStringLiteral("%1, observed %2, modeled %3, error %4")
                         .arg(pointed_.name, pointed_.observed,
                              pointed_.modeled, pointed_.error));
  }
}

// ---- What is shown ----

void HwmPlotPanel::update_marks() {
  HwmPlotMark pointed = told(hover_.current());
  HwmPlotMark chosen = told(selection_.current());
  if (pointed != pointed_ or chosen != chosen_) {
    pointed_ = std::move(pointed);
    chosen_ = std::move(chosen);
    Q_EMIT marksChanged();
  }
}

void HwmPlotPanel::update() {
  const HwmLayer* const plotted = marks();
  Shown shown;
  std::optional<HwmPlotContent> content;
  axes_.reset();
  if (plotted != nullptr) {
    const QLocale locale;
    const core::LengthUnit unit = core::units_of(layers_.units()).length;
    const HwmData& data = *plotted->data();
    const view::HwmPlot plot =
        view::hwm_plot(data.totals, plotted->plot(), unit);
    // The layer of marks() is there.
    const ProjectLayer* const layer = layers_.find(plotted->id());
    assert(layer != nullptr);
    axes_ = plot.axes;
    shown = {.title = layer->name,
             .facts = layer_words::facts(locale, *layer),
             .unit = to_qstring(core::symbol(unit)),
             .statistics =
                 hwm_plot_words::statistics(locale, data.totals, plot, unit),
             .problem = plot.stats ? QString{}
                                   : hwm_plot_words::problem(
                                         locale, plot.stats.error(),
                                         plotted->plot().intercept),
             .equation = plot.stats ? hwm_plot_words::equation(
                                          locale, plot.stats->fit, unit)
                                    : QString{},
             .lines = lines_of(locale, plot),
             .legend = legend_of(locale, plotted->payload(), unit),
             .description = {},
             .settings = plotted->plot()};
    shown.description = QStringLiteral("%1. %2").arg(
        shown.facts, shown.problem.isEmpty()
                         ? QStringLiteral("Regression, %1").arg(shown.equation)
                         : shown.problem);
    content = plot.axes.transform([&](const view::HwmAxes& axes) {
      return HwmPlotContent{.data = plotted->data(),
                            .payload = plotted->shared_payload(),
                            .axes = axes};
    });
  }
  card_.show(content);
  expanded_.show(std::move(content));
  if (shown != shown_) {
    shown_ = std::move(shown);
    Q_EMIT changed();
  }
  update_marks();
}

}  // namespace mov::app
