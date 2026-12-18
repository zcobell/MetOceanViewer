// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The frame log of the hidden GUI benchmarks (bench_catalog_refresh.cpp,
// bench_map_layers.cpp): a window's GUI-thread frames, its event loop's
// stalls and the longest dispatch (TimedApplication), reported per phase
// as one JSON line. Measures only; asserts nothing.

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
#include <string>
#include <vector>

#include "timed_application.hpp"

namespace mov::test {

using Ms = std::chrono::duration<double, std::milli>;

/// The GUI thread's frames and its event loop's longest stall.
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
    // Where frames are swapped: the GUI thread (basic loop) or a render
    // thread (threaded loop).
    QObject::connect(
        &window, &QQuickWindow::frameSwapped, &window,
        [this, gui = QThread::currentThread()] {
          (QThread::currentThread() == gui ? swaps_on_gui_ : swaps_elsewhere_)
              .fetch_add(1);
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

  /// The frame intervals and the loop's stalls between `from` and `to`,
  /// and the longest dispatch since the last report (or the log's start).
  void report(const std::string& phase, qint64 from, qint64 to) const {
    const auto longest = mov::test::TimedApplication::stop_timing();
    mov::test::TimedApplication::start_timing();
    const auto intervals = gaps(frames_, from, to);
    const auto stalls = gaps(beats_, from, to);
    const auto pct = [](const std::vector<double>& v, double p) {
      if (v.empty()) {
        return 0.0;
      }
      const auto i =
          static_cast<std::size_t>(p * static_cast<double>(v.size() - 1));
      return v[i];
    };
    const auto over = [&](double ms) {
      return std::ranges::count_if(intervals,
                                   [ms](double v) { return v > ms; });
    };
    std::cout << std::format(
        "{{\"phase\":\"{}\",\"seconds\":{:.2f},\"frames\":{},"
        "\"frame_ms\":{{\"p50\":{:.1f},\"p95\":{:.1f},\"p99\":{:.1f},"
        "\"max\":{:.1f}}},\"frames_over_33ms\":{},\"frames_over_50ms\":{},"
        "\"loop_stall_max_ms\":{:.1f},\"dispatch_max_ms\":{:.1f},"
        "\"dispatch_max_receiver\":\"{}\",\"dispatch_max_event\":\"{}\","
        "\"render_thread\":\"{}\"}}\n",
        phase, Ms{std::chrono::nanoseconds{to - from}}.count() / 1000.0,
        intervals.size(), pct(intervals, 0.50), pct(intervals, 0.95),
        pct(intervals, 0.99), intervals.empty() ? 0.0 : intervals.back(),
        over(33.4), over(50.0), stalls.empty() ? 0.0 : stalls.back(),
        Ms{std::chrono::nanoseconds{longest.nanoseconds}}.count(),
        longest.receiver.toStdString(), longest.event.toStdString(),
        render_thread());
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
  std::atomic<int> swaps_on_gui_{0};
  std::atomic<int> swaps_elsewhere_{0};
};

}  // namespace mov::test
