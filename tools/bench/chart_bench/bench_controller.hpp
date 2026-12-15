// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QtQmlIntegration/qqmlintegration.h>

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "bench_core.hpp"
#include "chart_data.hpp"
#include "m4.hpp"

class QQuickWindow;

namespace mov::bench {

/// What the graphics API says about the GPU (QRhi::driverInfo), read on the
/// render thread once the scene graph exists.
struct DeviceInfo {
  QString api;          ///< QRhi::backendName(): OpenGL, D3D11, Metal, ...
  QString name;         ///< the adapter or renderer name
  DeviceType reported;  ///< as the driver reports it
  DeviceType type;      ///< classify_device(reported, name)
  std::uint64_t vendor_id;
  std::uint64_t device_id;
  QString driver;  ///< GL_VERSION on OpenGL; empty elsewhere
};

/// Runs the benchmark in one window: for each scenario it generates the data,
/// then for each run loads it (first-frame time), plays the scripted zoom and
/// pan unmeasured (warm-up) and then measured, and prints the run's JSON line
/// on stdout and a summary on stderr. Quits the application when done (exit
/// code 0), or with exit code 3 if a run stalls for 300 s.
///
/// Frame times come from the window's render thread: the interval between
/// consecutive frameSwapped signals (what the user sees, GUI-thread work
/// included), the render thread's share (beforeSynchronizing to
/// frameSwapped) and, where the backend has timestamps, the GPU time.
///
/// Threads: the object lives on the GUI thread. The render thread touches only
/// `sync_start_` and `gpu_ms_` (render thread only) and hands everything else
/// over with queued calls, so no state is shared.
class BenchController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Created by the benchmark")
  Q_PROPERTY(mov::bench::ChartData* data READ data CONSTANT FINAL)
  Q_PROPERTY(double viewFirstMs READ viewFirstMs NOTIFY viewChanged FINAL)
  Q_PROPERTY(double viewLastMs READ viewLastMs NOTIFY viewChanged FINAL)
  Q_PROPERTY(bool animating READ animating NOTIFY phaseChanged FINAL)
  Q_PROPERTY(bool interactive READ interactive CONSTANT FINAL)
  Q_PROPERTY(bool blink READ blink NOTIFY blinkChanged FINAL)

 public:
  explicit BenchController(Options options, QObject* parent = nullptr);

  /// Hooks `window`'s frames, turns on GPU timestamps, sizes and shows it.
  /// The benchmark starts at the window's first frame. Call once, before
  /// the window is shown; the controller must outlive the window.
  void start(QQuickWindow& window);

  [[nodiscard]] ChartData* data() { return &data_; }
  [[nodiscard]] double viewFirstMs() const { return view_.first_ms; }
  [[nodiscard]] double viewLastMs() const { return view_.last_ms; }
  [[nodiscard]] bool animating() const;
  [[nodiscard]] bool interactive() const { return options_.interactive; }
  [[nodiscard]] bool blink() const { return blink_; }

  /// One animation frame (QML's FrameAnimation): the next pose of the
  /// scripted camera, and a blink that keeps frames coming while loading.
  Q_INVOKABLE void advance();

 Q_SIGNALS:
  void viewChanged();
  void phaseChanged();
  void blinkChanged();

 private:
  enum class Phase : std::uint8_t { idle, loading, warmup, measuring, done };
  using Clock = std::chrono::steady_clock;

  struct Frame {
    Clock::time_point sync_start;
    Clock::time_point swapped;
    std::optional<double> gpu_ms;
  };

  void hook_render_thread(QQuickWindow& window);
  void on_device(const DeviceInfo& device);
  void on_frame(const Frame& frame);
  void begin_scenario();
  void begin_run();
  void begin_measuring();
  void finish_run();
  void on_stall();
  void set_phase(Phase phase);
  void set_view(TimeWindow view);
  [[nodiscard]] const Scenario& scenario() const;

  Options options_;
  ChartData data_;
  QPointer<QQuickWindow> window_;
  QTimer watchdog_;
  Phase phase_ = Phase::idle;
  bool started_ = false;
  bool blink_ = false;
  TimeWindow view_{.first_ms = 0.0, .last_ms = 1.0};
  std::optional<DeviceInfo> device_;

  std::size_t scenario_index_ = 0;
  std::size_t run_ = 0;    // 0-based within the scenario
  std::size_t frame_ = 0;  // animation frames into the current phase
  double generate_ms_ = 0.0;
  Clock::time_point load_start_;
  std::size_t frames_after_load_ = 0;
  double first_frame_ms_ = 0.0;
  std::optional<Clock::time_point> last_swap_;
  std::vector<double> intervals_ms_;
  std::vector<double> render_ms_;
  std::vector<double> gpu_ms_samples_;

  // Render thread only.
  Clock::time_point sync_start_;
  std::optional<double> gpu_ms_;
};

}  // namespace mov::bench
