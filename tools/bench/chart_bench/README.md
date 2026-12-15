# chart_bench: the chart benchmark on real hardware (GH1, D69)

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

One window (1280 × 720 logical pixels by default) shows the chart: five
`LineSeries` in a `GraphsView`, refilled with M4-decimated points on every view
change, plus the overlays and the overview brush. For each scenario it:

1. generates the data (a fixed seed, so every machine draws the same data);
2. per run, loads it at the full year and times the first frame;
3. plays a scripted zoom from the whole year down to three days and back, with
   a pan, for 120 unmeasured warm-up frames, then for 600 measured frames;
4. prints one JSON line on stdout and a one-line summary on stderr.

The scenarios are 5 series × 525,600 points (D69's: a year at 1 minute) and
3 × 87,600 (the prototype's, for comparison with the llvmpipe numbers), three
runs each. The whole thing takes one to two minutes on a GPU.

The decimation here (`m4.hpp`) is a stand-in the tool owns. Phase 5 designs the
real one, with its chart model.

## Build

Build natively, as in `tools/dev/README.md` ("Native build" and "Running the
app"). You need a C++23 compiler, CMake and Ninja, vcpkg at the baseline in
`vcpkg-configuration.json` with `VCPKG_ROOT` set, and Qt 6.11.3 with the
modules in `QT_MODULES` (`tools/versions.env`; `qtgraphs` is one of them),
with `QT_ROOT_DIR` set to it. The tool is built only with `MOV_ENABLE_QT`, and
the first configure with it builds MapLibre once (5 to 40 minutes), as for the
app. Use a release-type preset: the `ci-*` presets are RelWithDebInfo. The
report records the build type.

**macOS** (Terminal):

```sh
cmake --preset ci-macos -DMOV_ENABLE_QT=ON "-DCMAKE_PREFIX_PATH=$QT_ROOT_DIR"
cmake --build --preset ci-macos --target chart_bench
build/ci-macos/tools/bench/chart_bench/chart_bench --help
```

**Windows** (x64 Native Tools Command Prompt for Visual Studio 2022):

```bat
cmake --preset ci-windows -DMOV_ENABLE_QT=ON "-DCMAKE_PREFIX_PATH=%QT_ROOT_DIR%"
cmake --build --preset ci-windows --target chart_bench
set PATH=%QT_ROOT_DIR%\bin;%PATH%
build\ci-windows\tools\bench\chart_bench\chart_bench.exe --help
```

**Linux** (a desktop session on the machine, X11 or Wayland):

```sh
cmake --preset ci-linux -DMOV_ENABLE_QT=ON "-DCMAKE_PREFIX_PATH=$QT_ROOT_DIR"
cmake --build --preset ci-linux --target chart_bench
build/ci-linux/tools/bench/chart_bench/chart_bench --help
```

Do not measure from the dev container: it has no GPU driver, so it renders
with llvmpipe whatever the host has.

## Run

Before a run: plug a laptop into power, close other programs, and leave the
mouse alone. Keep the window visible on the main screen until it closes by
itself: macOS and Windows slow down or stop drawing windows that are covered or
minimized.

```sh
chart_bench > chart-bench-<os>-<gpu>.jsonl
```

- **Windows: run it twice.** Once as above (Qt's default there, Direct3D 11),
  once with `--graphics-api opengl`, into a second file. The app itself renders
  with OpenGL on Windows, because MapLibre needs it
  (`mov::ui::select_graphics_api`), so the OpenGL numbers are the ones that
  apply to the app.
- macOS uses Metal and Linux OpenGL, both what the app uses.
- If you have a HiDPI screen (Retina, or Windows scaling above 100 %), run on
  it: the report records the device pixel ratio.

Options (`--help`): `--scenario SxP` (repeatable), `--frames`, `--warmup`,
`--runs`, `--size WxH`, `--graphics-api`, and `--interactive`, which shows the
first scenario for use by hand (wheel to zoom, drag to pan) and measures
nothing.

Exit status: 0 done, 1 the window did not load, 2 a usage error, 3 a run made
no progress for 300 s (it then prints a JSON line with `"error": "stalled"`).

## Reading the result

Each line is one run. The fields that matter:

| Field | Meaning |
|---|---|
| `scenario` | `series` × `points`; `step_s` is the sample step |
| `graphics` | `api` (OpenGL, D3D11, Metal, ...), `device`, `device_type` (`integrated`, `discrete`, `cpu` for a software renderer, ...), `driver` (GL_VERSION on OpenGL) |
| `window` | logical size, `device_pixel_ratio`, the screen's `refresh_hz` |
| `frame_interval_ms` | time between consecutive frames shown: `mean`, `p50`, `p95`, `p99`, `max` over the measured frames. This is what the user sees, and what D69 judges. |
| `render_thread_ms` | the render thread's share of each frame (sync to swap) |
| `gpu_ms` | GPU time per frame where the backend has timestamps (the tool turns them on); `null` otherwise |
| `refill_ms_per_frame` | GUI-thread time per frame spent decimating and refilling the series |
| `first_frame_ms` | from loading the data into the series to the second frame after it (Qt Graphs builds line geometry asynchronously). `cold` marks the first run. |
| `d69` | the rule, the limit, this run's p95 and the `verdict`: `pass`, `fail` or `not-applicable`, with the `reason` |

With vsync, frame intervals come in steps of the display's period: 16.7 ms,
33.3 ms and 50 ms at 60 Hz. A p95 of 33.3 ms means frames that met 30 fps, so
the tool judges D69's "about 33 ms" as p95 > 36.7 ms. The rule is judged only
for 5 × 525,600 on an integrated GPU (also when the driver does not say what it
is, with a reason asking you to confirm); other runs say `not-applicable` and
still show whether they exceed the limit.

## Sending the result back

Hand back the `.jsonl` files (one per machine, two for Windows) with a line
per machine: the model, the display and its refresh rate, and whether it ran on
battery. They are small text files: paste them into the working session, or
attach them to the issue or pull request that tracks GH1. G16 records the
numbers, with the hosts, in `docs/gui-design.md`.
