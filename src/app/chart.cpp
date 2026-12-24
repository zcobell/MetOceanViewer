// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart.hpp"

#include <QLocale>
#include <QObject>
#include <QString>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {
namespace {

using core::Time;

[[nodiscard]] std::vector<bool> first_visibility(
    std::span<const ChartSeries> series) {
  return core::to_vector(series |
                         std::views::transform(&ChartSeries::starts_visible));
}

/// Keep's rule: whether two contents' series are the same one.
[[nodiscard]] bool same_series(const ChartSeries& a, const ChartSeries& b) {
  return a.owner == b.owner and a.label == b.label and
         a.series->role() == b.series->role() and
         a.series->series().meta().quantity() ==
             b.series->series().meta().quantity();
}

/// Each series of `next` as visible as it was among `before`, a new one as it
/// starts.
[[nodiscard]] std::vector<bool> kept_visibility(
    std::span<const ChartSeries> next, std::span<const ChartSeries> before,
    const std::vector<bool>& visible) {
  return core::to_vector(
      next | std::views::transform([&](const ChartSeries& s) -> bool {
        const auto was = std::ranges::find_if(
            before, [&](const ChartSeries& b) { return same_series(b, s); });
        return was == before.end()
                   ? s.starts_visible
                   : visible[static_cast<std::size_t>(was - before.begin())];
      }));
}

/// `viewport` moved into the content's span; the whole span without one.
[[nodiscard]] std::optional<view::Viewport> viewport_over(
    const ChartContent& content,
    const std::optional<view::Viewport>& viewport) {
  if (not content.span()) {
    return std::nullopt;
  }
  const auto step = content.smallest_step();
  return viewport ? viewport->clamped_into(*content.span(), step)
                  : view::Viewport::make(*content.span(), step);
}

}  // namespace

Chart::Chart(const Clock& clock, TimerSource& timers, QObject* parent)
    : QObject{parent},
      clock_{&clock},
      settled_{timers.make_timer([this] { describeNow(); })},
      minute_{timers.make_timer([this] {
        follow_now();
        Q_EMIT nowChanged();
      })},
      panel_{std::make_unique<ChartSurface>(*this, timers,
                                            ChartSurface::max_panel_panes)},
      expanded_{std::make_unique<ChartSurface>(*this, timers, std::nullopt)} {}

Chart::~Chart() = default;

void Chart::set_content(ChartContent content, const ContentPolicy& policy) {
  struct View {
    std::vector<bool> visible;
    std::optional<view::Viewport> viewport;
  };
  View next = std::visit(
      core::Overloaded{
          [&](Keep) {
            return View{.visible = kept_visibility(content.series(),
                                                   content_.series(), visible_),
                        .viewport = viewport_over(content, viewport_)};
          },
          [&](Reset) {
            return View{.visible = first_visibility(content.series()),
                        .viewport = viewport_over(content, std::nullopt)};
          },
          [&](const Restore& r) {
            return View{
                .visible = r.state.visible.size() == content.series().size()
                               ? r.state.visible
                               : first_visibility(content.series()),
                .viewport = viewport_over(content, r.state.viewport)};
          }},
      policy);
  content_ = std::move(content);
  visible_ = std::move(next.visible);
  viewport_ = next.viewport;
  follow_now();
  const bool described = refresh_description();
  Q_EMIT contentChanged();
  if (described) {
    Q_EMIT descriptionChanged();
  }
}

std::optional<ChartState> Chart::state() const {
  if (not viewport_) {
    return std::nullopt;
  }
  return ChartState{.viewport = *viewport_, .visible = visible_};
}

void Chart::setVisible(int index, bool visible) {
  if (index < 0 or static_cast<std::size_t>(index) >= visible_.size() or
      visible_[static_cast<std::size_t>(index)] == visible) {
    return;
  }
  visible_[static_cast<std::size_t>(index)] = visible;
  const bool described = refresh_description();
  Q_EMIT visibilityChanged(index);
  if (described) {
    Q_EMIT descriptionChanged();
  }
}

void Chart::zoomAt(double fraction, double factor) {
  if (viewport_) {
    show_window(viewport_->zoomed(viewport_->time_at(fraction), factor));
  }
}

void Chart::panBy(double fraction) {
  if (viewport_) {
    show_window(viewport_->panned_by_fraction(fraction));
  }
}

void Chart::panToStart() {
  if (viewport_) {
    show_window(viewport_->panned(Time::duration::min()));
  }
}

void Chart::panToEnd() {
  if (viewport_) {
    show_window(viewport_->panned(Time::duration::max()));
  }
}

void Chart::resetZoom() {
  if (viewport_) {
    show_window(viewport_->reset());
  }
}

void Chart::bring_into_window(Time at) {
  if (not viewport_ or viewport_->window().contains(at)) {
    return;
  }
  const bool later = at >= viewport_->window().end();
  const view::Viewport half = viewport_->panned_by_fraction(later ? 0.5 : -0.5);
  if (half.window().contains(at)) {
    show_window(half);
    return;
  }
  // Inside the span, where no difference of two times overflows.
  const Time target =
      std::clamp(at, viewport_->span().begin(), viewport_->span().end());
  show_window(viewport_->panned(target - viewport_->time_at(0.5)));
}

void Chart::describeNow() {
  if (refresh_description()) {
    Q_EMIT descriptionChanged();
  }
}

void Chart::show_window(const view::Viewport& next) {
  if (next == viewport_) {
    return;
  }
  viewport_ = next;
  settled_->start(settle_time);
  Q_EMIT viewportChanged();
}

bool Chart::refresh_description() {
  settled_->stop();
  QString next = viewport_
                     ? chart_words::description(QLocale{}, content_, visible_,
                                                viewport_->window())
                     : QString{};
  return std::exchange(description_, next) != next;
}

void Chart::follow_now() {
  if (viewport_ and now() < viewport_->span().end()) {
    minute_->start(now_step);
  } else {
    minute_->stop();
  }
}

}  // namespace mov::app
