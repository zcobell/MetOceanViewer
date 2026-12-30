// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "bench_controller.hpp"

#include <rhi/qrhi.h>

#include <QCoreApplication>
#include <QEvent>
#include <QJsonObject>
#include <QLatin1StringView>
#include <QList>
#include <QMetaObject>
#include <QQmlProperty>
#include <QQuickGraphicsConfiguration>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QThread>
#include <QTimeZone>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iostream>
#include <numeric>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "bench_core.hpp"
#include "chart_content.hpp"
#include "mov/app/chart.hpp"
#include "mov/app/chart_drawing.hpp"
#include "mov/app/chart_surface.hpp"
#include "mov/view/line_style.hpp"
#include "report.hpp"
#include "scenario.hpp"
#include "stall_monitor.hpp"

namespace mov::bench {

namespace {

using Clock = std::chrono::steady_clock;

// No frame for this long ends the run (the QTimer, with partial statistics);
// the GUI thread stuck for longer ends the process (StallMonitor).
constexpr std::chrono::seconds stall_timeout{60};
constexpr std::chrono::seconds gui_stall_timeout{90};
// More than any CPU's last-level cache.
constexpr std::size_t sweep_bytes = std::size_t{224} * 1024 * 1024;

[[nodiscard]] double to_ms(std::chrono::nanoseconds d) {
  return std::chrono::duration<double, std::milli>(d).count();
}

[[nodiscard]] QString counted(const char* what, std::size_t i,
                              std::size_t count) {
  return QStringLiteral("%1 %2/%3")
      .arg(QLatin1StringView{what})
      .arg(i)
      .arg(count);
}

// The textures the lines are drawn into (LineLayer.qml), under `item`.
void collect_canvases(const QQuickItem& item, std::vector<QQuickItem*>& out) {
  const QList<QQuickItem*> children = item.childItems();
  for (QQuickItem* const child : children) {
    if (child->objectName() == QLatin1StringView{"canvas"}) {
      out.push_back(child);
    }
    collect_canvases(*child, out);
  }
}

}  // namespace

BenchController::BenchController(Options options, QTimeZone zone)
    : options_{std::move(options)}, zone_{std::move(zone)} {
  watchdog_.setSingleShot(true);
  watchdog_.setInterval(stall_timeout);
  connect(&watchdog_, &QTimer::timeout, this, &BenchController::on_stall);
  pointer_.setTimerType(Qt::PreciseTimer);
  pointer_.setInterval(std::chrono::milliseconds{1});
  connect(&pointer_, &QTimer::timeout, this, &BenchController::move_pointer);
  if (options_.cold_cache) {
    sweep_.assign(sweep_bytes / sizeof(std::uint64_t), 1);
  }
}

bool BenchController::animating() const {
  return phase_ == Phase::loading or phase_ == Phase::warmup or
         phase_ == Phase::measuring;
}

void BenchController::start(QQuickWindow& window) {
  window_ = &window;
  frame_timers_.follow(window);
  if (options_.gpu_timestamps) {
    QQuickGraphicsConfiguration config = window.graphicsConfiguration();
    config.setTimestamps(true);
    window.setGraphicsConfiguration(config);
  }
  window.resize(options_.size.width, options_.size.height);
  hook_frames(window);
  connect(&window, &QQuickWindow::sceneGraphError, this,
          [this](QQuickWindow::SceneGraphError, const QString& message) {
            on_scene_graph_error(message);
          });
  connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
          &BenchController::on_about_to_quit);
  if (options_.interactive) {
    window.installEventFilter(this);
  } else {
    monitor_.emplace(gui_stall_timeout);
    watchdog_.start();
  }
  window.show();
  window.raise();
  window.requestActivate();
}

void BenchController::hook_frames(QQuickWindow& window) {
  // The first is the GUI thread's; the others run on the render thread
  // (DirectConnection; on the GUI thread with the basic render loop). The
  // controller outlives the window, so `this` is valid whenever the window
  // emits.
  QQuickWindow* const w = &window;
  const auto direct = Qt::DirectConnection;
  connect(w, &QQuickWindow::afterAnimating, this, &BenchController::on_polished,
          direct);
  connect(
      w, &QQuickWindow::sceneGraphInitialized, this,
      [this, w] {
        QMetaObject::invokeMethod(
            this,
            [this, device = read_device(*w)] { rendering_.device = device; },
            Qt::QueuedConnection);
      },
      direct);
  connect(
      w, &QQuickWindow::beforeFrameBegin, this,
      [this] { render_.frame_begin = Clock::now(); }, direct);
  connect(
      w, &QQuickWindow::beforeSynchronizing, this,
      [this, w] {
        // The GUI thread is blocked: its side is read here.
        render_.sync_start = Clock::now();
        render_.gui = std::exchange(gui_, {});
        render_.threaded = QThread::currentThread() != w->thread();
      },
      direct);
  connect(
      w, &QQuickWindow::afterSynchronizing, this,
      [this] {
        render_.synced = Clock::now();
        // The GUI thread goes on while this frame is rendered, as it does
        // between the steps of an animation. Not one: without a display to
        // wait for, Qt times those itself, and draws frames between them.
        QMetaObject::invokeMethod(this, &BenchController::advance,
                                  Qt::QueuedConnection);
      },
      direct);
  connect(
      w, &QQuickWindow::beforeRendering, this,
      [this] { render_.render_start = Clock::now(); }, direct);
  connect(
      w, &QQuickWindow::afterRendering, this,
      [this, w] {
        render_.rendered = Clock::now();
        render_.gpu_ms.reset();
        QRhiSwapChain* const chain = w->swapChain();
        QRhiCommandBuffer* const commands =
            chain != nullptr ? chain->currentFrameCommandBuffer() : nullptr;
        // An earlier, completed frame's GPU time; 0 without timestamps.
        const double seconds =
            commands != nullptr ? commands->lastCompletedGpuTime() : 0.0;
        if (seconds > 0.0) {
          render_.gpu_ms = seconds * 1000.0;
        }
      },
      direct);
  connect(
      w, &QQuickWindow::frameSwapped, this,
      [this] { render_.swapped = Clock::now(); }, direct);
  connect(
      w, &QQuickWindow::afterFrameEnd, this,
      [this] {
        render_.frame_end = Clock::now();
        // afterFrameEnd also ends a frame that was not presented.
        if (render_.swapped > render_.frame_begin) {
          QMetaObject::invokeMethod(
              this, [this, frame = render_] { on_frame(frame); },
              Qt::QueuedConnection);
        }
      },
      direct);
}

void BenchController::on_polished() {
  gui_.polished = Clock::now();
  gui_.costs = surface()->take_costs();
  if (const std::optional<app::Drawing>& drawing = surface()->drawing()) {
    const std::vector<app::SeriesLines>& all = drawing->series;
    const auto size = [](const auto& list) {
      return static_cast<std::size_t>(list.size());
    };
    gui_.lines = std::transform_reduce(
        all.begin(), all.end(), std::size_t{0}, std::plus{},
        [&](const app::SeriesLines& series) { return size(series.lines); });
    gui_.points = std::ranges::fold_left(
        all | std::views::transform(&app::SeriesLines::lines) |
            std::views::join | std::views::transform(size),
        std::size_t{0}, std::plus{});
    gui_.dashed = static_cast<std::size_t>(
        std::ranges::count_if(all, [](const app::SeriesLines& series) {
          return series.pattern != view::LinePattern::solid;
        }));
  }
}

Checkpoint BenchController::checkpoint() const {
  return {.scenario = static_cast<std::uint32_t>(scenario_index_),
          .run = static_cast<std::uint32_t>(run_),
          .frames = static_cast<std::uint32_t>(records_.size())};
}

void BenchController::on_frame(const RawFrame& frame) {
  rendering_.threaded = frame.threaded;
  if (exit_code_) {
    return;
  }
  if (monitor_) {
    monitor_->progress(checkpoint());
    watchdog_.start();
  }
  switch (phase_) {
    case Phase::idle:
      // The window's first frame: everything below is ready.
      if (not std::exchange(started_, true)) {
        begin_scenario();
      }
      return;
    case Phase::loading:
      on_loading_frame(frame);
      return;
    case Phase::measuring:
    case Phase::interactive:
      on_measured_frame(frame);
      return;
    case Phase::warmup:
    case Phase::done:
      return;
  }
}

void BenchController::on_loading_frame(const RawFrame& frame) {
  if (frame.sync_start <= load_start_) {
    return;
  }
  // The first frame made its lines: the second has their samples.
  if (++frames_after_load_ == 1) {
    first_frame_ms_ = to_ms(frame.swapped - load_start_);
    if (options_.samples and not set_line_samples()) {
      fail({.error = QStringLiteral("no-lines"),
            .detail = QStringLiteral("LineLayer.qml has no item \"canvas\"")},
           ExitCode::setup_failed);
    }
    return;
  }
  play(options_.warmup_frames == 0 ? Phase::measuring : Phase::warmup);
}

FrameRecord BenchController::record_of(const RawFrame& frame,
                                       Clock::time_point last_swap) {
  const GuiFrame& gui = frame.gui;
  const app::SurfaceCosts& costs = gui.costs;
  const double copy = to_ms(frame.synced - frame.sync_start);
  // Without a turn there was nothing to draw nor to polish.
  const std::optional<Turns>& turns = gui.turns;
  return {.interval_ms = to_ms(frame.swapped - last_swap),
          .gui_ms = copy + (turns ? to_ms(gui.polished - turns->began) : 0.0),
          .drawing_ms = to_ms(costs.drawing + costs.overview + costs.readout),
          .feeding_ms = to_ms(costs.publishing),
          .polish_ms = turns ? to_ms(gui.polished - turns->ended) : 0.0,
          .wait_ms = to_ms(frame.sync_start - gui.polished),
          .copy_ms = copy,
          .recording_ms = to_ms(frame.rendered - frame.render_start),
          .present_ms = to_ms(frame.frame_end - frame.rendered),
          .gpu_ms = frame.gpu_ms,
          .moves = gui.moves,
          .drawings = costs.drawings,
          .readouts = costs.readouts,
          .lines = gui.lines,
          .points = gui.points,
          .dashed = gui.dashed};
}

void BenchController::on_measured_frame(const RawFrame& frame) {
  if (window_ != nullptr and not window_->isExposed()) {
    hidden_ = true;
  }
  if (last_swap_) {
    records_.push_back(record_of(frame, *last_swap_));
  }
  last_swap_ = frame.swapped;
  if (phase_ == Phase::interactive) {
    print_second();
  } else if (records_.size() >= options_.frames) {
    finish_run();
  }
}

void BenchController::advance() {
  if (not animating()) {
    return;
  }
  blink_ = not blink_;
  Q_EMIT blinkChanged();
  if (phase_ != Phase::warmup and phase_ != Phase::measuring) {
    return;
  }
  if (options_.cold_cache) {
    empty_caches();
  }
  if (not options_.pointer_hz) {
    position_ += 1.0;
    show_pose();
  }
  if (phase_ == Phase::warmup and position_ >= length_) {
    play(Phase::measuring);
  }
}

void BenchController::move_pointer() {
  const std::chrono::duration<double> since = Clock::now() - script_start_;
  const int hz = options_.pointer_hz.value_or(0);
  // One by one: a slow frame has the moves made meanwhile waiting.
  for (const auto due = static_cast<std::int64_t>(since.count() * hz);
       pointer_steps_ < due; ++pointer_steps_) {
    position_ += 60.0 / hz;
    show_pose();
  }
}

void BenchController::show_pose() {
  ++gui_.moves;
  show_window();
  surface()->setHover(hover_fraction(std::fmod(position_ / length_, 1.0)));
}

void BenchController::show_window() {
  const WindowShare window = window_at(scenario(), position_, length_);
  chart_.resetZoom();
  if (window.width < 1.0) {
    chart_.zoomAt(window.begin / (1.0 - window.width), window.width);
  }
}

void BenchController::empty_caches() {
  for (std::uint64_t& word : sweep_) {
    word += 1;
  }
}

bool BenchController::set_line_samples() {
  std::vector<QQuickItem*> canvases;
  collect_canvases(*window_->contentItem(), canvases);
  return not canvases.empty() and
         std::ranges::all_of(canvases, [this](QQuickItem* canvas) {
           return QQmlProperty::write(canvas, QStringLiteral("layer.samples"),
                                      *options_.samples);
         });
}

const Scenario& BenchController::scenario() const {
  return options_.scenarios.at(scenario_index_);
}

Parts BenchController::parts() const { return options_.parts.at(parts_index_); }

void BenchController::begin_scenario() {
  const auto start = Clock::now();
  content_ = make_content(scenario(), zone_);
  generate_ms_ = to_ms(Clock::now() - start);
  parts_index_ = 0;
  begin_parts();
}

void BenchController::begin_parts() {
  run_ = 0;
  pooled_.clear();
  parts_hidden_ = false;
  // Not the last scenario's lines in this one's scene.
  chart_.set_content({}, app::Reset{});
  Q_EMIT sceneChanged();
  surface()->setStacked(scenario().stacked);
  begin_run();
}

void BenchController::begin_run() {
  frames_after_load_ = 0;
  hidden_ = false;
  // The content's drawing is the next frame's, so the clock starts first.
  load_start_ = Clock::now();
  chart_.set_content(content_, app::Reset{});
  if (options_.interactive) {
    show_window();
    std::cerr << "chart_bench: interactive; drag to pan, pinch or Ctrl (Cmd) "
                 "with the wheel to zoom, close the window to quit\n";
    second_start_ = load_start_;
    set_phase(Phase::interactive);
    return;
  }
  set_phase(Phase::loading);
}

void BenchController::play(Phase phase) {
  records_.clear();
  last_swap_.reset();
  position_ = 0.0;
  length_ = static_cast<double>(phase == Phase::warmup ? options_.warmup_frames
                                                       : options_.frames);
  script_start_ = Clock::now();
  pointer_steps_ = 0;
  if (options_.pointer_hz) {
    pointer_.start();
  }
  set_phase(phase);
}

Measured BenchController::measured(const std::vector<FrameRecord>& records,
                                   bool hidden) const {
  const auto analysis = analyze(records);
  return {.options = options_,
          .scenario = scenario(),
          .parts = parts(),
          .rendering = rendering_,
          .window = *window_,
          .analysis = analysis,
          .exposed = not hidden,
          .disturbed = hidden or (analysis and analysis->disturbed_frames > 0)};
}

void BenchController::finish_run() {
  pointer_.stop();
  parts_hidden_ = parts_hidden_ or hidden_;
  pooled_.insert(pooled_.end(), records_.begin(), records_.end());

  const Measured run = measured(records_, hidden_);
  QJsonObject line = measured_json(QStringLiteral("run"), run);
  line.insert("run", static_cast<qint64>(run_ + 1));
  // The first run of a scene makes its lines; the others fill them again.
  line.insert("cold", run_ == 0);
  line.insert("generate_ms", rounded(generate_ms_));
  line.insert("first_frame_ms", rounded(first_frame_ms_));
  print_line(line);
  print_summary(run, counted("run", run_ + 1, options_.runs));

  if (++run_ < options_.runs) {
    begin_run();
  } else {
    finish_parts();
  }
}

void BenchController::finish_parts() {
  const Measured all = measured(pooled_, parts_hidden_);
  print_line(measured_json(QStringLiteral("summary"), all));
  print_summary(all, QStringLiteral("all runs"));

  if (parts_index_ + 1 < options_.parts.size()) {
    ++parts_index_;
    begin_parts();
  } else if (scenario_index_ + 1 < options_.scenarios.size()) {
    ++scenario_index_;
    begin_scenario();
  } else {
    end(ExitCode::ok);
  }
}

bool BenchController::eventFilter(QObject* watched, QEvent* event) {
  switch (event->type()) {
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::NativeGesture:
    case QEvent::TouchUpdate:
      ++gui_.moves;
      break;
    default:
      break;
  }
  return QObject::eventFilter(watched, event);
}

void BenchController::print_second() {
  const auto now = Clock::now();
  if (now - second_start_ < std::chrono::seconds{1}) {
    return;
  }
  second_start_ = now;
  // Only those that drew the lines: a hover alone moves the crosshair.
  std::erase_if(records_, [](const FrameRecord& r) { return r.drawings == 0; });
  if (not records_.empty()) {
    print_summary(measured(records_, false),
                  QStringLiteral("%1 frames").arg(records_.size()));
  }
  records_.clear();
  // The next interval would hold the pause.
  last_swap_.reset();
}

void BenchController::fail(const Failure& failure, ExitCode code) {
  QJsonObject line = failure_json(failure, rendering_, options_);
  if (started_) {
    line.insert("scenario", QString::fromUtf8(scenario().name));
    line.insert("run", static_cast<qint64>(run_ + 1));
  }
  // What the run had measured so far.
  line.insert("frames_measured", static_cast<qint64>(records_.size()));
  if (const auto analysis = analyze(records_)) {
    line.insert("stages_ms", stages_json(*analysis));
  }
  print_line(line);
  std::cerr << std::format("chart_bench: {} {}\n", failure.error.toStdString(),
                           failure.detail.toStdString());
  end(code);
}

void BenchController::on_stall() {
  fail({.error = QStringLiteral("stalled"),
        .detail =
            QStringLiteral("no frame for %1 s").arg(stall_timeout.count())},
       ExitCode::stalled);
}

void BenchController::on_scene_graph_error(const QString& message) {
  fail({.error = QStringLiteral("scene-graph"), .detail = message},
       ExitCode::setup_failed);
}

void BenchController::on_about_to_quit() {
  // The window was closed (or the session ended) before the end.
  if (not exit_code_ and not options_.interactive) {
    fail({.error = QStringLiteral("interrupted"), .detail = {}},
         ExitCode::interrupted);
  }
}

void BenchController::end(ExitCode code) {
  exit_code_ = code;
  set_phase(Phase::done);
  watchdog_.stop();
  pointer_.stop();
  QCoreApplication::exit(to_int(code));
}

void BenchController::set_phase(Phase phase) {
  const bool was_animating = animating();
  phase_ = phase;
  if (not was_animating) {
    advance();  // the first step; each frame then asks for the next
  }
}

}  // namespace mov::bench
