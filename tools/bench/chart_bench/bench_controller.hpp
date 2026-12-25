// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

#include <QtQmlIntegration/qqmlintegration.h>

#include <QEvent>
#include <QObject>
#include <QPointer>
#include <QQuickWindow>
#include <QString>
#include <QTimeZone>
#include <QTimer>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "bench_core.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_content.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/app/clock.hpp"
#include "mov/app/timer.hpp"
#include "mov/ui/chart/frame_timers.hpp"
#include "report.hpp"
#include "scenario.hpp"
#include "stall_monitor.hpp"
#include "turn_timers.hpp"

namespace mov::bench {

/// Runs the benchmark in one window, on the application's own app::Chart with
/// the application's timers (ui::FrameTimerSource). For each scenario it
/// generates the data; for each of the parts, it runs `runs` times: set the
/// content (first-frame time), play the script of the window and the crosshair
/// unmeasured (warm-up), then measured, and print the run's JSON line; after
/// the runs, it prints the pooled summary with D69's verdict. Quits with
/// ExitCode::ok when done. Interactive, it shows the first scenario's first
/// window, leaves the chart to the user and prints what each second's drawings
/// took.
///
/// A frame, in the order things happen (FrameRecord), on the GUI thread but
/// where noted: the script or the pointer moves the chart; the polish begins,
/// with the chart's turn (TurnTimers) and then the lines' triangles, and ends
/// with afterAnimating; the GUI thread is blocked while the render thread
/// waits for its turn, then copies the scene (beforeSynchronizing to
/// afterSynchronizing); the render thread records (beforeRendering to
/// afterRendering) and presents (frameSwapped, afterFrameEnd).
///
/// Threads: the object lives on the GUI thread. With the threaded render
/// loop, the render thread runs the hooks from beforeSynchronizing on; it
/// touches `render_` only, and takes `gui_` over in beforeSynchronizing, while
/// the GUI thread is blocked. The finished frame goes to the GUI thread with a
/// queued call.
///
/// Watchdogs: a QTimer re-armed on every frame ends a run that makes no
/// progress for 60 s (exit 3, with the partial statistics); a StallMonitor
/// thread ends the process if the GUI thread itself stops for 90 s.
class BenchController : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE("Created by the benchmark")
  Q_PROPERTY(mov::app::Chart* chart READ chart CONSTANT FINAL)
  /// The drawing the parts under way show.
  Q_PROPERTY(
      mov::app::ChartSurface* surface READ surface NOTIFY sceneChanged FINAL)
  /// The name of the Parts under way.
  Q_PROPERTY(QString parts READ parts_name NOTIFY sceneChanged FINAL)
  /// In logical pixels; 0 for the window's width. The expanded chart has the
  /// window's always.
  Q_PROPERTY(int chartWidth READ chartWidth NOTIFY sceneChanged FINAL)
  Q_PROPERTY(bool interactive READ interactive CONSTANT FINAL)
  Q_PROPERTY(bool blink READ blink NOTIFY blinkChanged FINAL)

 public:
  /// Times on the chart are in `zone`.
  BenchController(Options options, QTimeZone zone);

  /// Hooks `window`'s frames, sizes it and shows it. The benchmark starts
  /// at the window's first frame. Call once, before the window is shown;
  /// the controller must outlive the window.
  void start(QQuickWindow& window);

  /// How the benchmark ended, once it has: main() returns it.
  [[nodiscard]] std::optional<ExitCode> exit_code() const { return exit_code_; }

  [[nodiscard]] app::Chart* chart() noexcept { return &chart_; }
  [[nodiscard]] app::ChartSurface* surface() const {
    return parts() == Parts::chart ? chart_.panel() : chart_.expanded();
  }
  [[nodiscard]] QString parts_name() const {
    return QString::fromUtf8(to_string(parts()));
  }
  [[nodiscard]] int chartWidth() const { return scenario().width.value_or(0); }
  [[nodiscard]] bool interactive() const { return options_.interactive; }
  [[nodiscard]] bool blink() const { return blink_; }

  /// Counts the pointer's moves (interactive).
  bool eventFilter(QObject* watched, QEvent* event) override;

 Q_SIGNALS:
  void sceneChanged();
  void blinkChanged();

 private:
  enum class Phase : std::uint8_t {
    idle,
    loading,
    warmup,
    measuring,
    interactive,
    done,
  };

  using Clock = std::chrono::steady_clock;

  /// The GUI thread's part of a frame.
  struct GuiFrame {
    std::optional<Turns> turns;
    /// The end of the polish.
    Clock::time_point polished;
    app::SurfaceCosts costs;
    std::size_t moves = 0;
    std::size_t lines = 0;
    std::size_t points = 0;
    std::size_t dashed = 0;
  };
  /// A frame as the render thread saw it.
  struct RawFrame {
    GuiFrame gui;
    Clock::time_point frame_begin;
    Clock::time_point sync_start;
    Clock::time_point synced;
    Clock::time_point render_start;
    Clock::time_point rendered;
    Clock::time_point swapped;
    Clock::time_point frame_end;
    std::optional<double> gpu_ms;
    bool threaded = false;  ///< synced off the GUI thread
  };

  /// Whether the script has frames to draw.
  [[nodiscard]] bool animating() const;
  /// Once a frame while there are any: the script's next step, unless a
  /// pointer makes them, and a blink that asks for the next frame.
  void advance();
  void hook_frames(QQuickWindow& window);
  void on_polished();
  void on_frame(const RawFrame& frame);
  void on_loading_frame(const RawFrame& frame);
  void on_measured_frame(const RawFrame& frame);
  void on_scene_graph_error(const QString& message);
  void on_about_to_quit();
  void on_stall();
  void begin_scenario();
  void begin_parts();
  void begin_run();
  /// The script from its start, warming up or measured.
  void play(Phase phase);
  void finish_run();
  void finish_parts();
  void fail(const Failure& failure, ExitCode code);
  void end(ExitCode code);
  void set_phase(Phase phase);
  /// Moves the chart, and the crosshair, to where the script is.
  void show_pose();
  void show_window();
  /// The script's steps that a pointer of options_.pointer_hz would have
  /// made by now.
  void move_pointer();
  void empty_caches();
  /// Gives the lines' textures options_.samples. False if there are none.
  [[nodiscard]] bool set_line_samples();
  /// Interactive: a line for people once a second, if lines were drawn.
  void print_second();
  [[nodiscard]] static FrameRecord record_of(const RawFrame& frame,
                                             Clock::time_point last_swap);
  [[nodiscard]] Measured measured(const std::vector<FrameRecord>& records,
                                  bool hidden) const;
  [[nodiscard]] const Scenario& scenario() const;
  [[nodiscard]] Parts parts() const;
  [[nodiscard]] Checkpoint checkpoint() const;

  Options options_;
  QTimeZone zone_;

  // The chart, as ui's CompositionRoot sets one up. Its turns write gui_.
  GuiFrame gui_;
  app::SteadyWallClock clock_;
  app::QtTimerSource qt_timers_;
  ui::FrameTimerSource frame_timers_{qt_timers_};
  TurnTimers timers_{frame_timers_, gui_.turns};
  app::Chart chart_{clock_, timers_};
  app::ChartContent content_;

  QPointer<QQuickWindow> window_;
  QTimer watchdog_;
  std::optional<StallMonitor> monitor_;  // not when interactive
  Phase phase_ = Phase::idle;
  bool started_ = false;
  bool blink_ = false;
  std::optional<ExitCode> exit_code_;
  Rendering rendering_;
  /// What empty_caches() reads.
  std::vector<std::uint64_t> sweep_;

  std::size_t scenario_index_ = 0;
  std::size_t parts_index_ = 0;
  std::size_t run_ = 0;  // 0-based within the scenario and parts
  /// How far into the script the chart is, in frames at 60 Hz, and how far it
  /// goes.
  double position_ = 0.0;
  double length_ = 1.0;
  QTimer pointer_;
  Clock::time_point script_start_;
  std::int64_t pointer_steps_ = 0;

  double generate_ms_ = 0.0;
  Clock::time_point load_start_;
  std::size_t frames_after_load_ = 0;
  double first_frame_ms_ = 0.0;
  std::optional<Clock::time_point> last_swap_;
  bool hidden_ = false;  // the window was not exposed during the run
  std::vector<FrameRecord> records_;  // this run's, or this second's
  std::vector<FrameRecord> pooled_;   // this scenario and parts' runs'
  bool parts_hidden_ = false;         // a run of the parts was not all exposed
  Clock::time_point second_start_;

  // Render thread only.
  RawFrame render_;
};

}  // namespace mov::bench
