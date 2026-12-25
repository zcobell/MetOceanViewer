# chart_bench: the chart benchmark (GH1, D69)

`chart_bench` measures the application's chart: its own `app::Chart`, decimation, `ChartView.qml`
and `LineLayer.qml`, on synthetic series, moved by a script. It has two uses:

- **GH1**, the owner's check on real hardware. D69 asks whether the chart is fast enough on an
  integrated GPU: five series of a year at 1-minute data, zooming, with a 95th-percentile frame
  time of at most about 33 ms. If it is not, the lines get another renderer (C-R in
  `docs/chart-design.md`).
- **The stages of a frame**, on any machine: how long the drawing takes, the lines' triangles, the
  copy to the scene graph. `docs/chart-design.md` §2.3 has the numbers of the development host. It
  has no GPU, so they say nothing about one.

It is a developer tool, built by every preset with Qt but the packages' (`MOV_BUILD_CHART_BENCH`).

## GH1, step by step

Build natively, as `tools/dev/README.md` says ("Native build" and "Running the app"): the tool
needs what the application needs, and nothing else.

**macOS** (Terminal):

```sh
cmake --preset ci-macos -DMOV_ENABLE_QT=ON -DMOV_BUILD_CHART_BENCH=ON \
  -DMOV_ENABLE_HARDENING=OFF "-DCMAKE_PREFIX_PATH=$QT_ROOT_DIR"
cmake --build --preset ci-macos --target chart_bench metoceanviewer
cd build/ci-macos/tools/bench/chart_bench
```

**Windows** (x64 Native Tools Command Prompt for Visual Studio 2022):

```bat
cmake --preset ci-windows -DMOV_ENABLE_QT=ON -DMOV_BUILD_CHART_BENCH=ON -DMOV_ENABLE_HARDENING=OFF "-DCMAKE_PREFIX_PATH=%QT_ROOT_DIR%"
cmake --build --preset ci-windows --target chart_bench metoceanviewer
set PATH=%QT_ROOT_DIR%\bin;%PATH%
cd build\ci-windows
```

**Linux** (a desktop session on the machine):

```sh
cmake --preset ci-linux -DMOV_ENABLE_QT=ON -DMOV_BUILD_CHART_BENCH=ON \
  -DMOV_ENABLE_HARDENING=OFF "-DCMAKE_PREFIX_PATH=$QT_ROOT_DIR"
cmake --build --preset ci-linux --target chart_bench metoceanviewer
cd build/ci-linux/tools/bench/chart_bench
```

(`MOV_BUILD_CHART_BENCH` is on by default; naming it also turns it on in a build directory from
before that.)

Before the runs:

- Sit at the machine: no Remote Desktop, VNC or screen sharing, and not the dev container, which
  has no GPU driver.
- Set the display to 60 Hz (MacBook Pro: System Settings → Displays → Refresh Rate → 60 Hertz).
  D69 is judged only at 60 or 120 Hz.
- Use the HiDPI screen (Retina, or Windows at 200 % or more), with the window wholly on it. At a
  pixel ratio under 2 the chart has far fewer pixels, and the verdict is `unconfirmed`.
- Plug a laptop into power, close other programs, and leave the mouse alone.
- Keep the window visible until it closes by itself: the systems slow down or stop the frames of a
  covered window.

Then, with `./` before the name on macOS and Linux (`--device-type discrete` for a discrete GPU):

| # | Command | Time | Write down |
|---|---|---|---|
| 1 | `chart_bench --device-type integrated > gh1.jsonl` | 10 min | the file. The verdict is on the screen too: the line `d69 chart all runs` |
| 2 | `chart_bench --scenario outages --scenario alternate --parts lines --runs 1 > gh1-warm.jsonl` | half a minute | the file |
| 3 | `chart_bench --scenario year --scenario outages --scenario dense --parts lines --cold-cache --frames 200 --runs 1 > gh1-cold.jsonl` | 1 to 2 min | the file |
| 4 | `chart_bench --scenario year --parts lines --gpu-timestamps > gh1-gpu4.jsonl` | 1 min | the file |
| 5 | `chart_bench --scenario year --parts lines --gpu-timestamps --samples 1 > gh1-gpu1.jsonl` | 1 min | the file. 4 less 5 is the price of smooth edges |
| 6 | `chart_bench --scenario compare --interactive` | a minute by hand | a year of three gauges. Zoom in first, with Ctrl (⌘ on macOS) and the wheel or with a pinch: there is little to drag in the whole range. Then drag, with the mouse and with the trackpad. Copy a few lines from the screen: `moves` and `drawings` a frame, and the frame's p95. Does it feel smooth? |
| 7 | `chart_bench --scenario dashes --interactive` | a minute by hand | 60 days, with dashed lines. By eye: are the edges smooth? Do the dashes stay with their line in a slow drag, or crawl? Zoom in until a line leaves the plot: do its dashes stay? Zoom out: they turn solid at once, at about 65 days in the window. Too early or too late? |
| 8 | the application, below | a minute by hand | Qt's times of a frame while you drag the chart, and while you drag the map |

6 and 7 print a line for each second in which the lines were drawn again; moving the pointer alone
prints none. `drawings` is right at 1 a frame, however many `moves` there were.

Number 8 is the whole window, with the map behind the chart. Qt logs its frames, rounded to whole ms.
On macOS, from the same directory:

```sh
QSG_RHI_PROFILE=1 QT_LOGGING_RULES="qt.scenegraph.time.renderloop.debug=true" \
  ../../../src/ui/MetOceanViewer.app/Contents/MacOS/MetOceanViewer 2> gh1-app.log
```

On Linux the program is `../../../src/ui/metoceanviewer`. On Windows, where a program with windows
logs to the debugger unless it is told otherwise:

```bat
set QSG_RHI_PROFILE=1
set QT_LOGGING_RULES=qt.scenegraph.time.renderloop.debug=true
set QT_FORCE_STDERR_LOGGING=1
metoceanviewer.exe 2> gh1-app.log
```

Select a station, choose a year of 6-minute data, and zoom in a little: the whole range cannot be
dragged. Then drag the chart, and after that the map, for some ten seconds each.

Add for each machine: the model, the display with its resolution and refresh rate, and whether it
ran on battery. Paste the files into the working session, or attach them where GH1 is tracked.
`docs/chart-design.md` §2.5 says what follows from them.

Each system draws with the graphics API the application uses: Metal on macOS, OpenGL on Windows
and Linux. `--graphics-api d3d11` gives Direct3D numbers for comparison; they are not judged.

## What a run does

The window is 1280 × 720 logical pixels. For each scenario and each of its parts, three times:

1. sets the chart's content and times the first frame with it;
2. plays the script for 120 frames unmeasured, then for 600 measured: a steady pan, 0.4 % of the
   window a frame, there and back, or `d69`'s tour, a zoom from the year down to three days and
   back while the window swings across. The crosshair moves in every frame;
3. prints a JSON line on stdout and a line for people on stderr.

Then it prints a summary of the three runs' frames together, with the window's pixel ratio and D69's
verdict.

`--parts chart` shows the Details panel's whole chart (`ChartView.qml`), as high as the panel has
it. `--parts lines` shows the lines alone (`LineLayer.qml`), as high as the window: more pixels than
the expanded chart has. The difference is not exactly the axes' price, since the heights differ.

`--parts expanded` shows the expanded chart (`ExpandedChart.qml`), with its legend and overview; it
runs only when asked for. Its size is the window's, whatever width the scenario has. The script sets
the window through `app::Chart`, as the overview's brush does, so a steady pan is a pan by the brush.
`per_frame` counts the panes' lines, not the overview's.

`chart_bench --help` lists the scenarios and the options. Options that change what is measured:

| Option | What it is for |
|---|---|
| `--pointer HZ` | moves the chart as a mouse of that rate does, not once a frame. `drawings` a frame must stay 1 |
| `--cold-cache` | writes 224 MiB before each frame, so that the drawing finds the series in memory, not in the caches. The interval has that time in it, `gui` has not |
| `--samples N` | the samples a pixel of the lines' texture, 4 in the application |
| `--gpu-timestamps` | the GPU's time too. Its queries cost time |

D69 is not judged with any of them, nor with another `--size` or with fewer `--frames`, `--warmup` or
`--runs` than the defaults.

Exit status:

| Code | Meaning |
|---|---|
| 0 | done |
| 1 | could not start: the QML did not load, the time zone `America/Chicago` is missing, or the scene graph failed |
| 2 | a usage error |
| 3 | stalled: no frame for 60 s, or the GUI thread stuck for 90 s. On Windows a Qt fatal error (abort) also exits with 3 |
| 4 | interrupted: the window was closed before the end |

Codes 1 (once the window is up), 3 and 4 come with a JSON line of kind `error`, with the statistics
so far.

## Reading the result

Each line is a JSON object with `kind`: `run`, `summary` or `error`. All of them have `os`, `cpu`,
`qt`, `build` (type, compiler, `hardening`) and `graphics`.

| Field | Meaning |
|---|---|
| `scenario` | `name`, `what`, `series` × `samples`, `step_min`, `gaps`, and `pan_days`, the window of a steady pan (`null` for the tour) |
| `parts` | `chart`, `lines` or `expanded` |
| `options` | what was asked for |
| `graphics` | `app_api` and `requested_api`; `api` (what Qt uses), `device`, `device_type` (decides), `reported_device_type` (the driver's), `declared_device_type` (`--device-type`), `driver` (GL_VERSION on OpenGL), `render_loop` (`threaded` or `basic`) |
| `window` | logical size, `device_pixel_ratio`, `exposed` (false if it was hidden during the run) |
| `refresh` | the screen's rate, the rate that the median interval implies (`null` when too slow to tell), and whether they agree |
| `frame_interval_ms` | the time between frames shown: what the user sees, and what D69 judges |
| `stages_ms` | where a frame's time goes, below |
| `per_frame` | `moves` (the script's or the pointer's), `drawings` and `readouts` the chart computed, `lines` and `points` drawn, `dashed` the series drawn with dashes |
| `disturbed_frames`, `disturbed` | intervals over 250 ms: the machine did something else. A disturbed run is not judged |
| `first_frame_ms`, `generate_ms`, `cold` | a run's only: from the content to its first frame, the time to make the data, and whether this run made the lines rather than fill them again |
| `d69` | the rule, the p95, `exceeds_limit`, and the `verdict` with its `reason` |

A stage has its `p50` and `p95`, and `slow_p50`, its median over the slowest 5 % of the frames, which
says what made them slow (`null` for the GPU if none of those has its time):

| Stage | Thread | What it is |
|---|---|---|
| `gui` | GUI | its work from the chart's turn in the frame to the end of `copy`: the next three, and `copy`. The handlers of the moves before it are not in it |
| `drawing` | GUI | computing the frame: decimation, ticks, words, readout. K3's limit, 2 ms, is on this: a move to the pool (C-P) would take it away, and nothing else |
| `feeding` | GUI | publishing it: the models, the labels, the lines' paths |
| `polish` | GUI | the rest of the layout, most of it the lines' triangles |
| `wait` | GUI | blocked until the render thread has done the frame before |
| `copy` | both | the scene handed over, the GUI thread blocked |
| `recording` | render | the frame's commands |
| `present` | render | submit and swap; a wait for the display shows here |
| `gpu_earlier_frame` | GPU | an earlier, finished frame's, with `--gpu-timestamps` |

### D69's rule

With vsync, frame intervals come in steps of the display's period: 16.7 ms, 33.3 ms and 50 ms at
60 Hz. A p95 of 33.3 ms means frames that met 30 fps, so the tool judges "about 33 ms" as **p95 >
36.7 ms**, between the 30 and 24 fps steps. The owner's rulings (2026-12-15):

1. **Data:** the scenario `d69`: 5 × 525,600 samples with outages, about 1 % of them missing in some
   200 bursts a year. The others are reported for comparison (`not-applicable`).
2. **Budget:** the chart alone, as `--parts chart` shows it. The whole window's frame time is GH2's
   concern (G16).
3. **Limit:** judged at 60 or 120 Hz (± 1 Hz), on an integrated GPU, with the application's graphics
   API, and without a disturbed frame. It has to be the run above: 1280 × 720 at a pixel ratio of 2
   or more, the default frames and runs or more, and an optimized build without hardening, as the
   packages are. At another rate, with an unknown device type and no `--device-type`, with one of
   the four options above, with less than that run or when disturbed, the verdict is `unconfirmed`,
   and its `reason` says why. On a discrete GPU, a software renderer or another API it is `not-applicable`, and
   `exceeds_limit` still says how the run compares.

The rule's text in the report is tied to its constants at compile time (`bench_core.hpp`).
