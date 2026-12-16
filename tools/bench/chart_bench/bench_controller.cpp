// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "bench_controller.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaObject>
#include <QQuickGraphicsConfiguration>
#include <QQuickWindow>
#include <QScreen>
#include <QString>
#include <QSysInfo>
#include <QThread>
#include <QtGlobal>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if QT_CONFIG(opengl)
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#endif
#include <rhi/qrhi.h>

#include "bench_core.hpp"
#include "chart_data.hpp"
#include "stall_monitor.hpp"
#include "system_info.hpp"

#ifndef MOV_CHART_BENCH_BUILD_TYPE
#define MOV_CHART_BENCH_BUILD_TYPE "unknown"
#endif
#ifndef MOV_CHART_BENCH_COMPILER
#define MOV_CHART_BENCH_COMPILER "unknown"
#endif
#ifndef MOV_CHART_BENCH_HARDENING
#define MOV_CHART_BENCH_HARDENING 0
#endif

namespace mov::bench {

namespace {

using Clock = std::chrono::steady_clock;

// No frame for this long ends the run (the QTimer, with partial statistics);
// the GUI thread stuck for longer ends the process (StallMonitor).
constexpr std::chrono::seconds stall_timeout{60};
constexpr std::chrono::seconds gui_stall_timeout{90};
constexpr int json_format = 2;

[[nodiscard]] double to_ms(Clock::duration d) {
  return std::chrono::duration<double, std::milli>(d).count();
}

// Two decimals: the report is read by people.
[[nodiscard]] double rounded(double value) {
  return std::round(value * 100.0) / 100.0;
}

[[nodiscard]] QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

[[nodiscard]] QString hex(std::uint64_t id) {
  return QStringLiteral("0x%1").arg(static_cast<qulonglong>(id), 4, 16,
                                    QLatin1Char('0'));
}

[[nodiscard]] DeviceType to_device_type(QRhiDriverInfo::DeviceType type) {
  switch (type) {
    case QRhiDriverInfo::UnknownDevice:
      return DeviceType::unknown;
    case QRhiDriverInfo::IntegratedDevice:
      return DeviceType::integrated;
    case QRhiDriverInfo::DiscreteDevice:
      return DeviceType::discrete;
    case QRhiDriverInfo::ExternalDevice:
      return DeviceType::external;
    case QRhiDriverInfo::VirtualDevice:
      return DeviceType::virtual_device;
    case QRhiDriverInfo::CpuDevice:
      return DeviceType::cpu;
  }
  return DeviceType::unknown;
}

[[nodiscard]] std::optional<GraphicsApi> to_graphics_api(
    QRhi::Implementation backend) {
  switch (backend) {
    case QRhi::OpenGLES2:
      return GraphicsApi::opengl;
    case QRhi::D3D11:
      return GraphicsApi::direct3d11;
    case QRhi::D3D12:
      return GraphicsApi::direct3d12;
    case QRhi::Metal:
      return GraphicsApi::metal;
    case QRhi::Vulkan:
      return GraphicsApi::vulkan;
    case QRhi::Null:
      return std::nullopt;
  }
  return std::nullopt;
}

// GL_VERSION of the current context (the render thread's, during
// sceneGraphInitialized on OpenGL): the driver's version, e.g. Mesa's.
[[nodiscard]] QString opengl_version() {
#if QT_CONFIG(opengl)
  if (QOpenGLContext* const context = QOpenGLContext::currentContext();
      context != nullptr) {
    const GLubyte* const version =
        context->functions()->glGetString(GL_VERSION);
    if (version != nullptr) {
      // GL returns its strings as unsigned char.
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
      return QString::fromLatin1(reinterpret_cast<const char*>(version));
    }
  }
#endif
  return {};
}

[[nodiscard]] DeviceInfo read_device(QRhi& rhi) {
  const QRhiDriverInfo info = rhi.driverInfo();
  const DeviceType reported = to_device_type(info.deviceType);
  return DeviceInfo{.backend = QString::fromLatin1(rhi.backendName()),
                    .api = to_graphics_api(rhi.backend()),
                    .name = QString::fromUtf8(info.deviceName),
                    .reported = reported,
                    .type = classify_device(
                        reported, std::string_view{info.deviceName.constData(),
                                                   static_cast<std::size_t>(
                                                       info.deviceName.size())}),
                    .vendor_id = info.vendorId,
                    .device_id = info.deviceId,
                    .driver = rhi.backend() == QRhi::OpenGLES2
                                  ? opengl_version()
                                  : QString{}};
}

[[nodiscard]] QJsonValue to_json(const std::optional<Summary>& summary) {
  if (not summary) {
    return QJsonValue::Null;
  }
  return QJsonObject{{"count", static_cast<qint64>(summary->count)},
                     {"mean", rounded(summary->mean)},
                     {"p50", rounded(summary->p50)},
                     {"p95", rounded(summary->p95)},
                     {"p99", rounded(summary->p99)},
                     {"max", rounded(summary->max)}};
}

[[nodiscard]] QJsonValue to_json(const std::optional<StageStats>& stage) {
  if (not stage) {
    return QJsonValue::Null;
  }
  return QJsonObject{{"p50", rounded(stage->p50)},
                     {"p95", rounded(stage->p95)},
                     {"slow_p50", rounded(stage->slow_p50)}};
}

[[nodiscard]] QJsonObject to_json(Scenario scenario) {
  return QJsonObject{
      {"series", static_cast<qint64>(scenario.series)},
      {"points", static_cast<qint64>(scenario.points)},
      {"gaps", to_qstring(to_string(scenario.gaps))},
      {"step_s",
       rounded(year_ms / static_cast<double>(scenario.points) / 1000.0)}};
}

// The stages of the frames: where the time of a frame goes.
[[nodiscard]] QJsonObject stages_json(const std::optional<FrameAnalysis>& a) {
  if (not a) {
    return {};
  }
  return QJsonObject{{"gui", to_json(a->gui)},
                     {"refill", to_json(a->refill)},
                     {"ticks", to_json(a->ticks)},
                     {"frame_wait", to_json(a->frame_wait)},
                     {"render_cpu", to_json(a->render_cpu)},
                     {"present", to_json(a->present)},
                     {"gpu_earlier_frame", to_json(a->gpu)}};
}

[[nodiscard]] QJsonObject system_json() {
  return QJsonObject{
      {"os", QJsonObject{{"name", QSysInfo::prettyProductName()},
                         {"kernel", QSysInfo::kernelType() + QLatin1Char(' ') +
                                        QSysInfo::kernelVersion()},
                         {"cpu_arch", QSysInfo::currentCpuArchitecture()}}},
      {"cpu", QJsonObject{{"model", cpu_model()},
                          {"cores", QThread::idealThreadCount()}}},
      {"qt", QJsonObject{{"runtime", QString::fromLatin1(qVersion())},
                         {"built_with", QStringLiteral(QT_VERSION_STR)}}},
      {"build",
       QJsonObject{{"type", QStringLiteral(MOV_CHART_BENCH_BUILD_TYPE)},
                   {"compiler", QStringLiteral(MOV_CHART_BENCH_COMPILER)},
                   {"hardening", MOV_CHART_BENCH_HARDENING != 0}}}};
}

[[nodiscard]] QJsonObject graphics_json(const std::optional<DeviceInfo>& device,
                                        const Options& options,
                                        std::optional<bool> threaded) {
  const auto text = [](auto value) { return to_qstring(to_string(value)); };
  QJsonObject graphics{
      {"app_api", text(app_graphics_api(this_platform()))},
      {"requested_api",
       text(resolve(options.graphics_api, this_platform()))},
      {"declared_device_type", options.declared_device
                                   ? QJsonValue{text(*options.declared_device)}
                                   : QJsonValue::Null},
      {"gpu_timestamps", options.gpu_timestamps},
      {"render_loop", not threaded ? QJsonValue::Null
                      : *threaded  ? QJsonValue{QStringLiteral("threaded")}
                                   : QJsonValue{QStringLiteral("basic")}}};
  if (device) {
    graphics.insert("api", device->backend);
    graphics.insert("device", device->name);
    graphics.insert("device_type", text(device->type));
    graphics.insert("reported_device_type", text(device->reported));
    graphics.insert("vendor_id", hex(device->vendor_id));
    graphics.insert("device_id", hex(device->device_id));
    graphics.insert("driver", device->driver.isEmpty()
                                  ? QJsonValue::Null
                                  : QJsonValue{device->driver});
  }
  return graphics;
}

[[nodiscard]] double screen_hz(const QQuickWindow& window) {
  const QScreen* const screen = window.screen();
  return screen != nullptr ? screen->refreshRate() : 0.0;
}

[[nodiscard]] QJsonObject window_json(const QQuickWindow& window, bool exposed) {
  return QJsonObject{{"width", window.width()},
                     {"height", window.height()},
                     {"device_pixel_ratio", window.effectiveDevicePixelRatio()},
                     {"refresh_hz", rounded(screen_hz(window))},
                     {"exposed", exposed}};
}

[[nodiscard]] QJsonObject refresh_json(double screen,
                                       const std::optional<Summary>& interval) {
  const std::optional<double> inferred =
      interval ? infer_refresh_hz(interval->p50, screen) : std::nullopt;
  const bool keeps =
      inferred and std::abs(*inferred - screen) <= d69.refresh_tolerance_hz;
  return QJsonObject{
      {"screen_hz", rounded(screen)},
      {"inferred_hz", inferred ? QJsonValue{rounded(*inferred)}
                               : QJsonValue::Null},
      {"keeps_period", keeps}};
}

[[nodiscard]] QJsonObject d69_json(const D69Input& input) {
  const Judgement judgement = judge_d69(input);
  QJsonArray refresh;
  for (const double hz : d69.refresh_hz) {
    refresh.append(hz);
  }
  return QJsonObject{
      {"rule", to_qstring(d69_rule())},
      {"limit_ms", d69.limit_ms},
      {"judged_gaps", to_qstring(to_string(d69.gaps))},
      {"budget", QStringLiteral("chart")},
      {"refresh_hz", refresh},
      {"refresh_tolerance_hz", d69.refresh_tolerance_hz},
      {"p95_ms", rounded(input.p95_interval_ms)},
      {"exceeds_limit", judgement.exceeds_limit},
      {"verdict", to_qstring(to_string(judgement.verdict))},
      {"reason", to_qstring(judgement.reason)}};
}

void print_line(const QJsonObject& object) {
  std::cout
      << QJsonDocument{object}.toJson(QJsonDocument::Compact).toStdString()
      << '\n'
      << std::flush;
}

[[nodiscard]] QJsonObject line_head(QString kind) {
  QJsonObject line = system_json();
  line.insert("tool", QStringLiteral("chart_bench"));
  line.insert("format", json_format);
  line.insert("kind", std::move(kind));
  return line;
}

}  // namespace

BenchController::BenchController(Options options, QObject* parent)
    : QObject{parent}, options_{std::move(options)} {
  watchdog_.setSingleShot(true);
  watchdog_.setInterval(stall_timeout);
  connect(&watchdog_, &QTimer::timeout, this, &BenchController::on_stall);
  data_.set_columns(options_.columns);
}

bool BenchController::animating() const {
  return phase_ == Phase::loading or phase_ == Phase::warmup or
         phase_ == Phase::measuring;
}

void BenchController::start(QQuickWindow& window) {
  window_ = &window;
  if (options_.gpu_timestamps) {
    QQuickGraphicsConfiguration config = window.graphicsConfiguration();
    config.setTimestamps(true);
    window.setGraphicsConfiguration(config);
  }
  window.resize(options_.size.width, options_.size.height);
  hook_render_thread(window);
  connect(&window, &QQuickWindow::sceneGraphError, this,
          [this](QQuickWindow::SceneGraphError, const QString& message) {
            on_scene_graph_error(message);
          });
  connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this,
          &BenchController::on_about_to_quit);
  if (not options_.interactive) {
    monitor_.emplace(gui_stall_timeout);
    watchdog_.start();
  }
  window.show();
  window.raise();
  window.requestActivate();
}

void BenchController::hook_render_thread(QQuickWindow& window) {
  // These run on the render thread (DirectConnection; on the GUI thread with
  // the basic render loop). The controller outlives the window, so `this`
  // is valid whenever the window emits.
  QQuickWindow* const w = &window;
  const auto direct = Qt::DirectConnection;
  connect(
      w, &QQuickWindow::sceneGraphInitialized, this,
      [this, w] {
        if (QRhi* const rhi = w->rhi(); rhi != nullptr) {
          QMetaObject::invokeMethod(
              this, [this, device = read_device(*rhi)] { on_device(device); },
              Qt::QueuedConnection);
        }
      },
      direct);
  connect(
      w, &QQuickWindow::beforeFrameBegin, this,
      [this] { render_.frame_begin = Clock::now(); }, direct);
  connect(
      w, &QQuickWindow::beforeSynchronizing, this,
      [this, w] {
        // The GUI thread is blocked in the sync: its side is read here.
        render_.sync_start = Clock::now();
        render_.tick = std::exchange(tick_, std::nullopt);
        render_.costs = data_.take_costs();
        render_.threaded = QThread::currentThread() != w->thread();
      },
      direct);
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

void BenchController::on_device(const DeviceInfo& device) { device_ = device; }

Checkpoint BenchController::checkpoint() const {
  return {.scenario = static_cast<std::uint32_t>(scenario_index_),
          .run = static_cast<std::uint32_t>(run_),
          .frames = static_cast<std::uint32_t>(records_.size())};
}

void BenchController::on_frame(const RawFrame& frame) {
  threaded_ = frame.threaded;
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
      if (not started_) {
        started_ = true;
        begin_scenario();
      }
      return;
    case Phase::loading:
      on_loading_frame(frame);
      return;
    case Phase::measuring:
      on_measured_frame(frame);
      return;
    case Phase::warmup:
    case Phase::done:
      return;
  }
}

void BenchController::on_loading_frame(const RawFrame& frame) {
  // The second frame whose sync began after the load: Qt Graphs rebuilds a
  // line's QQuickShapePath asynchronously (QQuickShape::setAsynchronous,
  // qtgraphs pointrenderer.cpp:644 in 6.11), so the first may lack it.
  if (frame.sync_start > load_start_ and ++frames_after_load_ == 2) {
    first_frame_ms_ = to_ms(frame.swapped - load_start_);
    frame_ = 0;
    if (options_.warmup_frames == 0) {
      begin_measuring();
    } else {
      set_phase(Phase::warmup);
    }
  }
}

void BenchController::on_measured_frame(const RawFrame& frame) {
  if (window_ != nullptr and not window_->isExposed()) {
    hidden_ = true;
  }
  if (last_swap_) {
    records_.push_back(FrameRecord{
        .interval_ms = to_ms(frame.swapped - *last_swap_),
        .gui_ms = frame.tick ? std::optional{to_ms(frame.sync_start -
                                                   *frame.tick)}
                             : std::nullopt,
        .refill_ms = to_ms(frame.costs.refill),
        .ticks_ms = to_ms(frame.costs.ticks),
        .frame_wait_ms = to_ms(frame.sync_start - frame.frame_begin),
        .render_cpu_ms = to_ms(frame.rendered - frame.sync_start),
        .present_ms = to_ms(frame.frame_end - frame.rendered),
        .gpu_ms = frame.gpu_ms,
        .lines_drawn = frame.costs.lines_drawn});
  }
  last_swap_ = frame.swapped;
  if (records_.size() >= options_.frames) {
    finish_run();
  }
}

void BenchController::advance() {
  tick_ = Clock::now();
  blink_ = not blink_;
  Q_EMIT blinkChanged();
  if (phase_ == Phase::warmup) {
    ++frame_;
    show_pose(frame_, options_.warmup_frames);
    if (frame_ >= options_.warmup_frames) {
      begin_measuring();
    }
  } else if (phase_ == Phase::measuring) {
    // Past the last pose (frames still in flight) the view stays put.
    frame_ = std::min(frame_ + 1, options_.frames);
    show_pose(frame_, options_.frames);
  }
}

void BenchController::show_pose(std::size_t frame, std::size_t total) {
  const double phase = static_cast<double>(frame) / static_cast<double>(total);
  data_.set_view(camera_pose(phase, data_.full()), hover_fraction(phase));
}

const Scenario& BenchController::scenario() const {
  return options_.scenarios.at(scenario_index_);
}

Parts BenchController::parts() const {
  return options_.parts.at(parts_index_);
}

void BenchController::begin_scenario() {
  const auto start = Clock::now();
  std::vector<Series> series;
  series.reserve(scenario().series);
  for (std::size_t k = 0; k < scenario().series; ++k) {
    series.push_back(make_series(k, scenario().points, scenario().gaps));
  }
  generate_ms_ = to_ms(Clock::now() - start);
  const TimeWindow full{.first_ms = year_start_ms,
                        .last_ms = year_start_ms + year_ms};
  data_.set_series(std::move(series), full);
  parts_index_ = 0;
  if (options_.interactive) {
    data_.set_parts(parts());
    data_.set_view(full, std::nullopt);
    std::cerr << "chart_bench: interactive; wheel to zoom, drag to pan, close "
                 "the window to quit\n";
    return;
  }
  begin_parts();
}

void BenchController::begin_parts() {
  data_.set_parts(parts());
  run_ = 0;
  pooled_.clear();
  parts_disturbed_ = false;
  parts_hidden_ = false;
  begin_run();
}

void BenchController::begin_run() {
  static_cast<void>(data_.take_costs());
  frames_after_load_ = 0;
  hidden_ = false;
  set_phase(Phase::loading);
  // The refill happens inside set_view, so the clock starts first.
  load_start_ = Clock::now();
  data_.set_view(data_.full(), std::nullopt);
}

void BenchController::begin_measuring() {
  records_.clear();
  last_swap_.reset();
  frame_ = 0;
  set_phase(Phase::measuring);
}

void BenchController::finish_run() {
  const auto analysis = analyze(records_);
  const bool disturbed =
      hidden_ or (analysis and analysis->disturbed_frames > 0);
  parts_disturbed_ = parts_disturbed_ or disturbed;
  parts_hidden_ = parts_hidden_ or hidden_;
  pooled_.insert(pooled_.end(), records_.begin(), records_.end());
  const std::optional<Summary> interval =
      analysis ? std::optional{analysis->interval} : std::nullopt;
  const double screen = screen_hz(*window_);
  const D69Input input = d69_input(disturbed, interval);

  QJsonObject line = line_head(QStringLiteral("run"));
  line.insert("scenario", to_json(scenario()));
  line.insert("parts", to_qstring(to_string(parts())));
  line.insert("run", static_cast<qint64>(run_ + 1));
  line.insert("runs", static_cast<qint64>(options_.runs));
  // The first run of a data set times creating its lines; the others only
  // a refill.
  line.insert("cold", run_ == 0 and parts_index_ == 0);
  line.insert("frames", static_cast<qint64>(options_.frames));
  line.insert("warmup_frames", static_cast<qint64>(options_.warmup_frames));
  line.insert("graphics", graphics_json(device_, options_, threaded_));
  line.insert("window", window_json(*window_, not hidden_));
  line.insert("columns",
              QJsonObject{{"mode", to_qstring(to_string(options_.columns))},
                          {"count", static_cast<qint64>(data_.columns())}});
  line.insert("refresh", refresh_json(screen, interval));
  line.insert("generate_ms", rounded(generate_ms_));
  line.insert("first_frame_ms", rounded(first_frame_ms_));
  line.insert("frame_interval_ms", to_json(interval));
  line.insert("stages_ms", stages_json(analysis));
  line.insert("lines_drawn", to_json(analysis ? std::optional{analysis->lines_drawn}
                                              : std::nullopt));
  line.insert("disturbed_frames",
              static_cast<qint64>(analysis ? analysis->disturbed_frames : 0));
  line.insert("disturbed", disturbed);
  const QJsonObject verdict = d69_json(input);
  line.insert("d69", verdict);
  print_line(line);

  std::cerr << std::format(
      "chart_bench: {}x{} {} {} run {}/{}: frame interval p95 {} ms (mean "
      "{}); first frame {} ms; D69 {} ({})\n",
      scenario().series, scenario().points, to_string(scenario().gaps),
      to_string(parts()), run_ + 1, options_.runs,
      interval ? rounded(interval->p95) : 0.0,
      interval ? rounded(interval->mean) : 0.0, rounded(first_frame_ms_),
      verdict.value("verdict").toString().toStdString(),
      verdict.value("reason").toString().toStdString());

  if (++run_ < options_.runs) {
    begin_run();
  } else {
    finish_parts();
  }
}

void BenchController::finish_parts() {
  const auto analysis = analyze(pooled_);
  const std::optional<Summary> interval =
      analysis ? std::optional{analysis->interval} : std::nullopt;
  const D69Input input = d69_input(parts_disturbed_, interval);
  QJsonObject line = line_head(QStringLiteral("summary"));
  line.insert("scenario", to_json(scenario()));
  line.insert("parts", to_qstring(to_string(parts())));
  line.insert("runs", static_cast<qint64>(options_.runs));
  line.insert("graphics", graphics_json(device_, options_, threaded_));
  line.insert("window", window_json(*window_, not parts_hidden_));
  line.insert("frame_interval_ms", to_json(interval));
  line.insert("stages_ms", stages_json(analysis));
  line.insert("lines_drawn", to_json(analysis ? std::optional{analysis->lines_drawn}
                                              : std::nullopt));
  line.insert("disturbed", parts_disturbed_);
  const QJsonObject verdict = d69_json(input);
  line.insert("d69", verdict);
  print_line(line);
  std::cerr << std::format(
      "chart_bench: {}x{} {} {} pooled over {} runs: frame interval p95 {} "
      "ms; D69 {} ({})\n",
      scenario().series, scenario().points, to_string(scenario().gaps),
      to_string(parts()), options_.runs, interval ? rounded(interval->p95) : 0.0,
      verdict.value("verdict").toString().toStdString(),
      verdict.value("reason").toString().toStdString());

  if (++parts_index_ < options_.parts.size()) {
    begin_parts();
  } else if (++scenario_index_ < options_.scenarios.size()) {
    begin_scenario();
  } else {
    end(ExitCode::ok);
  }
}

D69Input BenchController::d69_input(
    bool disturbed, const std::optional<Summary>& interval) const {
  return D69Input{
      .scenario = scenario(),
      .parts = parts(),
      .device = device_ ? device_->type : DeviceType::unknown,
      .declared = options_.declared_device,
      .app_api = device_ and device_->api == app_graphics_api(this_platform()),
      .screen_hz = window_ != nullptr ? screen_hz(*window_) : 0.0,
      .disturbed = disturbed,
      .gpu_timestamps = options_.gpu_timestamps,
      .p95_interval_ms = interval ? interval->p95 : 0.0};
}

void BenchController::print_error(QString error, const QString& detail) {
  QJsonObject line = line_head(QStringLiteral("error"));
  line.insert("error", std::move(error));
  if (not detail.isEmpty()) {
    line.insert("detail", detail);
  }
  if (scenario_index_ < options_.scenarios.size()) {
    line.insert("scenario", to_json(scenario()));
    line.insert("parts", to_qstring(to_string(parts())));
    line.insert("run", static_cast<qint64>(run_ + 1));
  }
  line.insert("graphics", graphics_json(device_, options_, threaded_));
  // What the run had measured so far.
  const auto analysis = analyze(records_);
  line.insert("frames_measured", static_cast<qint64>(records_.size()));
  line.insert("frame_interval_ms",
              to_json(analysis ? std::optional{analysis->interval}
                               : std::nullopt));
  line.insert("stages_ms", stages_json(analysis));
  print_line(line);
}

void BenchController::on_stall() {
  print_error(QStringLiteral("stalled"),
              QStringLiteral("no frame for %1 s").arg(stall_timeout.count()));
  std::cerr << std::format("chart_bench: no frame for {} s; giving up\n",
                           stall_timeout.count());
  end(ExitCode::stalled);
}

void BenchController::on_scene_graph_error(const QString& message) {
  print_error(QStringLiteral("scene-graph"), message);
  std::cerr << "chart_bench: scene graph error: " << message.toStdString()
            << '\n';
  end(ExitCode::setup_failed);
}

void BenchController::on_about_to_quit() {
  if (exit_code_ or options_.interactive) {
    return;
  }
  // The window was closed (or the session ended) before the end.
  print_error(QStringLiteral("interrupted"), {});
  std::cerr << "chart_bench: interrupted before the end\n";
  exit_code_ = ExitCode::interrupted;
}

void BenchController::end(ExitCode code) {
  exit_code_ = code;
  set_phase(Phase::done);
  watchdog_.stop();
  QCoreApplication::exit(to_int(code));
}

void BenchController::set_phase(Phase phase) {
  if (phase_ != phase) {
    const bool was_animating = animating();
    phase_ = phase;
    if (was_animating != animating()) {
      Q_EMIT phaseChanged();
    }
  }
}

}  // namespace mov::bench
