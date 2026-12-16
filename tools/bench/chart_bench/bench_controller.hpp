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
#include "stall_monitor.hpp"

class QQuickWindow;

namespace mov::bench {

/// What the graphics API says about the GPU (QRhi::driverInfo), read on the
/// render thread once the scene graph exists.
struct DeviceInfo {
  QString backend;                 ///< QRhi::backendName(): OpenGL, Metal, ...
  std::optional<GraphicsApi> api;  ///< the backend as a GraphicsApi
  QString name;                    ///< the adapter or renderer name
  DeviceType reported;             ///< as the driver reports it
  DeviceType type;                 ///< classify_device(reported, name)
  std::uint64_t vendor_id;
  std::uint64_t device_id;
  QString driver;  ///< GL_VERSION on OpenGL; empty elsewhere
};

/// Runs the benchmark in one window. For each scenario it generates the
/// data; for each of the parts, it runs `runs` times: load the data at the
/// full year (first-frame time), play the scripted zoom, pan and crosshair
/// unmeasured (warm-up), then measured, and print the run's JSON line; after
/// the runs, it prints the pooled summary with D69's verdict. Quits with
/// ExitCode::ok when done.
///
/// Every frame is timed in stages (FrameRecord): the GUI thread from the
/// animation tick to the sync, within it the refill and the ticks, and the
/// render thread's wait for a frame slot, its sync and recording, and its
/// submit and present. Qt emits, in both render loops: beforeFrameBegin,
/// beforeSynchronizing, afterRendering, frameSwapped, afterFrameEnd.
///
/// Threads: the object lives on the GUI thread. With the threaded render
/// loop, the render thread runs the hooks; it touches `render_` only, and
/// reads and resets `tick_` and the chart's costs in beforeSynchronizing,
/// while the GUI thread is blocked in the sync. The finished frame goes to
/// the GUI thread with a queued call.
///
/// Watchdogs: a QTimer re-armed on every frame ends a run that makes no
/// progress for 60 s (exit 3, with the partial statistics); a StallMonitor
/// thread ends the process if the GUI thread itself stops for 90 s.
class BenchController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Created by the benchmark")
  Q_PROPERTY(mov::bench::ChartData* data READ data CONSTANT FINAL)
  Q_PROPERTY(bool animating READ animating NOTIFY phaseChanged FINAL)
  Q_PROPERTY(bool interactive READ interactive CONSTANT FINAL)
  Q_PROPERTY(bool blink READ blink NOTIFY blinkChanged FINAL)

 public:
  explicit BenchController(Options options, QObject* parent = nullptr);

  /// Hooks `window`'s frames, sizes it and shows it. The benchmark starts
  /// at the window's first frame. Call once, before the window is shown;
  /// the controller must outlive the window.
  void start(QQuickWindow& window);

  /// How the benchmark ended, once it has: main() returns it.
  [[nodiscard]] std::optional<ExitCode> exit_code() const { return exit_code_; }

  [[nodiscard]] ChartData* data() { return &data_; }
  [[nodiscard]] bool animating() const;
  [[nodiscard]] bool interactive() const { return options_.interactive; }
  [[nodiscard]] bool blink() const { return blink_; }

  /// One animation tick (QML's FrameAnimation): the next pose of the
  /// scripted camera and crosshair, and a blink that keeps frames coming
  /// while loading.
  Q_INVOKABLE void advance();

 Q_SIGNALS:
  void phaseChanged();
  void blinkChanged();

 private:
  enum class Phase : std::uint8_t { idle, loading, warmup, measuring, done };
  using Clock = std::chrono::steady_clock;

  /// One frame as the render thread saw it.
  struct RawFrame {
    Clock::time_point frame_begin;
    Clock::time_point sync_start;
    Clock::time_point rendered;
    Clock::time_point swapped;
    Clock::time_point frame_end;
    std::optional<Clock::time_point> tick;  ///< the GUI tick it synced
    ChartCosts costs;
    std::optional<double> gpu_ms;
    bool threaded = false;  ///< synced off the GUI thread
  };

  void hook_render_thread(QQuickWindow& window);
  void on_device(const DeviceInfo& device);
  void on_frame(const RawFrame& frame);
  void on_loading_frame(const RawFrame& frame);
  void on_measured_frame(const RawFrame& frame);
  void on_scene_graph_error(const QString& message);
  void on_about_to_quit();
  void on_stall();
  void begin_scenario();
  void begin_parts();
  void begin_run();
  void begin_measuring();
  void finish_run();
  void finish_parts();
  void end(ExitCode code);
  void set_phase(Phase phase);
  void show_pose(std::size_t frame, std::size_t total);
  void print_error(const QString& error, const QString& detail);
  [[nodiscard]] const Scenario& scenario() const;
  [[nodiscard]] Parts parts() const;
  [[nodiscard]] Checkpoint checkpoint() const;
  [[nodiscard]] D69Input d69_input(
      bool disturbed, const std::optional<Summary>& interval) const;

  Options options_;
  ChartData data_;
  QPointer<QQuickWindow> window_;
  QTimer watchdog_;
  std::optional<StallMonitor> monitor_;  // not when interactive
  Phase phase_ = Phase::idle;
  bool started_ = false;
  bool blink_ = false;
  std::optional<ExitCode> exit_code_;
  std::optional<DeviceInfo> device_;
  std::optional<bool> threaded_;

  std::size_t scenario_index_ = 0;
  std::size_t parts_index_ = 0;
  std::size_t run_ = 0;    // 0-based within the scenario and parts
  std::size_t frame_ = 0;  // animation ticks into the current phase
  double generate_ms_ = 0.0;
  Clock::time_point load_start_;
  std::size_t frames_after_load_ = 0;
  double first_frame_ms_ = 0.0;
  std::optional<Clock::time_point> last_swap_;
  bool hidden_ = false;  // the window was not exposed during the run
  std::vector<FrameRecord> records_;  // this run's
  std::vector<FrameRecord> pooled_;   // this scenario and parts' runs'
  bool parts_disturbed_ = false;
  bool parts_hidden_ = false;  // a run of the parts was not all exposed

  // Written by advance() on the GUI thread; read and reset in
  // beforeSynchronizing (see the class comment).
  std::optional<Clock::time_point> tick_;
  // Render thread only.
  RawFrame render_;
};

}  // namespace mov::bench
