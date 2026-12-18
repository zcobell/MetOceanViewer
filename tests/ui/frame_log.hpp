// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The frame log of the hidden GUI benchmarks (bench_catalog_refresh.cpp,
// bench_map_layers.cpp): a window's GUI-thread frames, its event loop's
// stalls, the longest dispatch (TimedApplication), and from the thread that
// renders, each frame's scene-graph sync (the GUI thread waits for it),
// render and swap; reported per phase as one JSON line. Measures only;
// asserts nothing.
//
// "gui_frame_interval_ms" is the time between consecutive afterAnimating
// on the GUI thread: when nothing changes no frame is made, so an interval
// includes idle time; it measures a stall only while frames are continuous
// (a pan). "loop_stall_max_ms" (a 2 ms heartbeat's longest gap) and the
// sync, render and swap times do not depend on that.

#include <QElapsedTimer>
#include <QObject>
#include <QQuickWindow>
#include <QThread>
#include <QTimer>
#include <QtTypes>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <format>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "timed_application.hpp"

namespace mov::test {

using Ms = std::chrono::duration<double, std::milli>;

/// One frame of the render loop, stamped on the thread that renders it.
struct RenderedFrame {
  qint64 sync_began;
  qint64 sync_ended;
  qint64 rendered;  // afterRendering
  qint64 swapped;   // frameSwapped
};

/// The GUI thread's frames, its event loop's longest stall, and the render
/// loop's frames.
class FrameLog {
 public:
  explicit FrameLog(QQuickWindow& window) {
    clock_.start();
    QObject::connect(&window, &QQuickWindow::afterAnimating, &window,
                     [this] { frames_.push_back(clock_.nsecsElapsed()); });
    // A 2 ms heartbeat: how long the event loop went without turning.
    heartbeat_.setTimerType(Qt::PreciseTimer);
    heartbeat_.setInterval(2);
    QObject::connect(&heartbeat_, &QTimer::timeout, &heartbeat_,
                     [this] { beats_.push_back(clock_.nsecsElapsed()); });
    heartbeat_.start();
    // On the thread that renders (direct connections): the GUI thread in
    // the basic loop, a render thread in the threaded one.
    QObject::connect(
        &window, &QQuickWindow::beforeSynchronizing, &window,
        [this] {
          const std::scoped_lock lock{mutex_};
          current_ = RenderedFrame{.sync_began = clock_.nsecsElapsed(),
                                   .sync_ended = 0,
                                   .rendered = 0,
                                   .swapped = 0};
        },
        Qt::DirectConnection);
    QObject::connect(
        &window, &QQuickWindow::afterSynchronizing, &window,
        [this] {
          const std::scoped_lock lock{mutex_};
          current_.sync_ended = clock_.nsecsElapsed();
        },
        Qt::DirectConnection);
    QObject::connect(
        &window, &QQuickWindow::afterRendering, &window,
        [this] {
          const std::scoped_lock lock{mutex_};
          current_.rendered = clock_.nsecsElapsed();
        },
        Qt::DirectConnection);
    QObject::connect(
        &window, &QQuickWindow::frameSwapped, &window,
        [this, gui = QThread::currentThread()] {
          (QThread::currentThread() == gui ? swaps_on_gui_ : swaps_elsewhere_)
              .fetch_add(1);
          const std::scoped_lock lock{mutex_};
          current_.swapped = clock_.nsecsElapsed();
          if (current_.sync_ended > 0 and current_.rendered > 0) {
            rendered_.push_back(current_);
          }
          current_ = {};
        },
        Qt::DirectConnection);
    mov::test::TimedApplication::start_timing();
  }

  FrameLog(const FrameLog&) = delete;
  FrameLog& operator=(const FrameLog&) = delete;
  FrameLog(FrameLog&&) = delete;
  FrameLog& operator=(FrameLog&&) = delete;
  ~FrameLog() { (void)mov::test::TimedApplication::stop_timing(); }

  /// "gui", "render" or "mixed": the threads frameSwapped came from.
  [[nodiscard]] std::string render_thread() const {
    const bool gui = swaps_on_gui_.load() > 0;
    const bool other = swaps_elsewhere_.load() > 0;
    return gui and other ? "mixed" : gui ? "gui" : other ? "render" : "none";
  }

  [[nodiscard]] qint64 now() const { return clock_.nsecsElapsed(); }

  /// The start of a phase: now(), and the longest dispatch is timed from
  /// here, so the report of [mark(), to] covers the same window.
  [[nodiscard]] qint64 mark() const {
    (void)mov::test::TimedApplication::stop_timing();
    mov::test::TimedApplication::start_timing();
    return now();
  }

  /// The first rendered frame whose sync began at or after `at`: the frame
  /// that applied what the GUI thread changed at `at`.
  [[nodiscard]] std::optional<RenderedFrame> first_frame_after(qint64 at) {
    const std::scoped_lock lock{mutex_};
    const auto found = std::ranges::find_if(
        rendered_,
        [at](const RenderedFrame& frame) { return frame.sync_began >= at; });
    return found == rendered_.end() ? std::nullopt
                                    : std::optional<RenderedFrame>{*found};
  }

  /// The GUI frame intervals, the loop's stalls and the rendered frames
  /// between `from` and `to`, and the longest dispatch since the last
  /// mark() or report() (or the log's start).
  void report(const std::string& phase, qint64 from, qint64 to) {
    const auto longest = mov::test::TimedApplication::stop_timing();
    mov::test::TimedApplication::start_timing();
    const auto intervals = gaps(frames_, from, to);
    const auto stalls = gaps(beats_, from, to);
    std::vector<double> syncs;
    std::vector<double> renders;
    std::vector<double> swaps;
    {
      const std::scoped_lock lock{mutex_};
      for (const RenderedFrame& frame : rendered_) {
        if (frame.sync_began >= from and frame.swapped <= to) {
          syncs.push_back(ms(frame.sync_ended - frame.sync_began));
          renders.push_back(ms(frame.rendered - frame.sync_ended));
          swaps.push_back(ms(frame.swapped - frame.rendered));
        }
      }
    }
    std::ranges::sort(syncs);
    std::ranges::sort(renders);
    std::ranges::sort(swaps);
    const auto pct = [](const std::vector<double>& v, double p) {
      if (v.empty()) {
        return 0.0;
      }
      const auto i =
          static_cast<std::size_t>(p * static_cast<double>(v.size() - 1));
      return v[i];
    };
    const auto max = [](const std::vector<double>& v) {
      return v.empty() ? 0.0 : v.back();
    };
    const auto over = [&](double limit) {
      return std::ranges::count_if(intervals,
                                   [limit](double v) { return v > limit; });
    };
    std::cout << std::format(
        "{{\"phase\":\"{}\",\"seconds\":{:.2f},\"gui_frames\":{},"
        "\"gui_frame_interval_ms\":{{\"p50\":{:.1f},\"p95\":{:.1f},"
        "\"p99\":{:.1f},\"max\":{:.1f}}},\"intervals_over_33ms\":{},"
        "\"intervals_over_50ms\":{},\"loop_stall_max_ms\":{:.1f},"
        "\"dispatch_max_ms\":{:.1f},\"dispatch_max_receiver\":\"{}\","
        "\"dispatch_max_event\":\"{}\",\"rendered_frames\":{},"
        "\"sync_ms\":{{\"p50\":{:.1f},\"max\":{:.1f}}},"
        "\"render_ms\":{{\"p50\":{:.1f},\"max\":{:.1f}}},"
        "\"swap_ms\":{{\"p50\":{:.1f},\"max\":{:.1f}}},"
        "\"render_thread\":\"{}\"}}\n",
        phase, ms(to - from) / 1000.0, intervals.size(), pct(intervals, 0.50),
        pct(intervals, 0.95), pct(intervals, 0.99), max(intervals), over(33.4),
        over(50.0), max(stalls),
        Ms{std::chrono::nanoseconds{longest.nanoseconds}}.count(),
        longest.receiver.toStdString(), longest.event.toStdString(),
        syncs.size(), pct(syncs, 0.5), max(syncs), pct(renders, 0.5),
        max(renders), pct(swaps, 0.5), max(swaps), render_thread());
  }

  /// Nanoseconds as milliseconds.
  [[nodiscard]] static double ms(qint64 nanoseconds) {
    return Ms{std::chrono::nanoseconds{nanoseconds}}.count();
  }

 private:
  /// The sorted gaps between consecutive stamps in [from, to].
  [[nodiscard]] static std::vector<double> gaps(const std::vector<qint64>& at,
                                                qint64 from, qint64 to) {
    std::vector<double> out;
    for (std::size_t i = 1; i < at.size(); ++i) {
      if (at[i - 1] >= from and at[i] <= to) {
        out.push_back(Ms{std::chrono::nanoseconds{at[i] - at[i - 1]}}.count());
      }
    }
    std::ranges::sort(out);
    return out;
  }

  QElapsedTimer clock_;
  QTimer heartbeat_;
  std::vector<qint64> frames_;
  std::vector<qint64> beats_;
  std::mutex mutex_;
  RenderedFrame current_{};
  std::vector<RenderedFrame> rendered_;
  std::atomic<int> swaps_on_gui_{0};
  std::atomic<int> swaps_elsewhere_{0};
};

}  // namespace mov::test
