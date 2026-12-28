// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#include "report.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QQuickWindow>
#include <QScreen>
#include <QString>
#include <QSysInfo>
#include <QThread>
#include <QtGlobal>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iostream>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>

#if QT_CONFIG(opengl)
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#endif
#include <rhi/qrhi.h>

#include "bench_core.hpp"
#include "scenario.hpp"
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
  return QJsonObject{
      {"p50", rounded(stage->p50)},
      {"p95", rounded(stage->p95)},
      {"slow_p50", stage->slow_p50 ? QJsonValue{rounded(*stage->slow_p50)}
                                   : QJsonValue::Null}};
}

[[nodiscard]] QJsonObject to_json(const Scenario& scenario) {
  return QJsonObject{
      {"name", to_qstring(scenario.name)},
      {"what", to_qstring(scenario.what)},
      {"series", static_cast<qint64>(scenario.series)},
      {"samples", static_cast<qint64>(scenario.samples)},
      {"step_min", static_cast<qint64>(scenario.step.count())},
      {"gaps", to_qstring(to_string(scenario.gaps))},
      {"pan_days", scenario.pan
                       ? QJsonValue{static_cast<qint64>(scenario.pan->count())}
                       : QJsonValue::Null}};
}

// Each field's statistics, under its name.
template <typename T, std::size_t N>
[[nodiscard]] QJsonObject to_json(const std::array<Field<T>, N>& fields,
                                  const std::array<StageStats, N>& stats) {
  QJsonObject out;
  for (const auto& [field, stage] : std::views::zip(fields, stats)) {
    out.insert(to_qstring(field.name), to_json(std::optional{stage}));
  }
  return out;
}

// What was asked of the runs beside the scenario.
[[nodiscard]] QJsonObject to_json(const Options& options) {
  const auto or_null = [](const std::optional<int>& value) {
    return value ? QJsonValue{*value} : QJsonValue{QJsonValue::Null};
  };
  return QJsonObject{
      {"frames", static_cast<qint64>(options.frames)},
      {"warmup_frames", static_cast<qint64>(options.warmup_frames)},
      {"runs", static_cast<qint64>(options.runs)},
      {"pointer_hz", or_null(options.pointer_hz)},
      {"cold_cache", options.cold_cache},
      {"line_samples", or_null(options.samples)},
      {"gpu_timestamps", options.gpu_timestamps}};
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
      {"requested_api", text(resolve(options.graphics_api, this_platform()))},
      {"declared_device_type", options.declared_device
                                   ? QJsonValue{text(*options.declared_device)}
                                   : QJsonValue::Null},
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

[[nodiscard]] QJsonObject window_json(const QQuickWindow& window,
                                      bool exposed) {
  return QJsonObject{{"width", window.width()},
                     {"height", window.height()},
                     {"device_pixel_ratio", window.effectiveDevicePixelRatio()},
                     {"exposed", exposed}};
}

[[nodiscard]] QJsonObject refresh_json(double screen,
                                       const std::optional<Summary>& interval) {
  const std::optional<double> inferred =
      interval ? infer_refresh_hz(interval->p50, screen) : std::nullopt;
  const bool keeps =
      inferred and std::abs(*inferred - screen) <= d69.refresh_tolerance_hz;
  return QJsonObject{{"screen_hz", rounded(screen)},
                     {"inferred_hz", inferred ? QJsonValue{rounded(*inferred)}
                                              : QJsonValue::Null},
                     {"keeps_period", keeps}};
}

[[nodiscard]] D69Input d69_input(const Measured& m) {
  const std::optional<DeviceInfo>& device = m.rendering.device;
  const Options& options = m.options;
  return D69Input{
      .scenario = m.scenario,
      .parts = m.parts,
      .device = device ? device->type : DeviceType::unknown,
      .declared = options.declared_device,
      .app_api = device and device->api == app_graphics_api(this_platform()),
      .screen_hz = screen_hz(m.window),
      .disturbed = m.disturbed,
      .special_run = options.gpu_timestamps or options.cold_cache or
                     options.pointer_hz.has_value() or
                     options.samples.has_value(),
      .plan = {.frames = options.frames,
               .warmup_frames = options.warmup_frames,
               .runs = options.runs,
               .size = {.width = m.window.width(),
                        .height = m.window.height()}},
      .pixel_ratio = m.window.effectiveDevicePixelRatio(),
      .optimized = is_optimized(MOV_CHART_BENCH_BUILD_TYPE),
      .hardened = MOV_CHART_BENCH_HARDENING != 0,
      .p95_interval_ms = m.analysis ? m.analysis->interval.p95 : 0.0};
}

[[nodiscard]] QJsonObject d69_json(const D69Input& input) {
  const Judgement judgement = judge_d69(input);
  return QJsonObject{{"rule", to_qstring(d69_rule())},
                     {"limit_ms", d69.limit_ms},
                     {"p95_ms", rounded(input.p95_interval_ms)},
                     {"exceeds_limit", judgement.exceeds_limit},
                     {"verdict", to_qstring(to_string(judgement.verdict))},
                     {"reason", to_qstring(judgement.reason)}};
}

[[nodiscard]] QJsonObject line_head(const QString& kind,
                                    const Rendering& rendering,
                                    const Options& options) {
  QJsonObject line = system_json();
  line.insert("tool", QStringLiteral("chart_bench"));
  line.insert("format", json_format);
  line.insert("kind", kind);
  line.insert("graphics",
              graphics_json(rendering.device, options, rendering.threaded));
  return line;
}

}  // namespace

std::optional<DeviceInfo> read_device(const QQuickWindow& window) {
  QRhi* const rhi = window.rhi();
  if (rhi == nullptr) {
    return std::nullopt;
  }
  const QRhiDriverInfo info = rhi->driverInfo();
  const DeviceType reported = to_device_type(info.deviceType);
  return DeviceInfo{
      .backend = QString::fromLatin1(rhi->backendName()),
      .api = to_graphics_api(rhi->backend()),
      .name = QString::fromUtf8(info.deviceName),
      .reported = reported,
      .type = classify_device(
          reported,
          std::string_view{info.deviceName.constData(),
                           static_cast<std::size_t>(info.deviceName.size())}),
      .vendor_id = info.vendorId,
      .device_id = info.deviceId,
      .driver =
          rhi->backend() == QRhi::OpenGLES2 ? opengl_version() : QString{}};
}

double screen_hz(const QQuickWindow& window) {
  const QScreen* const screen = window.screen();
  return screen != nullptr ? screen->refreshRate() : 0.0;
}

double rounded(double ms) { return std::round(ms * 100.0) / 100.0; }

QJsonObject stages_json(const FrameAnalysis& analysis) {
  QJsonObject stages = to_json(stage_fields, analysis.stages);
  stages.insert("gpu_earlier_frame", to_json(analysis.gpu));
  return stages;
}

QJsonObject measured_json(const QString& kind, const Measured& m) {
  const std::optional<Summary> interval =
      m.analysis.transform([](const FrameAnalysis& a) { return a.interval; });
  QJsonObject line = line_head(kind, m.rendering, m.options);
  line.insert("scenario", to_json(m.scenario));
  line.insert("parts", to_qstring(to_string(m.parts)));
  line.insert("options", to_json(m.options));
  line.insert("window", window_json(m.window, m.exposed));
  line.insert("refresh", refresh_json(screen_hz(m.window), interval));
  line.insert("frame_interval_ms", to_json(interval));
  line.insert("stages_ms",
              m.analysis ? stages_json(*m.analysis) : QJsonObject{});
  line.insert("per_frame", m.analysis
                               ? to_json(count_fields, m.analysis->counts)
                               : QJsonObject{});
  line.insert(
      "disturbed_frames",
      static_cast<qint64>(m.analysis ? m.analysis->disturbed_frames : 0));
  line.insert("disturbed", m.disturbed);
  line.insert("d69", d69_json(d69_input(m)));
  return line;
}

QJsonObject failure_json(const Failure& failure, const Rendering& rendering,
                         const Options& options) {
  QJsonObject line = line_head(QStringLiteral("error"), rendering, options);
  line.insert("error", failure.error);
  if (not failure.detail.isEmpty()) {
    line.insert("detail", failure.detail);
  }
  return line;
}

void print_line(const QJsonObject& object) {
  std::cout
      << QJsonDocument{object}.toJson(QJsonDocument::Compact).toStdString()
      << '\n'
      << std::flush;
}

void print_summary(const Measured& m, const QString& what) {
  std::string line = std::format("chart_bench: {} {} {}:", m.scenario.name,
                                 to_string(m.parts), what.toStdString());
  if (m.analysis) {
    const Judgement judgement = judge_d69(d69_input(m));
    line += std::format(" pixel ratio {:g}; frame p50 {:.1f}, p95 {:.1f} ms;",
                        m.window.effectiveDevicePixelRatio(),
                        m.analysis->interval.p50, m.analysis->interval.p95);
    for (const auto& [field, stage] :
         std::views::zip(stage_fields, m.analysis->stages)) {
      line +=
          std::format(" {} {:.1f}/{:.1f}", field.name, stage.p50, stage.p95);
    }
    for (const auto& [field, count] :
         std::views::zip(count_fields, m.analysis->counts)) {
      line += std::format(" {} {}", field.name, count.p50);
    }
    line += std::format("; D69 {} ({})", to_string(judgement.verdict),
                        judgement.reason);
  }
  std::cerr << line << '\n';
}

}  // namespace mov::bench
