// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

#pragma once

// The Qt-free part of the chart benchmark (GH1, D69): command line, synthetic
// data, the scripted camera, frame statistics and D69's rule. The Qt part
// (main.cpp, bench_controller.cpp) drives a window with these.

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

#include "m4.hpp"

namespace mov::bench {

/// The process's exit status. On Windows abort() (a Qt fatal error) also
/// exits with 3; a stall prints a JSON line first, an abort does not.
enum class ExitCode : std::uint8_t {
  ok = 0,
  setup_failed = 1,  ///< no window, no time zone, a scene graph error
  usage = 2,
  stalled = 3,
  interrupted = 4,  ///< the window was closed before the end
};

[[nodiscard]] constexpr int to_int(ExitCode code) {
  return static_cast<int>(code);
}

// What is measured

/// Without or with outages (about 1 % of the samples missing, in bursts).
enum class Gaps : std::uint8_t { none, outages };

/// A data set: `series` series of `points` sample times each, every one
/// spanning the year 2025 at an even step.
struct Scenario {
  std::size_t series;
  std::size_t points;
  Gaps gaps;
  friend constexpr bool operator==(const Scenario&, const Scenario&) = default;
};

/// The chart has five line series (five colors).
inline constexpr std::size_t max_series = 5;

/// What the chart draws: everything, only the lines (no time ticks, grid,
/// crosshair or overview), or only those overlays (no lines). The parts
/// attribute a slow `all` to Qt Graphs or to the overlays.
enum class Parts : std::uint8_t { all, lines, overlays };

/// Decimation columns: one per device pixel (what the screen shows) or per
/// logical pixel (a quarter of the points at a pixel ratio of 2).
enum class Columns : std::uint8_t { device, logical };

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
  Columns columns;
  GraphicsApi graphics_api;
  /// What the user says the GPU is (--device-type); decides over the
  /// driver's report.
  std::optional<DeviceType> declared_device;
  bool gpu_timestamps;  ///< measure GPU time (D69 is not judged then)
  bool interactive;     ///< show the first scenario for use by hand; no runs
  friend bool operator==(const Options&, const Options&) = default;
};

/// `--help`: print usage() and exit.
struct ShowHelp {
  friend constexpr bool operator==(ShowHelp, ShowHelp) = default;
};

using Command = std::variant<Options, ShowHelp>;

/// D69's data set (with outages), the same without, then the prototype's (3
/// series of 87,600 points, for comparison with its numbers); parts `all` and
/// `lines`; 600 measured frames after 120 of warm-up, three runs each;
/// 1280 × 720; device-pixel columns; the app's graphics API.
[[nodiscard]] Options default_options();

/// "<series>x<points>" or "<series>x<points>:gaps", for example "5x525600";
/// 1 to 5 series, 2 to 10,000,000 points.
[[nodiscard]] std::expected<Scenario, std::string> parse_scenario(
    std::string_view text);

/// The arguments after the program name. The message of an error names the
/// argument at fault.
[[nodiscard]] std::expected<Command, std::string> parse_command_line(
    std::span<const std::string_view> args);

[[nodiscard]] constexpr std::string_view usage() {
  return R"(Usage: chart_bench [options]

Qt Graphs fed with M4-decimated data, zoomed and panned by script (GH1, D69).
Prints one JSON line per run and one per scenario and parts (their pooled
summary and D69's verdict) on stdout, and a line for each on stderr. See
tools/bench/chart_bench/README.md.

  --scenario SxP[:gaps]  S series (1-5) of P points over one year, with
                         outages (:gaps) or without; repeatable. Default:
                         5x525600:gaps (D69's), 5x525600, 3x87600
  --parts P              all, lines (no overlays) or overlays (no lines);
                         repeatable. Default: all, lines
  --frames N             measured frames per run (default 600)
  --warmup N             unmeasured frames before them (default 120)
  --runs N               runs per scenario and parts (default 3)
  --size WxH             window size in logical pixels (default 1280x720)
  --columns C            decimate per device (default) or logical pixel
  --graphics-api API     app (default: the app's, Metal on macOS and OpenGL
                         elsewhere), opengl, d3d11, d3d12, metal or vulkan
  --device-type T        integrated or discrete: what the GPU is, when the
                         driver does not say (OpenGL never does)
  --gpu-timestamps       also measure GPU time (then D69 is not judged)
  --interactive          show the first scenario for use by hand: wheel to
                         zoom, drag to pan; no measurement
  -h, --help             this text
)";
}

[[nodiscard]] constexpr std::string_view to_string(Gaps gaps) {
  switch (gaps) {
    case Gaps::none:
      return "none";
    case Gaps::outages:
      return "outages";
  }
  std::unreachable();
}

[[nodiscard]] constexpr std::string_view to_string(Parts parts) {
  switch (parts) {
    case Parts::all:
      return "all";
    case Parts::lines:
      return "lines";
    case Parts::overlays:
      return "overlays";
  }
  std::unreachable();
}

[[nodiscard]] constexpr std::string_view to_string(Columns columns) {
  switch (columns) {
    case Columns::device:
      return "device";
    case Columns::logical:
      return "logical";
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

// Data and the scripted camera

/// 2025-01-01T00:00:00Z.
inline constexpr double year_start_ms = 1'735'689'600'000.0;
inline constexpr double year_ms = 365.0 * 86'400'000.0;

/// Series number `index` of a scenario: `points` sample times (at least 2)
/// from year_start_ms, evenly spaced over the year. Tides, a random-walk
/// surge and noise from a fixed seed, so every platform draws the same data.
/// With outages, about 1 % of the samples are missing in bursts (some 200
/// runs a year); the values of the samples kept are the same as without.
[[nodiscard]] Series make_series(std::size_t index, std::size_t points,
                                 Gaps gaps);

/// The view at `phase` (0 to 1, clamped) of the scripted zoom and pan over
/// `full`: from the whole range down to 1/120 of it (a year to three days)
/// and back, its center swinging across the range. Always inside `full`.
[[nodiscard]] TimeWindow camera_pose(double phase, TimeWindow full);

/// The crosshair's x at `phase` (0 to 1, clamped) as a fraction of the plot
/// width: three sweeps across and back, so the readout changes every frame.
[[nodiscard]] constexpr double hover_fraction(double phase) {
  const double t = std::clamp(phase, 0.0, 1.0);
  const double sweeps = 3.0 * t;
  const double within =
      sweeps - static_cast<double>(static_cast<std::int64_t>(sweeps));
  const double triangle = within < 0.5 ? 2.0 * within : 2.0 - 2.0 * within;
  return 0.05 + 0.9 * triangle;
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

/// One measured frame, its stages in milliseconds. Threaded render loop:
/// the GUI thread animates, evaluates bindings and polishes (gui_ms, which
/// includes refill_ms and ticks_ms), then is blocked while the render thread
/// synchronizes; the render thread waits for a frame slot (frame_wait_ms),
/// synchronizes and records (render_cpu_ms), then submits and presents
/// (present_ms, where a vsync wait shows).
struct FrameRecord {
  double interval_ms;            ///< from the previous frame's swap
  std::optional<double> gui_ms;  ///< animation tick to sync start
  double refill_ms;              ///< decimating and refilling the lines
  double ticks_ms;               ///< computing the time ticks
  double frame_wait_ms;          ///< beforeFrameBegin to beforeSynchronizing
  double render_cpu_ms;          ///< beforeSynchronizing to afterRendering
  double present_ms;             ///< afterRendering to afterFrameEnd
  /// GPU time of an earlier, completed frame (timestamps on only).
  std::optional<double> gpu_ms;
  std::size_t lines_drawn;  ///< line series with points (one per run)
};

/// A stage over the frames of a run: its median and 95th percentile, and its
/// median over the slow frames (interval at or above the run's p95), which
/// says which stage the slow frames spend their time in.
struct StageStats {
  double p50;
  double p95;
  double slow_p50;
  friend constexpr bool operator==(const StageStats&,
                                   const StageStats&) = default;
};

struct FrameAnalysis {
  Summary interval;
  std::optional<StageStats> gui;
  StageStats refill;
  StageStats ticks;
  StageStats frame_wait;
  StageStats render_cpu;
  StageStats present;
  std::optional<StageStats> gpu;
  StageStats lines_drawn;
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
/// - the data has realistic outages, each run drawn as its own line (the
///   no-gap data set is reported for comparison, not judged);
/// - the budget is the chart's alone: the benchmark window holds only the
///   chart (the whole window's frame time is GH2's and G16's);
/// - with vsync, intervals are whole numbers of the display's period: at
///   60 Hz, 33.3 ms is a frame that met 30 fps and 50 ms one that missed it,
///   so the limit sits between the 30 and 24 fps steps. Judged on a display
///   reporting 60 or 120 Hz (variable refresh at those rates included); any
///   other rate leaves the verdict unconfirmed;
/// - an unknown device type is unconfirmed unless --device-type says.
struct D69Rule {
  std::size_t series;
  std::size_t points;
  Gaps gaps;
  double limit_ms;
  std::array<double, 2> refresh_hz;
  double refresh_tolerance_hz;
  DeviceType judged_device;
};

inline constexpr std::string_view d69_limit_text = "36.7";

inline constexpr D69Rule d69{.series = 5,
                             .points = 525'600,
                             .gaps = Gaps::outages,
                             .limit_ms = 36.7,
                             .refresh_hz = {60.0, 120.0},
                             .refresh_tolerance_hz = 1.0,
                             .judged_device = DeviceType::integrated};

/// The data set D69 is judged on: with outages.
inline constexpr Scenario d69_scenario{
    .series = d69.series, .points = d69.points, .gaps = d69.gaps};
/// The same without outages, for comparison.
inline constexpr Scenario d69_no_gap_scenario{
    .series = d69.series, .points = d69.points, .gaps = Gaps::none};
/// The prototype's first data set, for comparison with its numbers.
inline constexpr Scenario prototype_scenario{
    .series = 3, .points = 87'600, .gaps = Gaps::none};

/// The rule in one sentence, for the report.
[[nodiscard]] constexpr std::string_view d69_rule() {
  return "D69: a 95th-percentile frame interval above about 33 ms (judged "
         "as > 36.7 ms, between the 30 and 24 fps steps) of the chart alone, "
         "5 series x 525600 points with outages (one line per run), drawn "
         "with the app's graphics API on an integrated GPU (declared with "
         "--device-type if the driver does not say) and a display at 60 or "
         "120 Hz +/- 1 (variable refresh included), swaps the line renderer "
         "(D67)";
}

static_assert(1000.0 / 30.0 < d69.limit_ms and d69.limit_ms < 1000.0 / 24.0,
              "the limit sits between the 30 and 24 fps steps");
static_assert(detail::decimal_value(d69_limit_text) == d69.limit_ms);
static_assert(d69_rule().contains(d69_limit_text));
static_assert(detail::mentions(d69_rule(), d69.points));
static_assert(d69_rule().contains("5 series"));
static_assert(d69.gaps == Gaps::outages and d69_rule().contains("outages"));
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
  bool gpu_timestamps;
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
/// not-applicable unless it is D69's data set (with outages), the whole
/// chart, the app's graphics API and a GPU of the judged type (the declared
/// type decides over the driver's; a software renderer is never judged);
/// unconfirmed for an unknown type, a display off 60 and 120 Hz, GPU
/// timestamps on or a disturbed run; else pass or fail.
[[nodiscard]] constexpr Judgement judge_d69(const D69Input& input,
                                            const D69Rule& rule = d69) {
  const bool exceeds = input.p95_interval_ms > rule.limit_ms;
  const auto judged = [exceeds](Verdict verdict, std::string_view reason) {
    return Judgement{
        .verdict = verdict, .exceeds_limit = exceeds, .reason = reason};
  };
  if (input.scenario.series != rule.series or
      input.scenario.points != rule.points) {
    return judged(Verdict::not_applicable,
                  "D69 is judged on 5 series x 525600 points only");
  }
  if (input.scenario.gaps != rule.gaps) {
    return judged(Verdict::not_applicable,
                  "D69 is judged with outages; this data set is for "
                  "comparison");
  }
  if (input.parts != Parts::all) {
    return judged(Verdict::not_applicable,
                  "only the whole chart is judged; the parts attribute it");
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
  if (input.gpu_timestamps) {
    return judged(Verdict::unconfirmed,
                  "GPU timestamps were on: judge a run without them");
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
