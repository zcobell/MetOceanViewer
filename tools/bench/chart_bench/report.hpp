// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// What chart_bench prints: a JSON object a line on stdout (README.md, "Reading
// the result"), and a line for people on stderr.

#include <QJsonObject>
#include <QString>
#include <cstdint>
#include <optional>

#include "bench_core.hpp"
#include "scenario.hpp"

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

/// `window`'s device. On its render thread, while its scene graph is up;
/// nullopt without a QRhi (the software renderer).
[[nodiscard]] std::optional<DeviceInfo> read_device(const QQuickWindow& window);

/// How the window was drawn.
struct Rendering {
  std::optional<DeviceInfo> device;
  std::optional<bool> threaded;  ///< the render loop
};

/// The refresh rate the window's screen reports; 0 without one.
[[nodiscard]] double screen_hz(const QQuickWindow& window);

/// Frames to report: a run's, or a scenario's runs pooled.
// Not initialized here: each field is named where one is made.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
struct Measured {
  const Options& options;
  const Scenario& scenario;
  Parts parts;
  const Rendering& rendering;
  const QQuickWindow& window;
  std::optional<FrameAnalysis> analysis;
  bool exposed;    ///< the window was, all the time
  bool disturbed;  ///< by a hidden window or a frame of over 250 ms
};

/// The part of a line that a run and a summary share, with D69's verdict.
[[nodiscard]] QJsonObject measured_json(const QString& kind,
                                        const Measured& measured);

/// An "error" line, for something that ended the benchmark.
struct Failure {
  QString error;
  QString detail;
};
[[nodiscard]] QJsonObject failure_json(const Failure& failure,
                                       const Rendering& rendering,
                                       const Options& options);

/// The statistics of a run that did not end, for a failure_json.
[[nodiscard]] QJsonObject stages_json(const FrameAnalysis& analysis);

/// Milliseconds as the report has them: two decimals.
[[nodiscard]] double rounded(double ms);

void print_line(const QJsonObject& object);

/// The same for people, on stderr: "chart_bench: year chart <what>: ...".
void print_summary(const Measured& measured, const QString& what);

}  // namespace mov::bench
