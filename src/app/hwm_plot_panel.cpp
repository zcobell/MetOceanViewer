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
#include "mov/app/hwm_plot_keys.hpp"
#include "mov/app/hwm_plot_shown.hpp"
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
#include "mov/core/filter_map.hpp"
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
  const view::HwmBand band = plot.band.value_or(view::HwmBand{});
  const auto tick = [&](double value) {
    return HwmPlotTick{
        .share = axes.range.fraction_of(value),
        .text = chart_words::number(locale, value, axes.ticks.notation())};
  };
  return {.plotted = true,
          .ticks = to_list(axes.ticks.values() | std::views::transform(tick)),
          .agreement = {{0.0, 1.0}, {1.0, 0.0}},
          .regression = line_of(plot.regression),
          .band = to_list(band.outline | std::views::transform(point_of)),
          .band_upper = line_of(band.upper),
          .band_lower = line_of(band.lower)};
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
  QObject::connect(&layers_, &ProjectLayerListModel::plotSettingsChanged, this,
                   &HwmPlotPanel::update);
  QObject::connect(&selection_, &Selection::changed, this,
                   &HwmPlotPanel::update_marks);
  // After changed(), so that what was chosen has its card already: without one
  // in between, the focus would leave for the map.
  QObject::connect(&selection_, &Selection::chosen, this, &HwmPlotPanel::close);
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
    plot(std::nullopt);
  }
}

void HwmPlotPanel::plot(std::optional<view::LayerId> layer) {
  if (layer == layer_) {
    return;
  }
  // The mark is the other layer's.
  stopPointing();
  layer_ = layer;
  update();
  Q_EMIT activeChanged();
}

const HwmLayer* HwmPlotPanel::plotted_layer() const noexcept {
  return layers_.marks(layer());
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
  view::HwmPlotSettings settings = shown_.settings;
  settings.band = core::find_map(bands, [deviations](core::MarkBand band) {
    return static_cast<int>(band) == deviations ? std::optional{band}
                                                : std::nullopt;
  });
  set(settings);
}

void HwmPlotPanel::set(const view::HwmPlotSettings& settings) {
  if (layer_) {
    layers_.set_plot_settings(*layer_, settings);
  }
}

// ---- The marks ----

std::optional<std::uint32_t> HwmPlotPanel::mark_of(
    const std::optional<view::Selected>& what) const {
  const std::optional<view::HwmRef> ref = view::selected_mark(what);
  return ref and ref->layer == layer_ ? std::optional{ref->mark} : std::nullopt;
}

std::optional<std::uint32_t> HwmPlotPanel::own_mark() const {
  return mark_of(hover_.pointed_by(Hover::By::plot));
}

void HwmPlotPanel::point(std::optional<std::uint32_t> mark, bool by_keys) {
  const bool walks = mark.has_value() and by_keys;
  const bool other = std::exchange(walking_, walks) != walks;
  hover_.point(Hover::By::plot,
               mark and layer_ ? std::optional<view::Selected>{view::HwmRef{
                                     .layer = *layer_, .mark = *mark}}
                               : std::nullopt);
  if (other) {
    Q_EMIT marksChanged();
  }
}

void HwmPlotPanel::pointAt(const HwmPlotSurface* surface, double x, double y) {
  keys_rest_->stop();
  point(surface != nullptr ? surface->mark_at(x, y) : std::nullopt, false);
}

void HwmPlotPanel::step(Step step) {
  const HwmLayer* const plotted = plotted_layer();
  if (plotted == nullptr) {
    return;
  }
  const std::optional<std::uint32_t> from =
      own_mark().or_else([this] { return mark_of(selection_.current()); });
  if (const auto to = view::stepped_mark(plotted->data()->content.marks, from,
                                         plot_step(step))) {
    point(to, true);
    keys_rest_->start(announce_time);
  }
}

bool HwmPlotPanel::stopPointing() {
  keys_rest_->stop();
  const bool pointing = own_mark().has_value();
  point(std::nullopt, false);
  return pointing;
}

bool HwmPlotPanel::choosePointed() {
  const std::optional<std::uint32_t> mark = own_mark();
  if (not mark or not layer_) {
    return false;
  }
  selection_.select(view::HwmRef{.layer = *layer_, .mark = *mark},
                    Selection::Reveal::fly_to);
  return true;
}

HwmPlotMark HwmPlotPanel::described(
    const std::optional<view::Selected>& what) const {
  const std::optional<std::uint32_t> place = mark_of(what);
  if (not place or not layer_ or not content_) {
    return {};
  }
  const std::optional<HwmAt> found =
      layers_.mark({.layer = *layer_, .mark = *place});
  if (not found) {
    return {};
  }
  const core::HighWaterMark& mark = *found->mark;
  const auto* const wet = std::get_if<core::Wet>(&mark.modeled);
  const view::HwmAxes& axes = content_->axes;
  const std::optional<view::PlotPlace> at = axes.place(mark);
  if (wet == nullptr or not at) {
    return {};
  }
  const QLocale locale;
  return {.shown = true,
          .at = point_of(*at),
          .hwm_class = HwmClass{found->category},
          .name = hwm_words::name(locale, *place),
          .observed = hwm_words::height(locale, mark.observed, axes.unit),
          .modeled = hwm_words::height(locale, wet->elevation, axes.unit),
          .error = hwm_words::error(locale, wet->elevation - mark.observed,
                                    axes.unit)};
}

void HwmPlotPanel::announce() {
  // Its own: the pointer may have gone to a mark on the map meanwhile.
  const HwmPlotMark mark = described(hover_.pointed_by(Hover::By::plot));
  if (mark.shown) {
    Q_EMIT announced(
        QStringLiteral("%1, observed %2, modeled %3, error %4")
            .arg(mark.name, mark.observed, mark.modeled, mark.error));
  }
}

// ---- What is shown ----

std::optional<HwmPlotted> HwmPlotPanel::plotted() const {
  // update() sets both.
  return content_.transform([this](const HwmPlotContent& content) {
    return HwmPlotted{.shown = shown_, .content = content};
  });
}

void HwmPlotPanel::update_marks() {
  HwmPlotMark pointed = described(hover_.current());
  HwmPlotMark chosen = described(selection_.current());
  if (pointed != pointed_ or chosen != chosen_) {
    pointed_ = std::move(pointed);
    chosen_ = std::move(chosen);
    Q_EMIT marksChanged();
  }
}

HwmPlotShown HwmPlotPanel::shown_of(const HwmLayer& layer,
                                    const view::HwmPlot& plot) const {
  const QLocale locale;
  const core::LengthUnit unit = core::units_of(layers_.units()).length;
  const view::HwmPlotSettings& settings = layer.plot_settings();
  // It is in the list, which gave it.
  const ProjectLayer* const row = layers_.find(layer.id());
  assert(row != nullptr);
  const QString facts = layer_words::facts(locale, *row);
  const QString problem =
      plot.stats ? QString{}
                 : hwm_plot_words::problem(locale, plot.stats.error(),
                                           settings.intercept);
  const HwmPlotKeys keys =
      hwm_plot_keys::keys(locale, plot, settings.band, unit);
  const QList<HwmLegendRow> legend = legend_of(locale, layer.payload(), unit);
  return {
      .title = row->name,
      .facts = facts,
      .unit = to_qstring(core::symbol(unit)),
      .statistics =
          hwm_plot_words::statistics(locale, layer.data()->totals, plot, unit),
      .problem = problem,
      .keys = keys,
      .lines = lines_of(locale, plot),
      .classes = to_list(legend | std::views::filter([](const HwmLegendRow& r) {
                           return not r.hwm_class.dry();
                         })),
      .description = QStringLiteral("%1. %2").arg(
          facts, plot.stats ? keys.regression : problem),
      .settings = settings};
}

void HwmPlotPanel::update() {
  const HwmLayer* const plotted = plotted_layer();
  if (plotted == nullptr and layer_) {
    // The layer is gone, or the list has others now.
    close();
    return;
  }
  const std::optional<view::HwmPlot> plot =
      plotted == nullptr
          ? std::nullopt
          : std::optional{view::hwm_plot(
                plotted->data()->totals, plotted->plot_settings(),
                core::units_of(layers_.units()).length)};
  HwmPlotShown shown = plot ? shown_of(*plotted, *plot) : HwmPlotShown{};
  content_ = plot.and_then(&view::HwmPlot::axes)
                 .transform([plotted](const view::HwmAxes& axes) {
                   return HwmPlotContent{.data = plotted->data(),
                                         .payload = plotted->shared_payload(),
                                         .axes = axes};
                 });
  card_.show(content_);
  expanded_.show(content_);
  if (shown != shown_) {
    shown_ = std::move(shown);
    Q_EMIT changed();
  }
  update_marks();
}

}  // namespace mov::app
