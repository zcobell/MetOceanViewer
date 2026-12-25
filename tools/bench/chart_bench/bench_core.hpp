// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The chart benchmark's command line, frame statistics and D69's rule (GH1).
// Without Qt, as scenario.hpp. The Qt part (main.cpp, bench_controller.cpp)
// drives a window with these.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "scenario.hpp"

namespace mov::bench {

/// The process's exit status. On Windows abort() (a Qt fatal error) also
/// exits with 3; a stall prints a JSON line first, an abort does not.
enum class ExitCode : std::uint8_t {
  ok = 0,
  setup_failed = 1,  ///< no window or time zone, a scene graph error
  usage = 2,
  stalled = 3,
  interrupted = 4,  ///< the window was closed before the end
};

[[nodiscard]] constexpr int to_int(ExitCode code) {
  return static_cast<int>(code);
}

// What is measured

/// What the window holds.
enum class Parts : std::uint8_t {
  /// The Details panel's whole chart (ChartView.qml): lines, axes, labels and
  /// crosshair, as high as the panel has it.
  chart,
  /// The lines alone (LineLayer.qml), as high as the window: what is left of
  /// a frame without the axes, over the most pixels.
  lines,
};

/// The graphics API Qt Quick renders with. `app` is the one the app uses on
/// this platform (app_graphics_api).
enum class GraphicsApi : std::uint8_t {
  app,
  opengl,
  direct3d11,
  direct3d12,
  metal,
  vulkan,
};

enum class Platform : std::uint8_t { macos, windows, other };

[[nodiscard]] constexpr Platform this_platform() {
#if defined(__APPLE__)
  return Platform::macos;
#elif defined(_WIN32)
  return Platform::windows;
#else
  return Platform::other;
#endif
}

/// The API the app renders with: MapLibre's (mov::ui::select_graphics_api,
/// src/ui/startup.cpp), Metal on macOS and OpenGL elsewhere. Qt's own default
/// on Windows, Direct3D 11, is a comparison only.
[[nodiscard]] constexpr GraphicsApi app_graphics_api(Platform platform) {
  return platform == Platform::macos ? GraphicsApi::metal : GraphicsApi::opengl;
}

/// `api`, with `app` resolved for `platform`.
[[nodiscard]] constexpr GraphicsApi resolve(GraphicsApi api,
                                            Platform platform) {
  return api == GraphicsApi::app ? app_graphics_api(platform) : api;
}

/// The device kind as the graphics API reports it (QRhiDriverInfo).
enum class DeviceType : std::uint8_t {
  unknown,
  integrated,
  discrete,
  external,
  virtual_device,
  cpu,
};

// Command line

/// The window's size in logical (device-independent) pixels.
struct WindowSize {
  int width;
  int height;
  friend constexpr bool operator==(const WindowSize&,
                                   const WindowSize&) = default;
};

struct Options {
  std::vector<Scenario> scenarios;
  std::vector<Parts> parts;   ///< each scenario runs with each
  std::size_t frames;         ///< measured frames per run
  std::size_t warmup_frames;  ///< unmeasured frames before them
  std::size_t runs;           ///< runs per scenario and parts
  WindowSize size;
  /// The pointer's moves a second. nullopt: one step of the script a frame.
  std::optional<int> pointer_hz;
  bool cold_cache;  ///< empties the CPU's caches before each frame
  /// The samples a pixel of the lines' texture; nullopt for the app's own.
  std::optional<int> samples;
  GraphicsApi graphics_api;
  /// What the user says the GPU is (--device-type); decides over the
  /// driver's report.
  std::optional<DeviceType> declared_device;
  bool gpu_timestamps;  ///< measure GPU time (D69 is not judged then)
  bool interactive;     ///< the first scenario's chart for use by hand
  friend bool operator==(const Options&, const Options&) = default;
};

/// `--help`: print usage() and exit.
struct ShowHelp {
  friend constexpr bool operator==(ShowHelp, ShowHelp) = default;
};

using Command = std::variant<Options, ShowHelp>;

/// The first default_scenarios of `scenarios`, each with the chart and with
/// the lines; 600 measured frames after 120 of warm-up, three runs each;
/// 1280 × 720; the app's graphics API.
[[nodiscard]] Options default_options();

/// The arguments after the program name. The message of an error names the
/// argument at fault.
[[nodiscard]] std::expected<Command, std::string> parse_command_line(
    std::span<const std::string_view> args);

/// What --help prints.
[[nodiscard]] std::string usage();

[[nodiscard]] constexpr std::string_view to_string(Parts parts) {
  switch (parts) {
    case Parts::chart:
      return "chart";
    case Parts::lines:
      return "lines";
  }
  std::unreachable();
}

[[nodiscard]] constexpr std::string_view to_string(GraphicsApi api) {
  switch (api) {
    case GraphicsApi::app:
      return "app";
    case GraphicsApi::opengl:
      return "opengl";
    case GraphicsApi::direct3d11:
      return "d3d11";
    case GraphicsApi::direct3d12:
      return "d3d12";
    case GraphicsApi::metal:
      return "metal";
    case GraphicsApi::vulkan:
      return "vulkan";
  }
  std::unreachable();
}

[[nodiscard]] constexpr std::string_view to_string(DeviceType type) {
  switch (type) {
    case DeviceType::unknown:
      return "unknown";
    case DeviceType::integrated:
      return "integrated";
    case DeviceType::discrete:
      return "discrete";
    case DeviceType::external:
      return "external";
    case DeviceType::virtual_device:
      return "virtual";
    case DeviceType::cpu:
      return "cpu";
  }
  std::unreachable();
}

// Statistics

struct Summary {
  std::size_t count;
  double mean;
  double p50;
  double p95;
  double p99;
  double max;
  friend constexpr bool operator==(const Summary&, const Summary&) = default;
};

/// Nearest-rank percentile: the smallest sample with at least q of the
/// samples at or below it. Preconditions: `sorted` is ascending and not
/// empty, 0 < q <= 1.
[[nodiscard]] double percentile(std::span<const double> sorted, double q);

/// nullopt for no samples.
[[nodiscard]] std::optional<Summary> summarize(std::vector<double> samples);

/// A frame interval above this marks a run disturbed (another program, the
/// window hidden, the machine asleep).
inline constexpr double disturbed_interval_ms = 250.0;

/// One measured frame: its interval, its stages in milliseconds and what was in
/// it. Under the threaded render loop the GUI thread draws, polishes and is
/// then blocked until the render thread has taken the scene over (wait, copy);
/// the render thread goes on to record and present. `gui` is all of the GUI
/// thread's own work: drawing, feeding, polish and copy. K3 judges the first.
struct FrameRecord {
  double interval_ms = 0.0;   ///< from the previous frame's swap
  double gui_ms = 0.0;        ///< the first drawing's start to the polish's
                              ///< end, and the copy
  double drawing_ms = 0.0;    ///< ChartSurface: lines, ticks, words, readout
  double feeding_ms = 0.0;    ///< publishing them: every slot, the paths
  double polish_ms = 0.0;     ///< the rest of the polish: the lines' triangles
  double wait_ms = 0.0;       ///< blocked until the render thread begins
  double copy_ms = 0.0;       ///< blocked while it copies the scene
  double recording_ms = 0.0;  ///< render thread: the frame's commands
  double present_ms = 0.0;    ///< submit and swap, where a wait for vsync shows
  /// Of an earlier, completed frame (timestamps on only).
  std::optional<double> gpu_ms;
  std::size_t moves = 0;     ///< the script's steps, or the pointer's events
  std::size_t drawings = 0;  ///< computed for this frame: one at most, unless
                             ///< the chart's layout asks again
  std::size_t readouts = 0;
  std::size_t lines = 0;
  std::size_t points = 0;
};

/// A stage or a count over the frames of a run: its median and 95th
/// percentile, and its median over the slow frames (interval at or above the
/// run's p95), which says what the slow frames spend their time in.
struct StageStats {
  double p50;
  double p95;
  double slow_p50;
  friend constexpr bool operator==(const StageStats&,
                                   const StageStats&) = default;
};

/// A member of FrameRecord under its name in the report.
template <class T>
struct Field {
  std::string_view name;
  T FrameRecord::* member;
};

inline constexpr std::array stage_fields{
    Field<double>{.name = "gui", .member = &FrameRecord::gui_ms},
    Field<double>{.name = "drawing", .member = &FrameRecord::drawing_ms},
    Field<double>{.name = "feeding", .member = &FrameRecord::feeding_ms},
    Field<double>{.name = "polish", .member = &FrameRecord::polish_ms},
    Field<double>{.name = "wait", .member = &FrameRecord::wait_ms},
    Field<double>{.name = "copy", .member = &FrameRecord::copy_ms},
    Field<double>{.name = "recording", .member = &FrameRecord::recording_ms},
    Field<double>{.name = "present", .member = &FrameRecord::present_ms}};

inline constexpr std::array count_fields{
    Field<std::size_t>{.name = "moves", .member = &FrameRecord::moves},
    Field<std::size_t>{.name = "drawings", .member = &FrameRecord::drawings},
    Field<std::size_t>{.name = "readouts", .member = &FrameRecord::readouts},
    Field<std::size_t>{.name = "lines", .member = &FrameRecord::lines},
    Field<std::size_t>{.name = "points", .member = &FrameRecord::points}};

struct FrameAnalysis {
  Summary interval;
  /// One for one with stage_fields and count_fields.
  std::array<StageStats, stage_fields.size()> stages;
  std::array<StageStats, count_fields.size()> counts;
  std::optional<StageStats> gpu;
  std::size_t disturbed_frames;  ///< intervals above disturbed_interval_ms
};

/// nullopt for no frames.
[[nodiscard]] std::optional<FrameAnalysis> analyze(
    std::span<const FrameRecord> frames);

/// Above this many of the screen's periods, a median interval says nothing
/// about the period: every rate fits some whole number of them.
inline constexpr double max_inferred_periods = 4.5;

/// The display's refresh rate implied by `median_interval_ms` under vsync,
/// where an interval is a whole number of periods: the number of periods
/// nearest to the screen's reported rate. nullopt for a non-positive input
/// or a median of more than max_inferred_periods periods.
[[nodiscard]] constexpr std::optional<double> infer_refresh_hz(
    double median_interval_ms, double screen_hz) {
  if (not(median_interval_ms > 0.0) or not(screen_hz > 0.0)) {
    return std::nullopt;
  }
  const double periods = median_interval_ms * screen_hz / 1000.0;
  if (periods > max_inferred_periods) {
    return std::nullopt;
  }
  const auto whole =
      std::max<std::int64_t>(1, static_cast<std::int64_t>(periods + 0.5));
  return static_cast<double>(whole) * 1000.0 / median_interval_ms;
}

// D69

namespace detail {

[[nodiscard]] constexpr char ascii_lower(char c) {
  return c >= 'A' and c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

/// Whether `text` holds the decimal digits of `number`.
[[nodiscard]] constexpr bool mentions(std::string_view text,
                                      std::size_t number) {
  std::array<char, 20> digits{};
  std::size_t first = digits.size();
  do {
    digits.at(--first) = static_cast<char>('0' + number % 10);
    number /= 10;
  } while (number != 0);
  return text.contains(
      std::string_view{digits.data(), digits.size()}.substr(first));
}

/// The value of "<digits>[.<digits>]", computed exactly as the compiler
/// reads the same literal (one correctly rounded division).
[[nodiscard]] constexpr double decimal_value(std::string_view text) {
  std::int64_t whole = 0;
  std::int64_t scale = 1;
  bool fraction = false;
  for (const char c : text) {
    if (c == '.') {
      fraction = true;
      continue;
    }
    whole = whole * 10 + (c - '0');
    if (fraction) {
      scale *= 10;
    }
  }
  return static_cast<double>(whole) / static_cast<double>(scale);
}

}  // namespace detail

/// The reported type, corrected for software renderers that report no type
/// (Mesa llvmpipe on OpenGL reports none): a known software renderer's name
/// makes it `cpu`.
[[nodiscard]] constexpr DeviceType classify_device(
    DeviceType reported, std::string_view device_name) {
  // Mesa llvmpipe and softpipe (OpenGL), lavapipe (Vulkan), SwiftShader,
  // and Windows' WARP ("Microsoft Basic Render Driver").
  constexpr std::array<std::string_view, 5> software{"llvmpipe", "softpipe",
                                                     "lavapipe", "swiftshader",
                                                     "microsoft basic render"};
  const auto named = [device_name](std::string_view word) {
    return not std::ranges::search(device_name, word, std::ranges::equal_to{},
                                   detail::ascii_lower, detail::ascii_lower)
                   .empty();
  };
  return std::ranges::any_of(software, named) ? DeviceType::cpu : reported;
}

/// D69's rule as data (the owner's rulings of 2026-12-15 included). D69 asks
/// for a 95th-percentile frame time of at most "about 33 ms" (30 frames per
/// second) for five series of a year at 1-minute data on an integrated GPU:
/// - the data has realistic outages (d69_scenario; every other scenario is
///   reported, not judged);
/// - the budget is the chart's alone: the benchmark window holds only the
///   chart (the whole window's frame time is GH2's and G16's);
/// - with vsync, intervals are whole numbers of the display's period: at
///   60 Hz, 33.3 ms is a frame that met 30 fps and 50 ms one that missed it,
///   so the limit sits between the 30 and 24 fps steps. Judged on a display
///   reporting 60 or 120 Hz (variable refresh at those rates included); any
///   other rate leaves the verdict unconfirmed;
/// - an unknown device type is unconfirmed unless --device-type says.
struct D69Rule {
  Scenario scenario;
  double limit_ms;
  std::array<double, 2> refresh_hz;
  double refresh_tolerance_hz;
  DeviceType judged_device;
};

inline constexpr std::string_view d69_limit_text = "36.7";

inline constexpr D69Rule d69{.scenario = d69_scenario,
                             .limit_ms = 36.7,
                             .refresh_hz = {60.0, 120.0},
                             .refresh_tolerance_hz = 1.0,
                             .judged_device = DeviceType::integrated};

/// The rule in one sentence, for the report.
[[nodiscard]] constexpr std::string_view d69_rule() {
  return "D69: a 95th-percentile frame interval above about 33 ms (judged "
         "as > 36.7 ms, between the 30 and 24 fps steps) of the chart alone, "
         "5 series x 525600 samples with outages, drawn "
         "with the app's graphics API on an integrated GPU (declared with "
         "--device-type if the driver does not say) and a display at 60 or "
         "120 Hz +/- 1 (variable refresh included), gives the lines another "
         "renderer (docs/chart-design.md, C-R)";
}

static_assert(1000.0 / 30.0 < d69.limit_ms and d69.limit_ms < 1000.0 / 24.0,
              "the limit sits between the 30 and 24 fps steps");
static_assert(detail::decimal_value(d69_limit_text) == d69.limit_ms);
static_assert(d69_rule().contains(d69_limit_text));
static_assert(detail::mentions(d69_rule(), d69.scenario.samples));
static_assert(d69.scenario.series == 5 and d69_rule().contains("5 series"));
static_assert(d69.scenario.gaps == Gaps::outages and
              d69_rule().contains("outages"));
static_assert(d69.refresh_tolerance_hz == 1.0 and d69_rule().contains("+/- 1"));
static_assert(detail::mentions(d69_rule(), 60) and
              detail::mentions(d69_rule(), 120));

/// `unconfirmed`: the rule applies, but something keeps the run from
/// deciding it (the device type, the display, a disturbed run).
enum class Verdict : std::uint8_t { pass, fail, unconfirmed, not_applicable };

[[nodiscard]] constexpr std::string_view to_string(Verdict verdict) {
  switch (verdict) {
    case Verdict::pass:
      return "pass";
    case Verdict::fail:
      return "fail";
    case Verdict::unconfirmed:
      return "unconfirmed";
    case Verdict::not_applicable:
      return "not-applicable";
  }
  std::unreachable();
}

/// What a verdict is judged on.
struct D69Input {
  Scenario scenario;
  Parts parts;
  DeviceType device;  ///< classify_device's
  std::optional<DeviceType> declared;
  bool app_api;  ///< rendered with the app's graphics API
  double screen_hz;
  bool disturbed;
  /// GPU timestamps, emptied caches, a pointer of its own rate or other
  /// samples a pixel: each changes the time of a frame.
  bool special_run;
  double p95_interval_ms;
};

struct Judgement {
  Verdict verdict;
  bool exceeds_limit;  ///< p95 > the limit, whatever the verdict
  std::string_view reason;
  friend constexpr bool operator==(const Judgement&,
                                   const Judgement&) = default;
};

/// Whether the display reports one of the rule's refresh rates.
[[nodiscard]] constexpr bool judged_refresh(double screen_hz,
                                            const D69Rule& rule = d69) {
  return std::ranges::any_of(rule.refresh_hz, [&](double hz) {
    return screen_hz - hz <= rule.refresh_tolerance_hz and
           hz - screen_hz <= rule.refresh_tolerance_hz;
  });
}

/// D69's verdict on one run or one scenario's pooled runs. In order:
/// not-applicable unless it is D69's scenario, the whole chart, the app's
/// graphics API and a GPU of the judged type (the declared type decides over
/// the driver's; a software renderer is never judged); unconfirmed for an
/// unknown type, a display off 60 and 120 Hz, a special or a disturbed run;
/// else pass or fail.
[[nodiscard]] constexpr Judgement judge_d69(const D69Input& input,
                                            const D69Rule& rule = d69) {
  const bool exceeds = input.p95_interval_ms > rule.limit_ms;
  const auto judged = [exceeds](Verdict verdict, std::string_view reason) {
    return Judgement{
        .verdict = verdict, .exceeds_limit = exceeds, .reason = reason};
  };
  if (input.scenario != rule.scenario) {
    return judged(Verdict::not_applicable,
                  "D69 is judged on the scenario d69 only");
  }
  if (input.parts != Parts::chart) {
    return judged(Verdict::not_applicable,
                  "only the whole chart is judged, not its lines alone");
  }
  if (not input.app_api) {
    return judged(Verdict::not_applicable,
                  "not the app's graphics API on this platform");
  }
  if (input.device == DeviceType::cpu) {
    return judged(Verdict::not_applicable,
                  "software renderer: its numbers rank designs, they say "
                  "nothing about a GPU");
  }
  const DeviceType type = input.declared.value_or(input.device);
  if (type == DeviceType::unknown) {
    return judged(Verdict::unconfirmed,
                  "the driver reports no device type: run again with "
                  "--device-type integrated or discrete");
  }
  if (type != rule.judged_device) {
    return judged(Verdict::not_applicable,
                  "D69's limit is for an integrated GPU");
  }
  if (not judged_refresh(input.screen_hz, rule)) {
    return judged(Verdict::unconfirmed,
                  "the display is not at 60 or 120 Hz: set it to 60 Hz and "
                  "run again");
  }
  if (input.special_run) {
    return judged(Verdict::unconfirmed,
                  "--gpu-timestamps, --cold-cache, --pointer or --samples "
                  "was given: judge a run without them");
  }
  if (input.disturbed) {
    return judged(Verdict::unconfirmed,
                  "disturbed: a frame took over 250 ms, or the window was "
                  "hidden");
  }
  return exceeds ? judged(Verdict::fail, "above the limit")
                 : judged(Verdict::pass, "within the limit");
}

}  // namespace mov::bench
