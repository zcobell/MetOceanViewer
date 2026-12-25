# chart_bench: the chart benchmark on real hardware (GH1, D69)

**This program measures Qt Graphs, which the application no longer uses
(decision 128). Do not run GH1 with it before C15 has ported it to the `Shape`
that draws the chart's lines now. Until then GH1 is the application's own
`[lines-cost]`: `docs/chart-design.md` §2.5 has the command and what to read.**
The rest of this page is as it was written, before the change.

Phase 5's charts use Qt Graphs for the lines and the value axis, fed with data
that we decimate ourselves (M4: first, minimum, maximum and last sample of each
pixel column), with our own overlays for time ticks, grid, crosshair and
overview (decision 67). Decision 69 checks, before Phase 5, that this is fast
enough on real hardware:

> Five series of a year at 1-minute data, zooming. If the 95th-percentile frame
> time exceeds about 33 ms on an integrated GPU, the line renderer is swapped.

`chart_bench` measures exactly that, on one machine per OS (macOS, Windows,
Linux), natively, with a display. The numbers in `docs/gui-design.md` §2.2 come
from Mesa llvmpipe, a software renderer, and say nothing about a GPU.

## What it does

One window (1280 × 720 logical pixels by default) shows the chart alone: the
series as `LineSeries` in a `GraphsView`, refilled with M4-decimated points on
every view change, plus our overlays (time ticks, grid, crosshair with its
readout, the overview). The data is decimated to the plot's device-pixel
columns (`ceil(width × devicePixelRatio)`), so a HiDPI screen gets the load
the app will give it.

Each series is a year of synthetic data on an even step from a fixed seed, so
every machine draws the same data. With outages (`:gaps`) it misses about 1 %
of its samples in about 200 bursts a year, as gauges do. A gap breaks the
line, so each unbroken run of samples is drawn as a `LineSeries` of its own
(Qt Graphs draws a NaN as a point, not a break): that is how the app must draw
gaps, and the report says how many lines a frame drew.

For each scenario and each set of parts (all of the chart, only the lines, or
only the overlays) it does, three times:

1. loads the data at the full year and times the first frame;
2. plays a scripted zoom from the whole year down to three days and back, with
   a pan, and sweeps the crosshair across the plot, for 120 unmeasured warm-up
   frames, then for 600 measured frames;
3. prints one JSON line on stdout and a line on stderr.

After the three runs it prints a summary line: the 95th percentile of all the
runs' frame intervals together, and D69's verdict on it.

The default scenarios are D69's (5 series × 525,600 points with outages), the
same without outages, and 3 × 87,600 (the prototype's, for comparison with the
llvmpipe numbers), each with all parts and with only the lines. That is 18
runs; the whole thing takes 5 to 15 minutes.

The decimation here (`m4.hpp`) is a stand-in the tool owns. Phase 5 designs the
real one, with its chart model.

## Build

Build natively, as in `tools/dev/README.md` ("Native build" and "Running the
app"). You need a C++23 compiler, CMake and Ninja, vcpkg at the baseline in
`vcpkg-configuration.json` with `VCPKG_ROOT` set, and Qt 6.11.3 with the
modules in `QT_MODULES` (`tools/versions.env`) and three that only this tool
needs, `qtgraphs`, `qtquick3d` and `qtshadertools`,
with `QT_ROOT_DIR` set to it. The first configure with Qt builds MapLibre once
(5 to 40 minutes), as for the app. The `ci-*` presets are RelWithDebInfo, a
release build; the configure lines below turn the standard library's
assertions off, as in the shipped app. The report records the build type, the
compiler and the assertions.

**macOS** (Terminal):

```sh
cmake --preset ci-macos -DMOV_ENABLE_QT=ON -DMOV_BUILD_CHART_BENCH=ON \
  -DMOV_ENABLE_HARDENING=OFF "-DCMAKE_PREFIX_PATH=$QT_ROOT_DIR"
cmake --build --preset ci-macos --target chart_bench
build/ci-macos/tools/bench/chart_bench/chart_bench --help
```

**Windows** (x64 Native Tools Command Prompt for Visual Studio 2022):

```bat
cmake --preset ci-windows -DMOV_ENABLE_QT=ON -DMOV_BUILD_CHART_BENCH=ON -DMOV_ENABLE_HARDENING=OFF "-DCMAKE_PREFIX_PATH=%QT_ROOT_DIR%"
cmake --build --preset ci-windows --target chart_bench
set PATH=%QT_ROOT_DIR%\bin;%PATH%
build\ci-windows\chart_bench.exe --help
```

**Linux** (a desktop session on the machine, X11 or Wayland):

```sh
cmake --preset ci-linux -DMOV_ENABLE_QT=ON -DMOV_BUILD_CHART_BENCH=ON \
  -DMOV_ENABLE_HARDENING=OFF "-DCMAKE_PREFIX_PATH=$QT_ROOT_DIR"
cmake --build --preset ci-linux --target chart_bench
build/ci-linux/tools/bench/chart_bench/chart_bench --help
```

Do not measure from the dev container: it has no GPU driver, so it renders
with llvmpipe whatever the host has.

## Run

Before a run:

- Sit at the machine. Not over Remote Desktop, VNC or screen sharing: they
  render or pace frames their own way.
- Set the display to 60 Hz. On a MacBook Pro with ProMotion: System Settings →
  Displays → Refresh Rate → 60 Hertz. D69 is judged only at 60 or 120 Hz.
- If the screen is HiDPI (Retina, or Windows scaling above 100 %), run on it.
- Plug a laptop into power, close other programs, leave the mouse alone.
- Keep the window visible on the main screen until it closes by itself: macOS
  and Windows slow down or stop drawing windows that are covered or minimized.

```sh
chart_bench --device-type integrated > chart-bench-<os>-<gpu>.jsonl
```

`--device-type` says what the GPU is: `integrated` (Intel UHD or Iris, AMD
Radeon Graphics in an APU, Apple silicon) or `discrete`. Give it with OpenGL,
whose driver never says; Metal and Direct3D do, and the type given then
decides over theirs. Without it, a run on OpenGL is `unconfirmed`.

Each OS renders with the API the app uses (`src/ui/startup.cpp`, which follows
MapLibre): Metal on macOS, OpenGL on Windows and Linux. That is what D69
judges. `--graphics-api d3d11` on Windows gives Direct3D 11 numbers for
comparison only (verdict `not-applicable`); if you have time, run it into a
second file.

Options (`--help`): `--scenario SxP[:gaps]` (repeatable), `--parts all|lines|
overlays` (repeatable), `--frames`, `--warmup`, `--runs`, `--size WxH`,
`--columns device|logical`, `--graphics-api`, `--device-type`,
`--gpu-timestamps` (also measures GPU time per frame; its queries cost time,
so such runs are not judged), and `--interactive`, which shows the first
scenario for use by hand (wheel to zoom, drag to pan) and measures nothing.

Exit status:

| Code | Meaning |
|---|---|
| 0 | done |
| 1 | could not start: the QML did not load, the time zone `America/Chicago` is missing (it names the zone), or the scene graph failed (a JSON line with `"error": "scene-graph"`) |
| 2 | a usage error |
| 3 | stalled: no frame for 60 s (a JSON line with `"error": "stalled"` and the statistics so far), or the GUI thread stuck for 90 s (`"thread": "gui"`). On Windows, a Qt fatal error (abort) also exits with 3. |
| 4 | interrupted: the window was closed before the end (`"error": "interrupted"`) |

## Reading the result

Each line is a JSON object with `"kind"`: `run` (one run), `summary` (the
runs of a scenario and parts pooled) or `error`. Every line has `os`, `cpu`
(model, cores), `qt`, `build` (type, compiler, `hardening`) and `graphics`.
The fields of a run:

| Field | Meaning |
|---|---|
| `scenario` | `series` × `points`, `gaps` (`none` or `outages`); `step_s` is the sample step |
| `parts` | `all`, `lines` or `overlays` |
| `graphics` | `app_api` and `requested_api`; `api` (what Qt uses), `device`, `device_type` (decides), `reported_device_type` (the driver's), `declared_device_type` (`--device-type`), `driver` (GL_VERSION on OpenGL), `render_loop` (`threaded` or `basic`), `gpu_timestamps` |
| `window` | logical size, `device_pixel_ratio`, the screen's `refresh_hz`, `exposed` (false if the window was hidden during the run) |
| `columns` | `mode` (`device` or `logical`) and the `count` decimated to |
| `refresh` | the screen's rate, the rate the median interval implies (`inferred_hz`; `null` when the median spans more than 4.5 periods, too slow to tell), and whether they agree (`keeps_period`) |
| `frame_interval_ms` | time between consecutive frames shown: `count`, `mean`, `p50`, `p95`, `p99`, `max`. This is what the user sees, and what D69 judges. |
| `stages_ms` | where a frame's time goes, each as `p50`, `p95` and `slow_p50` (the median over the frames at or above the p95 interval, which says what made them slow): `gui` (GUI thread: from the frame's advance to the sync), `refill` (decimating and refilling the lines), `ticks` (computing the time ticks), `frame_wait` (render thread: frame start to sync), `render_cpu` (sync to rendered), `present` (rendered to frame end: the swap, and the wait for vsync), `gpu_earlier_frame` (GPU time of an earlier completed frame, only with `--gpu-timestamps`) |
| `lines_drawn` | lines (unbroken runs) drawn per frame |
| `disturbed_frames`, `disturbed` | intervals over 250 ms (the machine did something else); a disturbed run is not judged |
| `first_frame_ms` | from loading the data into the lines to the second frame after it: Qt Graphs builds a line's shape asynchronously (`QQuickShapePath` with `asynchronous`, qtgraphs `pointrenderer.cpp`), so the first frame does not show it yet. The first run of a scenario (`cold`) creates its lines; the others time only a refill. |
| `d69` | the rule (text and constants), this run's p95, `exceeds_limit` and the `verdict` with its `reason` |

A summary has `frame_interval_ms` and `stages_ms` over all runs' frames, and
its `d69` verdict is the one to report: it pools the three runs, so one bad
run neither hides nor decides.

### D69's rule

With vsync, frame intervals come in steps of the display's period: 16.7 ms,
33.3 ms and 50 ms at 60 Hz. A p95 of 33.3 ms means frames that met 30 fps, so
the tool judges D69's "about 33 ms" as **p95 > 36.7 ms**, between the 30 and
24 fps steps. The owner's rulings (2026-12-15):

1. **Gaps:** D69 is judged with outages: 5 × 525,600 with `:gaps`, one line
   per run. The same data without gaps is reported for comparison
   (`not-applicable`).
2. **Budget:** the chart alone, as this window shows it, with all parts. The
   whole window's frame time is GH2's concern (G16). `--parts lines` runs say
   how much of a frame the lines take.
3. **Limit:** p95 > 36.7 ms fails. It is judged only at 60 or 120 Hz (± 1 Hz;
   a variable-refresh display counts by the rate the OS reports for it, which
   the report shows beside the rate the frames kept), on an integrated GPU, with the app's graphics
   API, with no GPU timestamps and no disturbed frame. At another refresh rate,
   with an unknown device type (and no `--device-type`), with timestamps or
   when disturbed, the verdict is `unconfirmed`. On a discrete GPU, a software
   renderer, another API or another data set it is `not-applicable`, and
   `exceeds_limit` still says how the run compares.

The `d69` block states the rule, and its text is tied to the constants at
compile time (`bench_core.hpp`).

## Sending the result back

Hand back the `.jsonl` files (one per machine, two for Windows if you ran
Direct3D 11 too) with a line per machine: the model, the display and the
refresh rate it was set to, and whether it ran on battery. They are small text
files: paste them into the working session, or attach them to the issue or
pull request that tracks GH1. G16 records the numbers, with the hosts, in
`docs/gui-design.md`.
