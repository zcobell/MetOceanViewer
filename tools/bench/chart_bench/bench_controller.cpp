// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "bench_controller.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMetaObject>
#include <QQuickGraphicsConfiguration>
#include <QQuickWindow>
#include <QScreen>
#include <QString>
#include <QSysInfo>
#include <QtGlobal>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iostream>
#include <optional>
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
#include "m4.hpp"

#ifndef MOV_CHART_BENCH_BUILD_TYPE
#define MOV_CHART_BENCH_BUILD_TYPE "unknown"
#endif

namespace mov::bench {

namespace {

using Clock = std::chrono::steady_clock;

// A run that makes no progress for this long ends the benchmark (exit 3).
constexpr std::chrono::seconds stall_timeout{300};

enum ExitCode : int { exit_ok = 0, exit_stalled = 3 };

double to_ms(Clock::duration d) {
  return std::chrono::duration<double, std::milli>(d).count();
}

// Two decimals: the report is read by people.
double rounded(double value) { return std::round(value * 100.0) / 100.0; }

QString to_qstring(std::string_view text) {
  return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QString hex(std::uint64_t id) {
  return QStringLiteral("0x%1").arg(static_cast<qulonglong>(id), 4, 16,
                                    QLatin1Char('0'));
}

DeviceType to_device_type(QRhiDriverInfo::DeviceType type) {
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

// GL_VERSION of the current context (the render thread's, during
// sceneGraphInitialized on OpenGL): the driver's version, e.g. Mesa's.
QString opengl_version() {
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

DeviceInfo read_device(QRhi& rhi) {
  const QRhiDriverInfo info = rhi.driverInfo();
  const DeviceType reported = to_device_type(info.deviceType);
  const std::string name = info.deviceName.toStdString();
  return DeviceInfo{.api = QString::fromLatin1(rhi.backendName()),
                    .name = QString::fromUtf8(info.deviceName),
                    .reported = reported,
                    .type = classify_device(reported, name),
                    .vendor_id = info.vendorId,
                    .device_id = info.deviceId,
                    .driver = rhi.backend() == QRhi::OpenGLES2
                                  ? opengl_version()
                                  : QString{}};
}

QJsonValue to_json(const std::optional<Summary>& summary) {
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

QJsonObject to_json(Scenario scenario) {
  return QJsonObject{
      {"series", static_cast<qint64>(scenario.series)},
      {"points", static_cast<qint64>(scenario.points)},
      {"step_s",
       rounded(year_ms / static_cast<double>(scenario.points) / 1000.0)}};
}

QJsonObject system_json() {
  return QJsonObject{
      {"os", QJsonObject{{"name", QSysInfo::prettyProductName()},
                         {"kernel", QSysInfo::kernelType() + QLatin1Char(' ') +
                                        QSysInfo::kernelVersion()},
                         {"cpu_arch", QSysInfo::currentCpuArchitecture()}}},
      {"qt", QJsonObject{{"runtime", QString::fromLatin1(qVersion())},
                         {"built_with", QStringLiteral(QT_VERSION_STR)}}},
      {"build_type", QStringLiteral(MOV_CHART_BENCH_BUILD_TYPE)}};
}

QJsonValue graphics_json(const std::optional<DeviceInfo>& device) {
  if (not device) {
    return QJsonValue::Null;
  }
  return QJsonObject{
      {"api", device->api},
      {"device", device->name},
      {"device_type", to_qstring(to_string(device->type))},
      {"reported_device_type", to_qstring(to_string(device->reported))},
      {"vendor_id", hex(device->vendor_id)},
      {"device_id", hex(device->device_id)},
      {"driver", device->driver.isEmpty() ? QJsonValue::Null
                                          : QJsonValue{device->driver}}};
}

QJsonObject window_json(const QQuickWindow& window) {
  const QScreen* const screen = window.screen();
  return QJsonObject{
      {"width", window.width()},
      {"height", window.height()},
      {"device_pixel_ratio", window.effectiveDevicePixelRatio()},
      {"refresh_hz", screen != nullptr ? rounded(screen->refreshRate()) : 0.0}};
}

QJsonObject d69_json(Scenario scenario, const std::optional<DeviceInfo>& device,
                     const std::optional<Summary>& intervals) {
  const DeviceType type = device ? device->type : DeviceType::unknown;
  const double p95 = intervals ? intervals->p95 : 0.0;
  const Judgement judgement = judge_d69(scenario, type, p95);
  return QJsonObject{{"rule", to_qstring(d69_rule())},
                     {"limit_ms", d69_limit_ms},
                     {"p95_ms", rounded(p95)},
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

}  // namespace

BenchController::BenchController(Options options, QObject* parent)
    : QObject{parent}, options_{std::move(options)} {
  watchdog_.setSingleShot(true);
  watchdog_.setInterval(stall_timeout);
  connect(&watchdog_, &QTimer::timeout, this, &BenchController::on_stall);
}

bool BenchController::animating() const {
  return phase_ == Phase::loading or phase_ == Phase::warmup or
         phase_ == Phase::measuring;
}

void BenchController::start(QQuickWindow& window) {
  window_ = &window;
  QQuickGraphicsConfiguration config = window.graphicsConfiguration();
  config.setTimestamps(true);
  window.setGraphicsConfiguration(config);
  window.resize(options_.size.width, options_.size.height);
  hook_render_thread(window);
  watchdog_.start();
  window.show();
}

void BenchController::hook_render_thread(QQuickWindow& window) {
  // These run on the render thread (DirectConnection); what the GUI thread
  // needs is handed over with a queued call. The controller outlives the
  // window, so `this` is valid whenever the window emits.
  QQuickWindow* const w = &window;
  connect(
      w, &QQuickWindow::sceneGraphInitialized, this,
      [this, w] {
        if (QRhi* const rhi = w->rhi(); rhi != nullptr) {
          QMetaObject::invokeMethod(
              this, [this, device = read_device(*rhi)] { on_device(device); },
              Qt::QueuedConnection);
        }
      },
      Qt::DirectConnection);
  connect(
      w, &QQuickWindow::beforeSynchronizing, this,
      [this] { sync_start_ = Clock::now(); }, Qt::DirectConnection);
  connect(
      w, &QQuickWindow::afterRendering, this,
      [this, w] {
        gpu_ms_.reset();
        QRhiSwapChain* const chain = w->swapChain();
        QRhiCommandBuffer* const commands =
            chain != nullptr ? chain->currentFrameCommandBuffer() : nullptr;
        if (commands != nullptr) {
          // The GPU time of an earlier, completed frame; 0 when the backend
          // has no timestamps.
          const double seconds = commands->lastCompletedGpuTime();
          if (seconds > 0.0) {
            gpu_ms_ = seconds * 1000.0;
          }
        }
      },
      Qt::DirectConnection);
  connect(
      w, &QQuickWindow::frameSwapped, this,
      [this] {
        const Frame frame{.sync_start = sync_start_,
                          .swapped = Clock::now(),
                          .gpu_ms = gpu_ms_};
        QMetaObject::invokeMethod(
            this, [this, frame] { on_frame(frame); }, Qt::QueuedConnection);
      },
      Qt::DirectConnection);
}

void BenchController::on_device(const DeviceInfo& device) { device_ = device; }

void BenchController::on_frame(const Frame& frame) {
  switch (phase_) {
    case Phase::idle:
      // The window's first frame: everything below is ready.
      if (not started_) {
        started_ = true;
        begin_scenario();
      }
      return;
    case Phase::loading:
      // The second frame whose sync began after the load: Qt Graphs builds
      // line geometry asynchronously, so the first may lack the lines.
      if (frame.sync_start > load_start_ and ++frames_after_load_ == 2) {
        first_frame_ms_ = to_ms(frame.swapped - load_start_);
        frame_ = 0;
        if (options_.warmup_frames == 0) {
          begin_measuring();
        } else {
          set_phase(Phase::warmup);
        }
      }
      return;
    case Phase::measuring:
      if (last_swap_) {
        intervals_ms_.push_back(to_ms(frame.swapped - *last_swap_));
        render_ms_.push_back(to_ms(frame.swapped - frame.sync_start));
        if (frame.gpu_ms) {
          gpu_ms_samples_.push_back(*frame.gpu_ms);
        }
      }
      last_swap_ = frame.swapped;
      if (intervals_ms_.size() >= options_.frames) {
        finish_run();
      }
      return;
    case Phase::warmup:
    case Phase::done:
      return;
  }
}

void BenchController::advance() {
  blink_ = not blink_;
  Q_EMIT blinkChanged();
  const auto pose = [this](std::size_t total) {
    const double phase =
        static_cast<double>(frame_) / static_cast<double>(total);
    set_view(camera_pose(phase, data_.full()));
  };
  if (phase_ == Phase::warmup) {
    ++frame_;
    pose(options_.warmup_frames);
    if (frame_ >= options_.warmup_frames) {
      begin_measuring();
    }
  } else if (phase_ == Phase::measuring) {
    // Past the last pose (frames still in flight) the view stays put.
    frame_ = std::min(frame_ + 1, options_.frames);
    pose(options_.frames);
  }
}

const Scenario& BenchController::scenario() const {
  return options_.scenarios.at(scenario_index_);
}

void BenchController::begin_scenario() {
  const auto start = Clock::now();
  std::vector<Series> series;
  series.reserve(scenario().series);
  for (std::size_t k = 0; k < scenario().series; ++k) {
    series.push_back(make_series(k, scenario().points));
  }
  generate_ms_ = to_ms(Clock::now() - start);
  const TimeWindow full{.first_ms = year_start_ms,
                        .last_ms = year_start_ms + year_ms};
  data_.set_series(std::move(series), full);
  run_ = 0;
  if (options_.interactive) {
    set_view(full);
    std::cerr << "chart_bench: interactive; wheel to zoom, drag to pan, close "
                 "the window to quit\n";
    watchdog_.stop();
    return;
  }
  begin_run();
}

void BenchController::begin_run() {
  watchdog_.start();
  static_cast<void>(data_.take_fill_time());
  frames_after_load_ = 0;
  set_phase(Phase::loading);
  // The refill happens inside viewChanged's handlers, so the clock starts
  // first.
  load_start_ = Clock::now();
  set_view(data_.full());
}

void BenchController::begin_measuring() {
  intervals_ms_.clear();
  render_ms_.clear();
  gpu_ms_samples_.clear();
  last_swap_.reset();
  frame_ = 0;
  static_cast<void>(data_.take_fill_time());
  set_phase(Phase::measuring);
}

void BenchController::finish_run() {
  const double fill_ms = to_ms(data_.take_fill_time());
  const auto intervals = summarize(intervals_ms_);
  const auto render = summarize(render_ms_);
  const auto gpu = summarize(gpu_ms_samples_);
  QJsonObject line = system_json();
  line.insert("tool", QStringLiteral("chart_bench"));
  line.insert("format", 1);
  line.insert("scenario", to_json(scenario()));
  line.insert("run", static_cast<qint64>(run_ + 1));
  line.insert("runs", static_cast<qint64>(options_.runs));
  line.insert("cold", scenario_index_ == 0 and run_ == 0);
  line.insert("frames", static_cast<qint64>(options_.frames));
  line.insert("warmup_frames", static_cast<qint64>(options_.warmup_frames));
  line.insert("graphics", graphics_json(device_));
  line.insert("window", window_json(*window_));
  line.insert("generate_ms", rounded(generate_ms_));
  line.insert("first_frame_ms", rounded(first_frame_ms_));
  line.insert("frame_interval_ms", to_json(intervals));
  line.insert("render_thread_ms", to_json(render));
  line.insert("gpu_ms", to_json(gpu));
  line.insert("refill_ms_per_frame",
              rounded(fill_ms / static_cast<double>(options_.frames)));
  const QJsonObject d69 = d69_json(scenario(), device_, intervals);
  line.insert("d69", d69);
  print_line(line);

  std::cerr << std::format(
      "chart_bench: {}x{} run {}/{}: frame interval p95 {} ms (mean {}, p99 "
      "{}); first frame {} ms; D69 {} ({})\n",
      scenario().series, scenario().points, run_ + 1, options_.runs,
      intervals ? rounded(intervals->p95) : 0.0,
      intervals ? rounded(intervals->mean) : 0.0,
      intervals ? rounded(intervals->p99) : 0.0, rounded(first_frame_ms_),
      d69.value("verdict").toString().toStdString(),
      d69.value("reason").toString().toStdString());

  if (++run_ < options_.runs) {
    begin_run();
  } else if (++scenario_index_ < options_.scenarios.size()) {
    begin_scenario();
  } else {
    set_phase(Phase::done);
    watchdog_.stop();
    QCoreApplication::exit(exit_ok);
  }
}

void BenchController::on_stall() {
  QJsonObject line{{"tool", QStringLiteral("chart_bench")},
                   {"format", 1},
                   {"error", QStringLiteral("stalled")},
                   {"run", static_cast<qint64>(run_ + 1)},
                   {"graphics", graphics_json(device_)}};
  if (scenario_index_ < options_.scenarios.size()) {
    line.insert("scenario", to_json(scenario()));
  }
  print_line(line);
  std::cerr << std::format("chart_bench: no progress for {} s; giving up\n",
                           stall_timeout.count());
  QCoreApplication::exit(exit_stalled);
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

void BenchController::set_view(TimeWindow view) {
  view_ = view;
  Q_EMIT viewChanged();
}

}  // namespace mov::bench
