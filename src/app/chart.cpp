// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "mov/app/chart.hpp"

#include <QList>
#include <QLocale>
#include <QObject>
#include <QString>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "mov/app/chart_color.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/chart_words.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"
#include "mov/core/filter_map.hpp"
#include "mov/core/overloaded.hpp"
#include "mov/core/time.hpp"
#include "mov/core/to_vector.hpp"
#include "mov/view/compare_slot.hpp"
#include "mov/view/viewport.hpp"

namespace mov::app {
namespace {

using core::Time;

[[nodiscard]] std::vector<bool> first_visibility(
    std::span<const ChartSeries> series) {
  return core::to_vector(series |
                         std::views::transform(&ChartSeries::starts_visible));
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
      expanded_{std::make_unique<ChartSurface>(*this, timers, std::nullopt)} {
  connect(expanded_.get(), &ChartSurface::activeChanged, this,
          &Chart::imageLayoutChanged);
  connect(expanded_.get(), &ChartSurface::stackedChanged, this,
          &Chart::imageLayoutChanged);
}

Chart::~Chart() = default;

PaneLayout Chart::image_layout() const {
  return expanded_->active() and expanded_->stacked() ? PaneLayout::stacked
                                                      : PaneLayout::overlay;
}

void Chart::set_content(ChartContent content, const ContentPolicy& policy) {
  Q_EMIT contentAboutToChange();
  // Only from here on is the old state read: a slot may have changed it.
  struct View {
    std::vector<bool> visible;
    std::optional<view::Viewport> viewport;
  };
  View next = std::visit(
      core::Overloaded{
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
  if (const auto* const left = std::get_if<Restore>(&policy)) {
    // The surfaces are contentChanged's first listeners and move these to a
    // sample of the new content.
    panel_->restore_keyed(left->state.keyed);
  }
  follow_now();
  const bool described = refresh_description();
  find_debuts();
  Q_EMIT contentChanged();
  if (described) {
    Q_EMIT descriptionChanged();
  }
}

void Chart::find_debuts() {
  std::vector<int> unseen =
      core::filter_map(content_.series(), [this](const ChartSeries& s) {
        return s.debut and s.debut->serial > seen_debut_
                   ? std::optional{s.debut->serial}
                   : std::nullopt;
      });
  std::ranges::sort(unseen);
  const auto twice = std::ranges::unique(unseen);
  const QList<int> next(unseen.begin(), twice.begin());
  if (std::exchange(unseen_debuts_, next) != next) {
    Q_EMIT debutsChanged();
  }
}

void Chart::seeDebuts() {
  seen_debut_ = debuts_;
  find_debuts();
}

std::optional<ChartState> Chart::state() const {
  if (not viewport_) {
    return std::nullopt;
  }
  return ChartState{
      .viewport = *viewport_, .visible = visible_, .keyed = panel_->keyed()};
}

void Chart::setVisible(int index, bool visible) {
  if (index < 0 or static_cast<std::size_t>(index) >= visible_.size() or
      visible_[static_cast<std::size_t>(index)] == visible) {
    return;
  }
  std::vector<bool> next = visible_;
  next[static_cast<std::size_t>(index)] = visible;
  set_visibility(std::move(next));
}

void Chart::set_visibility(std::vector<bool> visible) {
  assert(visible.size() == visible_.size());
  if (visible == visible_) {
    return;
  }
  visible_ = std::move(visible);
  const bool described = refresh_description();
  Q_EMIT visibilityChanged();
  if (described) {
    Q_EMIT descriptionChanged();
  }
}

void Chart::set_highlighted(std::optional<view::CompareSlot> slot) {
  if (std::exchange(highlighted_, slot) != slot) {
    Q_EMIT highlightedChanged();
  }
}

QString Chart::highlightedLetter() const {
  return highlighted_ ? letter_of(*highlighted_) : QString{};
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

void Chart::panStartTo(qint64 start_ms) {
  if (viewport_) {
    show_window(viewport_->starting_at(Time{Time::duration{start_ms}}));
  }
}

void Chart::setWindowStart(qint64 start_ms) {
  if (viewport_) {
    show_window(viewport_->with_start(Time{Time::duration{start_ms}}));
  }
}

void Chart::setWindowEnd(qint64 end_ms) {
  if (viewport_) {
    show_window(viewport_->with_end(Time{Time::duration{end_ms}}));
  }
}

void Chart::set_window(const core::TimeRange& window) {
  if (viewport_) {
    show_window(
        viewport_->reset().with_start(window.begin()).with_end(window.end()));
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
  const QString next =
      viewport_ ? chart_words::description(QLocale{}, content_, visible_,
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
