// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The Qt-free part of the chart benchmark (GH1, D69): command line, synthetic
// data, the scripted zoom and pan, frame statistics and D69's rule. The Qt
// part (main.cpp, bench_controller.cpp) drives a window with these.

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "m4.hpp"

namespace mov::bench {

// ---- Command line
// ------------------------------------------------------------

/// A data set: `series` series of `points` samples each, every one spanning
/// the year 2025 at an even step.
struct Scenario {
  std::size_t series;
  std::size_t points;
  friend constexpr bool operator==(const Scenario&, const Scenario&) = default;
};

/// The chart has five line series (five colors).
inline constexpr std::size_t max_series = 5;

/// D69's data set: five series of a year at 1-minute data.
inline constexpr Scenario d69_scenario{.series = 5, .points = 525'600};
/// The prototype's first data set, kept for comparison with its numbers.
inline constexpr Scenario prototype_scenario{.series = 3, .points = 87'600};

/// The graphics API Qt Quick renders with. `platform_default` leaves Qt's
/// choice: Direct3D 11 on Windows, Metal on macOS, OpenGL on Linux.
enum class GraphicsApi : std::uint8_t {
  platform_default,
  opengl,
  direct3d11,
  direct3d12,
  metal,
  vulkan,
};

/// The window's size in logical (device-independent) pixels.
struct WindowSize {
  int width;
  int height;
  friend constexpr bool operator==(const WindowSize&,
                                   const WindowSize&) = default;
};

struct Options {
  std::vector<Scenario> scenarios;
  std::size_t frames;         ///< measured frames per run
  std::size_t warmup_frames;  ///< unmeasured frames before them
  std::size_t runs;           ///< runs per scenario
  WindowSize size;
  GraphicsApi graphics_api;
  bool interactive;  ///< show the first scenario for use by hand; no runs
  friend bool operator==(const Options&, const Options&) = default;
};

/// `--help`: print usage() and exit.
struct ShowHelp {
  friend constexpr bool operator==(ShowHelp, ShowHelp) = default;
};

using Command = std::variant<Options, ShowHelp>;

/// Both default scenarios, 600 measured frames after 120 of warm-up, three
/// runs each, 1280 × 720, the platform's graphics API.
[[nodiscard]] Options default_options();

/// "<series>x<points>", for example "5x525600"; 1 to 5 series, 2 to
/// 10,000,000 points.
[[nodiscard]] std::expected<Scenario, std::string> parse_scenario(
    std::string_view text);

/// The arguments after the program name. The message of an error names the
/// argument at fault.
[[nodiscard]] std::expected<Command, std::string> parse_command_line(
    std::span<const std::string_view> args);

[[nodiscard]] std::string_view usage();

[[nodiscard]] std::string_view to_string(GraphicsApi api);

// ---- Data and the scripted camera
// --------------------------------------------

/// 2025-01-01T00:00:00Z.
inline constexpr double year_start_ms = 1'735'689'600'000.0;
inline constexpr double year_ms = 365.0 * 86'400'000.0;

/// Series number `index` of a scenario: `points` samples (at least 2) from
/// year_start_ms, evenly spaced over the year. Tides, a random-walk surge and
/// noise from a fixed seed, so every platform draws the same data. Series 0
/// of at least 1,000 points has an outage (two runs).
[[nodiscard]] Series make_series(std::size_t index, std::size_t points);

/// The view at `phase` (0 to 1, clamped) of the scripted zoom and pan over
/// `full`: from the whole range down to 1/120 of it (a year to three days)
/// and back, its center swinging across the range. Always inside `full`.
[[nodiscard]] TimeWindow camera_pose(double phase, TimeWindow full);

// ---- Statistics
// ----------------------------------------------------------------

struct Summary {
  std::size_t count;
  double mean;
  double p50;
  double p95;
  double p99;
  double max;
  friend constexpr bool operator==(const Summary&, const Summary&) = default;
};

/// Nearest-rank percentile (0 < q <= 1) of ascending, non-empty `sorted`:
/// the smallest sample with at least q of the samples at or below it.
[[nodiscard]] double percentile(std::span<const double> sorted, double q);

/// nullopt for no samples.
[[nodiscard]] std::optional<Summary> summarize(std::vector<double> samples);

// ---- D69
// -------------------------------------------------------------------------

/// The device kind as the graphics API reports it (QRhiDriverInfo).
enum class DeviceType : std::uint8_t {
  unknown,
  integrated,
  discrete,
  external,
  virtual_device,
  cpu,
};

[[nodiscard]] std::string_view to_string(DeviceType type);

/// The reported type, corrected for software renderers that report no type
/// (Mesa llvmpipe on OpenGL reports none): a known software renderer's name
/// makes it `cpu`.
[[nodiscard]] DeviceType classify_device(DeviceType reported,
                                         std::string_view device_name);

/// D69 asks for a 95th-percentile frame time of at most "about 33 ms"
/// (30 frames per second). With vsync, frame intervals come in multiples of
/// the display's period: 33.3 ms at 60 Hz is a frame that met 30 fps, so the
/// limit is set between 33.3 and the next step at 120 Hz (41.7 ms).
inline constexpr double d69_limit_ms = 36.7;

enum class Verdict : std::uint8_t { pass, fail, not_applicable };

[[nodiscard]] std::string_view to_string(Verdict verdict);

struct Judgement {
  Verdict verdict;
  bool exceeds_limit;  ///< p95 > d69_limit_ms, whatever the verdict
  std::string_view reason;
  friend constexpr bool operator==(const Judgement&,
                                   const Judgement&) = default;
};

/// The rule in one sentence, for the report.
[[nodiscard]] std::string_view d69_rule();

/// D69 applies to d69_scenario on an integrated GPU (judged also when the
/// type is unknown, with a reason saying so).
[[nodiscard]] Judgement judge_d69(Scenario scenario, DeviceType device,
                                  double p95_interval_ms);

}  // namespace mov::bench
