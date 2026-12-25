// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <chrono>
#include <functional>
#include <memory>

#include "mov/app/timer.hpp"

class QQuickWindow;

namespace mov::ui {

class FramePacer;

/// The timers of what is drawn: a zero delay ends once the window's next frame
/// begins, before that frame is laid out (docs/chart-design.md §6.1, K3). So
/// an app::ChartSurface, which arms one when it has something to compute,
/// computes once a frame however many inputs came: a mouse of 1000 Hz moves
/// eight to sixteen times between two frames, and with a plain zero timer
/// each of these moves would be drawn, all but the last of them for nobody.
/// The frame that ends the delay shows what the callback changed. A zero delay
/// that the callback starts ends in that frame too, up to eight times; further
/// ones are left to the next frame, with a warning, so that a chart that never
/// settles does not hold up the event loop.
///
/// Other delays are `timers`' own. So is a zero delay while there are no
/// frames: before follow(), and with the window hidden, minimized or gone. If
/// a window that shows itself draws none for longest_wait, the delay ends then.
///
/// GUI thread. Its timers and the window may outlive it, but it must not be
/// destroyed from a timer's callback.
class FrameTimerSource final : public app::TimerSource {
 public:
  static constexpr std::chrono::milliseconds longest_wait{100};

  /// `timers` must outlive this object.
  explicit FrameTimerSource(app::TimerSource& timers);
  FrameTimerSource(const FrameTimerSource&) = delete;
  FrameTimerSource& operator=(const FrameTimerSource&) = delete;
  FrameTimerSource(FrameTimerSource&&) = delete;
  FrameTimerSource& operator=(FrameTimerSource&&) = delete;
  ~FrameTimerSource() override;

  /// Zero delays end in `window`'s frames from here on.
  void follow(QQuickWindow& window);

  [[nodiscard]] std::unique_ptr<app::Timer> make_timer(
      std::function<void()> on_fire) override;

 private:
  app::TimerSource* timers_;
  std::unique_ptr<FramePacer> pacer_;
};

}  // namespace mov::ui
