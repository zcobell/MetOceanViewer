# MetOceanViewer v5 — Phase 5 design: charts and export

Status: **built**. The page describes the chart, the comparison and the export as they are. What
is still open: the run on real hardware (§2.5, §11.2), one provisional answer (§11.4) and the
points of §12.

**Reading order.** §0 (overview, then the decisions) → §3 (layers and the renderer boundary)
→ §5 (pipeline) → §6 (app objects) → §7 (UI). For reference: §2 (facts), §4 (threads),
§8 (tests), §9 (which files), §10 (risks), §11 (the owner's answers) and §12 (open points).

Inputs:
- `docs/rearchitecture-plan.md` (plan);
- `docs/gui-design.md` (GD, Phase 4's design, whose seams this page fills);
- `docs/core-design.md` (CD);
- `docs/providers-design.md` (PD);
- `tools/bench/chart_bench/` (the bench that GH1 runs);
- two mockups, neither in the repository (D79):
  - **A2**, the whole-app re-mock (`build/mockups/A2`, D49);
  - **GM**, the compare mockup (`build/mockups/out3/`, screens GM-A1 to GM-A4), which the
    owner has not reviewed. D88 settled its main questions;
- the **chart mockups** (CM), §7's visual reference, also outside the repository: §7.0.

| Tag | Meaning | Defined in |
|---|---|---|
| `D#` | owner decision | plan §6 |
| `K#` | this page's own decision | §0.3 |
| `Q#` | question to the owner, with the decision | §11.1, §11.4 |
| `N#` | choice that the drawings raised | §11.3 |
| `C-P`, `C-R` | decimation on the pool; a line renderer of our own. Built only if GH1 asks for them | §9 |
| `S#`, `G#`, `GH1` | Phase 4 decisions, work packages, the chart hardware check | GD §0.2, §9 |

---

## 0. Overview and decisions

### 0.1 The pipeline in one picture

```text
                 pool                                       GUI thread
Fetched ──▶ derive_display ──▶ shared_ptr<const Displayed> ──▶ Details::install ──────┐
            ShownSeries + PlotSeries (§5.1)                    CompareChartFeed (§6.3) ┤
            ZoneOffsets (§5.5)                                                         │
                                                   Chart::set_content(content, policy) ▼
                                    app::Chart: content, visibility, viewport (one owner each)
                                                          │
                              ChartSurface (panel | expanded): panes, dirty flags,
                              one recompute per frame (§6.1)
              ┌──────────────────────────┬─────────────┴───────────────┬──────────────────┐
      lines + markers            time ticks, value ticks           crosshair, readout
      per pane, series           (level 1: content, viewport,      (level 2: cursor)
              ▼                   geometry)        ▼                       ▼
      ui LineLayer (a Shape      ui overlays: GridLines, TimeAxis, ValueLabels, Crosshair,
      per series, markers)       ReadoutCard (TextLabel / NumberLabel only)

Export: press ─▶ app::Export: ExportSnapshot, plan_export (GUI, no sample read) ─▶ FileDialog
  data:  pool: prepare_export, write (station netCDF: written by NetcdfQueue) ─▶ GUI: toast, unlock
  image: pool: chart_picture ─▶ PNG: pool paints and encodes │ PDF: GUI paints QPdfWriter
         ─▶ pool: atomic write ─▶ GUI: toast, unlock
```

The data's path down the layers: `view` (Qt-free) does everything that can be a pure function
over values, such as decimation, ticks, axis groups, viewport arithmetic and export planning.
`app` (Qt Core) owns the state, the threads and the wording. `ui` draws: it has the line layer,
overlays, dialogs and the painter.

### 0.2 Owner decisions applied here

| D | In short | Where |
|---|---|---|
| 58 | The expanded chart is an in-window expansion of the Details chart | §7.2 |
| 59, 88 | Compare up to 6 stations in slots A–F with fixed colors. One query serves the set; each station fetches, cancels and retries alone. Series share an axis only when quantity, unit and datum match; otherwise they stack on one time axis, never on dual y-axes. Overlay and Stacked views. Shift-click adds a station; a plain click shows a candidate row and keeps the set. Selection and Details stay single-station. No set-wide datum switch | §6.3, §7.3 |
| 60, 70 | Tide predictions are a series on each gauge, drawn as the predicted series; gauge-less prediction stations chart like any station | §5.6, §7.1 |
| 67, 128 | A stock Qt Quick `Shape` draws the lines from our M4-decimated data; D67 had chosen Qt Graphs. Our overlays draw everything else: the date ticks in the display zone, the value axis (K12, Q4), the grid, the crosshair and readout, and the overview brush; zoom at the cursor and pan are ours too. The fallback replaces only the line renderer | §2.4, §3.2, §5, §7 |
| 68 | PDF export is vector, painted from the same chart model; PNG renders the chart (K13 paints it from the same picture, Q22) | §6.4 |
| 69 | GH1 verdict rule: p95 > 36.7 ms at 60/120 Hz on an integrated GPU, with outages | §2.3 |
| 27, 34, 14, 15 | CSV long format; daily values; station netCDF (CF DSG); IMEDS at fixed precision: the io writers as built | §6.4 |
| 52 | No automatic datum shift; compare members keep their own datum | §6.3, §6.4 |
| 56, 96, 97 | Palette slots; contrast fixes move OKLab lightness only as far as the test needs; a control's boundary meets 3:1 | §7.5 |
| 72, 85 | QML is tested from the C++ harness; screenshot tests check targeted pixels | §8 |
| 105 | Open provider set: no per-provider switch in chart, compare or export code | §3.1, §6.3 |
| 118 | Parameter, Datum and Range are pinned under the Details header. Details shows one parameter at a time | §7.1, §7.3 |
| 119 | Range is the fetch window. Zoom and pan never fetch. A "Showing … · Reset" pill returns to it | §5.4, §7.1 |
| 120 | Units and zone are one setting (`DisplaySetting`), edited from the units line and in Settings | §6.2, §7.1 |
| 121 | A range may run past now when the CO-OPS parameter includes predictions | §7.1 |
| 123 | Amended by D128: Qt Graphs and its libraries (about 16.5 MB on Linux) are not in the packages. C-R stays the fallback if GH1 fails, now of the Shape | §2.5, §3.3 |
| 124 | This page's open questions are decided as recommended (2026-12-23) | §11.1 |
| 125 | The chart is built as drawn (§7.0), with the choices N1 to N7 (2026-12-23) | §7, §11.3 |
| 127 | A reading marked missing breaks the line by the station's usual interval | §5.1 |
| 129 | Quitting while an export is saved asks first | §6.4 |
| 144, 147 | Lines of new data draw in; motion only where it says something | §7.1 |
| 107, 110 | Qt's FileDialog; a slow action shows a progress toast after about a second | §6.4, §7.4 |

### 0.3 This page's decisions

| # | Topic | Decision |
|---|---|---|
| K1 | Drawing index | `view::PlotSeries` holds a series' value samples packed into contiguous arrays (times, doubles), its runs and a min/max index: blocks of 16, nodes `{min, max, imin, imax}`, ties going to the earlier sample. A column's first and last points are its end samples. There is no index of `core::Bucket`s: a fold of them costs some twenty times a min/max scan (§2.3). |
| K2 | Gaps | A line always breaks at a Dry sample. It breaks across Missing samples when the step between the values on either side is longer than the station's interval there, by more than a quarter. It breaks across absent rows when the step is longer than 3 × the local step. The interval is that of the sustained stretch (12 like steps) the gap lies in. A gap in no such stretch has the shortest of these: the intervals of the stretches beside it, and the usual interval, which is the median step between all the values (10 steps or more). The local step is the larger of two medians, of the 8 steps on each side; the median of an even count is its lower middle (§5.1). Runs are joined into polylines **before** summarizing: two runs whose gap is shorter than one column's duration become one polyline. This is an approximation: such a gap draws as a vertical stroke. A series draws at most 256 polylines; beyond that only the gaps wider than the 256th widest are drawn, which can join gaps of up to (n + 1) / 256 columns. A polyline shorter than a column gets a marker (§5.2). Decided (Q2). |
| K3 | Decimation thread | On the GUI thread, synchronously, at most once per frame of the window, with two invalidation levels (§6.1). It is simple (no generation, no mailbox, no stale frame), and it keeps the lines, ticks and crosshair of one frame on one window: the `Shape` is not asynchronous, so new lines show in the next frame, with the overlays. **Trigger:** decimation moves to the pool (C-P) if the drawing takes more than 2 ms p95 on GH1 hardware, at the expanded width × DPR 2 and 6 series with the adversaries. "The drawing" is the bench's `drawing` stage: what C-P would move, and not the rest of the GUI thread's frame. It is judged zoomed out and at 32 samples a column, with a warm and a cold cache; the worst counts (§4). The dev host is over 2 ms (§2.3: 6.4 ms with six series over a year, of the 13.7 ms that the GUI thread needs for the frame), but it is a shared, loaded VM: decimation stays on the GUI thread, and the owner's GH1 run decides. |
| K4 | Zones in Qt-free code | `view` has no tz database. `app` builds a checked `view::ZoneOffsets` table from `QTimeZone` on the pool: offsets in seconds, transitions over the chart's span, abbreviations per period. `view::time_ticks` walks local civil time over it (§5.5). |
| K5 | Chart objects and names | `app::Chart` holds the content, the visibility and the viewport. `app::ChartSurface` is one drawing of it (`panel`, `expanded`) with its geometry, cursor and frame. A surface has **panes**: one value axis each, stacked on the shared time axis. Nothing is named `view` or `plot`; the window gadget is `window` (§6.1). |
| K6 | Line-renderer boundary | `LineLayer.qml` draws the lines and markers of one pane and nothing else. Its written interface is in §3.2. The overview is another instance. A renderer swap changes only `LineLayer.qml` and the feeder behind it, as D128's did, so nothing is injected (§3.2). |
| K7 | Axis compatibility | Series share a pane when `view::axis_key(meta, station)` matches: the axis quantity (`core::axis_quantity`: a prediction is its observed quantity, a gust its wind speed), the unit and an `AxisDatum`. STND matches only within one station. An unset datum or unit matches within one source: a project layer, or one station of a network (§5.6). |
| K8 | x extent | A chart spans the requested range joined with `[first sample, last sample + 1 ms)`, so a station that stops reporting shows the empty stretch (§5.4). "The fetched range" on screen is this span. |
| K9 | Files | `app::Export` makes every file, data and image alike, by an atomic write (`io::write_file_atomic`). `ui` hands it bytes or a byte producer, never a path it writes itself (§6.4). |
| K10 | Testable QML | The `qt`-label harness tests use the real `LineLayer`: a `Shape` draws its lines on Qt Quick's software renderer too (seen on Linux). There is no stub. If macOS or Windows fails there, the chart cases move to the `gui` label on that OS (§8). |
| K11 | Measures | In compare, the measure (Observed, Predicted, Residual) is a display choice over each member's displayed series, so changing it fetches nothing. `view::Measure` is a closed enum; Phase 6 turns it into a variant (§6.3). |
| K12 | Value labels | Our `NumberLabel` overlay draws the value labels from the start. Stacked panes share one label gutter as wide as the widest label (§7.1). Decided (Q4). |
| K13 | Images | PNG and PDF are painted by `ui::ChartPainter` from one `ChartPicture`, a pure function computed on the pool. There is no `grabToImage`, no pixel-ratio change and no wait for a render (§6.4). Decided (Q22). |
| K14 | Column grid | Column edges sit at absolute multiples of `q = ceil(span / n)` ms, so a pan at a fixed zoom keeps every column's summary (no shimmer). `ColumnGrid::make` is total (§5.3). |
| K15 | Export types | `view::ExportRequest` is a variant of `DataExport` and `ImageExport`. It is asked of an `ExportSnapshot`, a variant of the Details chart and the compare chart. `view::plan_export` checks the request in a pinned order, without reading a sample, and returns an `ExportPlan`, which holds the chosen series. Nothing else can make an `ExportPlan`. `app::Export` plans at the press and writes only a plan (§6.4). |
| K16 | Export threads and cancel | A snapshot of values is taken at press. Shaping and writing run as one task on the pool; a station netCDF is shaped there and written by a second task, on the queue. `FileSaver` owns the stop flag; a running task finishes with a value (a cancel is the `Cancelled` error value), and a write still queued is dropped (`TaskStop::drop_if_queued`). The lock is released in one place, `FileSaver::finish`. The destructor raises the stop (§4, §6.4). |
| K17 | Compare export | Members are grouped by export column key (quantity, unit, datum token); each group is one `StationTable`, and every member keeps its own datum. CSV writes several tables into one file. IMEDS and station netCDF write one table: an IMEDS file has one datum and unit line, so IMEDS refuses mixed datums (Q29), and station netCDF refuses mixed datums for one quantity (Q23). Members that are not ready, sit out or have no samples are skipped and listed in the done toast (Q24) (§6.4). |
| K18 | Compare fetch | One `StationFetch` per member behind a seam with an adopt sink. Results are keyed by a never-reused `MemberId` and a display key. The set's range is resolved once. The selected station's member is seeded from Details. A fetch is never destroyed inside its own signals (§6.3). |
| K19 | One owner each | `Chart` owns the visibility of its series, and Details' chips read and write it there. In compare the member owns it, since a member can have no line; the feed passes it to its `Chart` (§6.3). `Chart::set_content(content, ContentPolicy)` decides whether the window and the visibility are reset or restored; Details and the compare feed choose the policy (§6.1). |
| K20 | Now | When now lies inside the window, a thin vertical line marks it. Observed and Residual end at the last observation; Predicted goes on (§7.1). Decided (Q32). |
| K21 | Missing under the cursor | The readout says what the line does. Where the line is unbroken it shows the line's nearest value, and that value's time when it is not the sample under the crosshair ("1.25 m at 12:40"). It says "Missing" only where the line is broken. So an outage never reads as a neighbor's value, unless D127 draws the line through it (§5.7). |
| K22 | The card and the map's controls | They never meet: the controls have the window's bottom left corner, and the card runs down to the attribution (§7.1; decisions 163 and 164, in place of Q30 and N1). |
| K23 | Free space at the top | The y range leaves free pixels at the top of the first pane while the zoom pill (34) or the "Now" label (16) stands there, so neither covers a line (§5.6, §7.1). |

### 0.4 Facts taken from the mockups

| Fact | Source |
|---|---|
| Observed line width 2, other lines 1.5; overview 64 px tall; brush band with a 2 px accent border and handles of 8 × 26 | A2, expanded chart |
| Expanded-chart layout: header (title, station, unit line, view switch, Table, Export, Close), legend column with values at the cursor, panes, overview | A2, expanded chart |
| Slot letters A–F in fixed colors (the colors themselves come from our tokens, §7.5); the letter beside every line, legend row, readout row and map ring | GM, notes "Colors" |
| A member without the measure stays in the set, dimmed, with the reason ("sits out") | GM-A2, row D |
| At 5 and 6 members the rows become two-column chips; the candidate row says why Add is off at 6 | GM-A4 |
| Wind beside water level gets its own pane; past two panes the panel is cramped | GM-A4, notes "Panel space" |
| Residual needs no common datum, so every CO-OPS gauge shares one residual pane | GM-A2 |

---

## 1. Scope

### 1.1 What there is

1. **The Details chart:**
   - lines broken at gaps, value labels, time ticks and labels in the display zone, grid;
   - a crosshair with a readout of every shown series;
   - cursor-anchored zoom (Ctrl-wheel, pinch), drag pan, keyboard control, the "Showing … · Reset"
     pill (D119);
   - residual and other axis groups as stacked panes (K7);
   - a line at now when the range runs past it (K20);
   - a layout that keeps the chart in view in the smallest window (K22).
2. **The expanded chart** (D58) in a `ModalHost`: legend with values at the cursor, the
   overview brush, Export, and a Table view of the visible window.
3. **Compare** (D88):
   - the compare set, its panel and the candidate row;
   - per-member fetches, the measure, axis groups, Overlay and Stacked;
   - slot rings and letters on the map; Shift-click and Shift+Enter.
4. **Export:**
   - CSV, IMEDS and station netCDF of the selected station or of the compare set;
   - PNG and vector PDF painted from the chart's picture (K13).
5. Chart tokens and their contrast cases in both themes and in high contrast.
6. The chart in the three packages, with `--self-test=render` drawing one of its lines.
7. `tools/bench/chart_bench` on the shipped chart, with compare and adversary scenarios.
8. `io::assemble` and `io::in_system`: the CLI and the app both shape their exports with these. A
   CSV holds several tables, an IMEDS file one (Q29).
9. Units for station netCDF differ between the two front ends:
   - the CLI refuses `--units english` with a netCDF output (a usage error, `docs/cli.md`, "Units"):
     the user typed a contradiction;
   - the app converts to netCDF's canonical units and says so in the done toast
     (`unit_converted`): its units are a display preference, and the user asked for a valid
     file.

### 1.2 Deferred

| What | Phase |
|---|---|
| Model-vs-observed statistics (D53), pairing (D51, D71), datum shift by hand (D52) | 6 |
| HWM map classes, scatter and regression views (D54) | 6 |
| Statistics over a window, peak search (over `core::summarize` on the pool; there is no summary index) | 6 |
| Cross-station statistics (peak lag, peak difference) | 6 (Q16) |
| The compare set and the chart's viewport in `.movs` sessions (D57, D78) | 6 |
| Per-member query exceptions (another USGS parameter or datum for one member) | after parity (Q9) |
| Manual y range, log axes, printing from the app | after parity (Q20) |
| Export progress in rows or bytes (the writers have no progress hook) | after parity |
| Screen-reader passes on each OS | 6 (GD §1.2) |
| Predictions from a harmonics file on the chart | with H9 (they arrive as a predicted series; nothing here changes) |

### 1.3 What is ready for later phases

| Seam | What it takes | For |
|---|---|---|
| `app::Chart` content | provider-neutral series with a role, a color and an owner `StationRef`, any number per pane | Phase 6 model series (role `model`) beside a gauge's observed |
| `view::axis_key`, `view::value_ticks`, the grid and readout overlays, `ChartPainter` | axis and tick rules, overlays and a painter that assume no time axis on x | Phase 6 scatter and regression views (value ticks on both axes) |
| `view::Viewport`, the compare members | plain values | Phase 6 session snapshot |
| `app::Export` | the shown and other series of the selected station or of the compare set, checked, shaped and written as CSV, IMEDS or netCDF, and an image of their `Chart`. **No entry for anything else**: a table, a text or a picture of another kind has no way in. That seam is Phase 6's P17 | the model series that a comparison shows |
| `view::Measure` | a closed enum of what a member shows | Phase 6 makes it a variant with Model and Model − observed (GM notes Q4) |

---

## 2. Facts this page rests on

### 2.1 Qt 6.11.3 APIs (checked 2026-12-21)

Checked against the installed headers (`~/Qt/6.11.3/gcc_64/include`). No Qt documentation is
installed there; the rows with a `.cpp` file were read in Qt's source.

| Fact | Where |
|---|---|
| `QPdfWriter(QIODevice*)`, `setResolution`, `setTitle`, `setCreator`, `setPdfVersion` | `QtGui/qpdfwriter.h:26-65` |
| `QTimeZone::offsetData`, `hasTransitions`, `transitions(from, to)` returning `OffsetData{atUtc, offsetFromUtc, abbreviation, …}` | `QtCore/qtimezone.h:164-200` |
| `QAccessible::Chart` is a role (`Accessible.Chart` in QML) | `QtGui/qaccessible_base.h:213` |
| `QLocale::measurementSystem()` | `QtCore/qlocale.h:1094` |
| `PathMultiline` draws several polylines in one `ShapePath`; `paths` takes a `QList<QList<QPointF>>` as it is, compares it with the old one, and must not hold an empty polyline | `qml/QtQuick/plugins.qmltypes:11868-11871`; `qquickpath.cpp` |
| `Shape` has `asynchronous` and `preferredRendererType` (6.6). `ShapePath.scale` is applied to the points before the line is stroked, so the width stays in pixels | `qquickshape_p.h:362-365`; `qquickshape.cpp` |
| An item's layer: a refused sample count becomes the nearest the platform has; without multisample render buffers Qt warns and draws the layer without | `qsgrhilayer.cpp`; `qrhi.cpp` |
| Qt's thread page (doc.qt.io `threads-modules.html`, not checked locally) lists `QImage`, `QPrinter` and `QPicture` as paint devices usable off the GUI thread; `QPdfWriter` is not listed | — |

### 2.2 Our own code

What the design leans on below the chart:

| Fact | Where |
|---|---|
| A `core::Sample` is a variant (a value, Missing, Dry), so a min/max scan needs a packed array of doubles | `mov/core/sample.hpp` |
| `STND` is a station's own zero, comparable only within that station; USGS gage height is STND | `mov/core/datum.hpp`, `mov/core/provider/usgs.hpp` |
| `core::StopToken` wraps a predicate, so two flags compose in one token | `mov/core/stop_token.hpp` |
| `providers::run_guarded` is a plain `QtConcurrent::run` with no stop source, and a continuation after a cancelled future does not run | `mov/providers/guarded.hpp`; `qfuture_impl.h` |
| `view::start_choice`, `relist` and `adopt_series` are the only sources of a station's default choice (D105) | `mov/view/query_state.hpp` |

### 2.3 Measured (dev container, Xeon E5-2696 v4, GCC 14 -O3, release)

**Which index.** At 5 × 525,600 one-minute samples and 2,560 columns, zoomed out:

| Kernel | Time per frame |
|---|---|
| `core::summarize` of every column | ~101 ms |
| A `Bucket` block pyramid, partial blocks of up to 2 × 63 samples per column | ~63 ms worst, ~32 ms mean |
| `min_element` and `max_element` over each column's doubles | ~8 ms |
| Min/max blocks of 16 over contiguous doubles, level 0 only | ~1.0 ms |

A `Bucket` fold costs about 38 ns a sample against about 2 ns for a min/max loop: hence K1.

**Edges and queries** (the `ColumnGrid`, its sample edges and one `MinMaxIndex` query per column;
`tests/view/bench_chart_kernel.cpp`), the median and p95 of 5 runs of 101 frames on the same
host while it ran other jobs:

| Kernel frame, 2,560 columns | 5 series | 6 series |
|---|---|---|
| Zoomed out (~205 samples a column) | 1.31 / 1.39 ms | 1.59 / 1.65 ms |
| Zoomed out, cold cache (64 MB streamed before each frame) | 3.30 / 3.53 ms | |
| Zoomed out, pan sweep | 1.33 / 1.40 ms | |
| 32 samples a column | 0.24 / 0.28 ms | 0.28 / 0.33 ms |

Zoomed out costs more than 32 samples a column, because its edge searches and nodes spread over the
whole year. K3 is judged at both, warm and cold. Cold, 5 series take 3.3 ms here. That is past K3's
2 ms before anything is drawn, so the bench reports cold frames on their own. This host is not the
judged hardware (Q27).

**`decimate`** adds the polylines and writes the points. Measured over 6 series of a year of minutes
and 2,560 columns: `mov_view_tests "[decimate][benchmark]"`, Release, GCC 14, on the same host with
the Slurm node to itself. The process ran three times; each cell is the range of the three medians /
the highest p95. A warm frame directly follows another frame. Before a cold one, 224 MiB are
streamed (four times the last-level cache). Every scenario runs once a round, in shuffled order, for
101 rounds (31 cold):

| 6 series, ms | No gaps | Every second sample Dry | Outages of 1 to 600 min | 1- and 6-min steps | Times up to 20 s late |
|---|---|---|---|---|---|
| Zoomed out: edges and queries alone | 1.59–2.20 / 2.70 | 1.26–1.56 / 1.96 | 1.94–2.41 / 2.97 | 1.25–1.53 / 1.86 | 1.60–2.23 / 2.86 |
| Zoomed out | 1.84–2.77 / 3.42 | 1.49–2.01 / 2.50 | 2.09–2.63 / 3.18 | 1.44–1.82 / 2.34 | 1.83–2.72 / 3.64 |
| Zoomed out, pan sweep | 1.79–2.61 / 3.14 | 1.53–1.96 / 2.45 | 2.11–2.65 / 3.08 | 1.42–1.77 / 2.19 | 1.83–2.64 / 3.08 |
| Zoomed out, cold cache | 4.79–5.03 / 5.85 | 3.99–4.19 / 4.58 | 4.27–4.57 / 5.26 | 3.50–3.75 / 4.32 | 4.77–5.09 / 5.62 |
| 32 samples a column | 0.41–0.45 / 0.56 | 0.58–0.63 / 0.75 | 0.58–0.61 / 0.74 | 0.45–0.49 / 0.59 | 0.42–0.46 / 0.57 |
| 32 samples a column, cold cache | 1.32–1.41 / 1.69 | 1.00–1.09 / 1.31 | 0.97–1.08 / 1.40 | 0.91–1.05 / 1.21 | 1.28–1.43 / 1.65 |
| 2 samples a column (most gaps) | 0.24–0.30 / 0.38 | 0.25–0.29 / 0.37 | 0.16–0.20 / 0.25 | 0.24–0.30 / 0.38 | 0.24–0.31 / 0.38 |
| 1 sample a column | 0.16–0.19 / 0.23 | 0.17–0.21 / 0.25 | 0.13–0.16 / 0.18 | 0.16–0.19 / 0.22 | 0.16–0.19 / 0.21 |

**These numbers are indicative, not a verdict on K3.** The host is a shared VM: the load average
was still 3.7 at the end of the runs, and the third run's zoomed-out medians are about a third
lower than the first's. Earlier runs, taken under load, gave zoomed-out medians without gaps of 2.3
and 4.5 ms.

What holds in every run:
- Zoomed out, a frame without gaps takes 1.8 to 2.8 ms, and about 5 ms cold. At 32 samples a
  column every shape takes less than 2 ms, warm or cold.
- Most of it is the edges and the queries. `decimate` adds 0.15 to 0.6 ms zoomed out.
- Outages make the edge searches slower (0.8 to 0.9 ms against 0.2). A cadence change and uneven
  times do not.
- `MinMaxIndex::query` must be inlined in the column loop. With a second caller in the same source
  file GCC 14 stopped inlining it, and `decimate` was 2 to 17 % slower. So `visible_range` has a
  file of its own.

**The whole GUI-thread frame**: `QT_SCALE_FACTOR=2 xvfb-run -a chart_bench --scenario all`
(2026-12-24, Release, GCC 14, no GPU: Mesa's llvmpipe with two threads, 2.2 GHz Xeon E5-2696 v4,
load average about 17 on its 20 cores; the rows of the solid predictions and of the 60 days were run
later, at about 15; those of a run's line styles on 2026-12-29, at about 12, when the 60 days of
short dashes took 6.9 / 7.7). One run of 100 frames of a steady pan; each cell is the median / the
p95, in ms. A pan costs the GUI thread its *drawing* (`make_drawing` and the readout), its *feeding*
(every slot of the frame, the feeder's and the paths' among them), the shapes' *triangles* with the
rest of the polish, and their *copy* to the scene graph, for which it waits. The render thread then
*records* the frame's commands. The chart is six series over 1,280 × 720 px, as high as the expanded
chart could be. In the rows named "Card" it is the Details card's three over 441 × 720:

| Pan of | Lines, points | Drawing | Feeding | Triangles | Copy | **GUI thread** | Recording | GUI thread, cold | Whole chart in the card, GUI thread |
|---|---|---|---|---|---|---|---|---|---|
| A year of minutes | 6, 55,518 | 6.4 / 7.5 | 3.4 / 4.0 | 3.1 / 5.5 | 0.8 / 1.1 | **13.7 / 17.5** | 3.3 / 3.8 | 14.2 / 15.0 | 13.6 / 16.8 |
| The same with outages | 6, 55,506 | 6.7 / 7.9 | 3.2 / 4.0 | 3.0 / 7.0 | 0.7 / 0.9 | **13.8 / 17.6** | 3.3 / 3.6 | 13.4 / 14.7 | 13.7 / 15.4 |
| The same, every second sample Dry | 6, 52,705 | 4.9 / 5.8 | 2.9 / 3.4 | 2.8 / 4.4 | 0.7 / 0.9 | **11.3 / 14.1** | 3.1 / 3.7 | 11.5 / 12.7 | 11.8 / 15.5 |
| The same, a long gap a day | 1,536, 37,074 | 5.6 / 6.2 | 2.8 / 3.5 | 2.0 / 2.8 | 0.5 / 0.6 | **10.9 / 14.3** | 2.2 / 2.4 | 10.6 / 11.6 | 10.7 / 17.3 |
| 5 days of it, 2.8 samples a column | 6, 38,938 | 1.1 / 1.8 | 2.3 / 2.8 | 2.0 / 2.5 | 0.5 / 0.6 | **5.9 / 7.8** | 2.5 / 3.0 | 5.6 / 6.2 | 6.2 / 6.6 |
| 32 samples a column | 6, 54,157 | 2.5 / 2.8 | 3.1 / 3.4 | 2.9 / 3.2 | 0.8 / 0.9 | **9.2 / 10.2** | 3.4 / 4.1 | 8.5 / 9.0 | 9.1 / 10.1 |
| 30 days, 30 min lost every 6 h | 726, 51,217 | 2.1 / 2.5 | 3.4 / 4.3 | 2.8 / 3.4 | 0.7 / 0.8 | **9.1 / 11.8** | 3.2 / 3.5 | 8.4 / 9.3 | 9.2 / 10.1 |
| A year of 6 min | 6, 45,751 | 2.5 / 2.8 | 2.6 / 2.8 | 2.3 / 2.9 | 0.6 / 0.7 | **8.1 / 9.3** | 2.8 / 3.2 | 7.6 / 8.3 | 8.1 / 8.8 |
| A year of hourly predictions, solid (§5.2) | 6, 34,093 | 1.0 / 1.2 | 2.3 / 3.0 | 1.9 / 2.5 | 0.5 / 0.6 | **5.7 / 7.3** | 2.0 / 2.8 | 5.4 / 5.6 | 5.6 / 6.0 |
| The same dashed, before §5.2's rule | 6, 34,093 | 0.9 / 1.1 | 2.1 / 2.3 | 32.8 / 38.2 | 5.4 / 6.2 | **41.4 / 46.6** | 27.0 / 36.6 | 36.2 / 38.5 | 13.7 / 18.3 |
| 60 days of them, dashed | 6, 8,652 | 0.4 / 0.5 | 0.7 / 0.8 | 5.4 / 5.7 | 1.0 / 1.1 | **7.6 / 8.0** | 6.3 / 8.6 | 7.4 / 7.8 | 3.4 / 3.7 |
| 32 days of a run in long dashes | 6, 4,620 | 0.4 / 0.4 | 0.5 / 0.5 | 1.8 / 2.0 | 0.4 / 0.4 | **3.0 / 3.3** | 1.1 / 1.3 | not run | 2.8 / 3.4 |
| 60 days of a run in dots | 6, 8,652 | 0.4 / 0.5 | 0.6 / 0.7 | 9.2 / 10.9 | 2.1 / 2.3 | **12.3 / 14.2** | 8.4 / 9.3 | not run | 5.1 / 5.8 |
| D69's tour, 5 series | 22, 42,291 | 1.2 / 5.0 | 2.5 / 3.4 | 2.3 / 2.9 | 0.6 / 0.8 | **6.8 / 11.8** | 2.7 / 3.1 | 6.2 / 10.1 | 7.7 / 14.8 |
| Card, 30 days of 6 min, 3 series | 3, 7,836 | 0.4 / 0.4 | 0.6 / 0.7 | 0.8 / 0.9 | 0.2 / 0.2 | **2.0 / 2.2** | 0.6 / 0.7 | 1.9 / 2.3 | 2.0 / 2.4 |
| Card, a year of minutes, 3 series | 3, 10,691 | 1.6 / 1.7 | 0.7 / 0.8 | 3.1 / 3.4 | 0.5 / 0.6 | **5.9 / 6.3** | 2.2 / 2.4 | 6.3 / 8.1 | 4.1 / 4.3 |

- **K3's 2 ms are far off on this host**: the drawing of six series over a year takes 6.4 ms at
  the median and 7.5 at the p95. C-P would leave the other 7 ms of the frame on the GUI thread. The
  Mac decides (Q27).
- **A cold cache does not slow the whole frame** (at most 0.5 ms at the median). Between two drawings the
  application lays out and renders a frame, so the series have left the caches anyway: a drawing of
  a year takes 5 to 7 ms here, and `decimate` alone took 2 to 3 above.
- **Dashes were the slow part: they cost by a line's length in pixels, not its points.** A year of
  predictions 720 px high goes up and down some 1,400 times. Dashed, its triangles took 33 ms a
  frame, and the GUI thread 41 in all, more than D69 allows. The dashes could not be told apart, so
  such a line is solid now (§5.2): 5.7 ms. A window of 60 days, near the longest that keeps its
  dashes, takes 7.6. At the card's height a year of predictions took 13.7 ms dashed, and takes 5.6.
- **The line styles of a run** (§5.2), each near the longest window that keeps its pattern: long
  dashes cost less than half of the short ones, as their window is about half as long. Dots cost 1.8
  times as much as short dashes over the same 60 days, and less than a year of minutes.
- Many lines cost no more than many points: 1,536 lines, K2's cap for six series, take 11 ms.
- **One drawing a frame** (§6.1): a frame had 31 moves with a pointer of 125 Hz and 259 with one of
  1,000 Hz (this host draws four frames a second). Each time it had one drawing and one readout.
  With plain zero timers in place of `ui::FrameTimerSource` a separate, faster run (80 frames a
  second) had 6.2 drawings a frame at 1,000 Hz.
- Not in the table: how long the GUI thread waits for the render thread before the copy, and the
  GPU's time, which includes the cost of four samples a pixel (§3.2). GH1 has both (§2.5).
- **The expanded chart in a window of 1,280 × 800** (`--size 1280x800 --parts expanded`,
  2026-12-25, one run of 60 frames, load average about 12): panning a year of minutes, six series,
  takes the GUI thread 12.2 / 13.4 ms (drawing 5.0 / 5.7, feeding 3.7 / 4.1, triangles 2.5 / 2.9,
  copy 0.9 / 1.2), and a year of predictions 6.1 / 7.0. The Details card's chart took 14.4 / 16.0
  and 6.6 / 10.1 in the same job. With a pointer of 1,000 Hz a frame had 86 moves and one drawing.
  The bench sets the window through `Chart::zoomAt` and the brush through `panStartTo`; from there
  on the two pans do the same work. Neither draws the overview again (§7.2).
- **Lines that draw in** (§7.1; 2026-12-27, Release, 1,280 × 720 at a pixel ratio of 1, load
  average 16, medians / p95 of 230 frames): the chart computes nothing, and the GUI thread has 0.01
  / 0.03 ms a frame. What is left is drawing the pixels, here on the CPU (llvmpipe). That takes 13 /
  18 ms a frame for the card with a year of minutes and 14 / 46 for six series of it; a pan of the
  same takes 19 / 22 and 49 / 52. Measured while the lines took 300 ms with OutCubic; the cost of a
  frame does not depend on that. In the application, 1,280 × 1,000 over the map (a debug build), the
  300 ms with the card growing had 15 frames of 17 / 19 ms. Later the same day, load average 8, the
  800 ms had 51 frames of 10 / 13 with the card still.
- **The card that grows** (2026-12-27, the application, `QSG_RENDERER_DEBUG=render`): over ten
  runs of the residual's pane coming and going, 13 to 18 frames each, the window was drawn once a
  frame. Only two other things were drawn: the pane's lines, once as the pane came, and the picture
  of the pane, once as it went. The card's shadow is computed in the window's own pass
  (`RaisedSurface`).
- **The `Shape` beside Qt Graphs** (§2.4), at 140 px of height: a pan took 1.2 to 12.6 ms on the
  `Shape`, and 7.3 to 308 ms on Qt Graphs.

### 2.4 Why not Qt Graphs

D67 chose Qt Graphs, and the line layer was first built on it. Then its pans were measured (§2.3,
the last point), and the owner chose the `Shape` (D128). What spoke against Qt Graphs 6.11.3:

- **Time.** It hands its lines to a `Shape` with Qt's curve renderer, which triangulates every
  line on the CPU, about 0.9 µs a point, in each frame of a pan. A GPU does not take that away.
- **Many lines.** Each refilled line made that `Shape` compute the bounds of all its paths anew:
  6 lines took 5 ms, 768 took 217 ms and 1,536 (K2's cap for six series) 541 to 564 ms.
- **Workarounds.** An emptied line could leave its old points on the screen, a new color waited
  for another change, and the hidden axes still made text items of their own. The layer needed a
  pool of lines in a fixed order, a signal emitted by hand and an exception in the plain-text
  check.
- **Size.** About 16.5 MB of libraries on Linux, Quick3D and ShaderTools among them, for lines
  alone. `Shape` comes with Qt Quick (`libQt6QuickShapes`, 0.4 MB).

### 2.5 GH1: not run yet, and what a failure changes

GH1 (D69) is the owner's judgment of the chart on their Mac, now drawn with the `Shape`. It has not
been run. §2.3's numbers come from a host without a GPU, and nobody has seen the lines or their
multisampling on a real GPU. A failure changes only `LineLayer.qml` and the feeder (K6). The design
does not wait for the verdict.

**How.** `tools/bench/chart_bench/README.md` has the commands for each system and what to write
down. They answer:

1. The interval between frames, median and p95, in D69's tour: the verdict.
2. The GUI thread's stages, its waits among them, with warm and cold caches: K3 judges `drawing`
   (§4).
3. The GPU's time at a ratio of 2 with four samples a pixel and with one: the difference is the
   price of smooth edges.
4. Drawings per frame with a real mouse and a trackpad. One is right (§6.1).
5. The whole `ChartView` with the map behind it: the application itself, with Qt's log
   (`QSG_RHI_PROFILE=1`, `qt.scenegraph.time.renderloop`). The log rounds to whole ms, except the
   GPU's time.
6. By eye: smooth edges, the dashes while panning, the zoom at which they turn into a solid line
   (§5.2), and a predicted line that leaves the plot.

**The bench is a program of its own,** not a hidden test case, because the owner has to run it on a
Mac with a real display and GPU. It reports frame intervals, the GPU's time, the machine and a
verdict, in a form to send back.

If GH1 fails, C-R keeps the layer's interface and replaces the inside of `LineLayer.qml` and the
feeder. In their place comes a `QQuickItem` with its own geometry node (lines wider than 1 px are
triangulated). It must then draw the predicted series' dash as segments, or drop it.

Unchanged by a swap: `core`, `view`, `app`, the overlays (value labels included, K12), the
painter and every test below `ui`.

---

## 3. Layering

### 3.1 What lives where

```text
core <- io <- fetch <- providers <- view <- app <- ui        cli: core, io, fetch, providers
```

| Layer | The chart's part |
|---|---|
| `core` | `axis_quantity(QuantityId)` beside `datum_applicable`; `comparable_across_stations(VerticalDatum)` |
| `io` | `assemble`, `in_system` (both overloads), `InstantSeries`, `StationColumns`, `AssembleError` (+ `DuplicateQuantity`, `QuantityConflict`, `DatumConflict`), `UnitConflict`, `UnitRefused`; `write_csv` of several tables (§6.4) |
| `view` | `MinMaxIndex`, `Columns`, `ColumnGrid`, `PlotSeries`, `decimate` (§5.1–5.3); `Viewport`, `Cursor` (§5.4); `ZoneOffsets`, `time_ticks`, `PlotRange`, `autoscale`, `value_ticks` (§5.5–5.6); `AxisDatum`, `axis_key`, `axis_groups`, `member_panes`, `shown_groups`, `chart_facts`, `nearest_time` (§5.6–5.7); `CompareSlot`, `MemberChoice`, `Measure`, `SitsOut`, `member_series` (§6.3); `ExportRequest`, `ExportSnapshot`, `plan_export`, `ExportPlan`, `prepare_export`, `file_stem` (§6.4) |
| `app` | `Chart`, `ChartSurface` and their list models and gadgets; `chart_picture`; `zone_offsets(QTimeZone, TimeRange)`; `Details::chart`; `StationFetch`, which `SelectionFetch` and `CompareData` drive; `CompareSet`, `ComparePanel`, `CompareData`, `CompareChartFeed`; `Export`; `NetcdfQueue::write`; label, readout and error wording with `QLocale` |
| `ui` | `ChartView`, `LineLayer` and `LineFeeder`, the overlays (`GridLines`, `TimeAxis`, `ValueLabels`, `Crosshair`, `ReadoutCard`), `ExpandedChart`, `OverviewBrush`, `ChartTable`; compare panel QML and map marks; `ExportDialog`; `ChartPainter` (PNG on a `QImage`, PDF on a `QPdfWriter`) |

Rules for review, beyond GD §3.1's:
- **No provider names or tokens** in chart, compare or export code (D105). A member's default
  choice comes from `view::start_choice` only; `StationFetch` inherits D105's known places and
  adds none.
- **No sentinels.** A gap is a run boundary, never a NaN in a point list (Qt's paths do not break at
  one). A readout without a value near the cursor is `nullopt`.
- **Strong types.** Times are `core::Time` and `core::TimeRange` down to `app`, which converts
  them to milliseconds as `double` (exact below 2^53) only for the points of the lines. Pixel
  counts are `view::Columns`, slots are `view::CompareSlot`, members are `app::MemberId`. A double
  becomes an integer in two places only: `view::checked_count` (unsigned, `nullopt` when
  out of range; pixel counts) and `view::detail::saturated_int64` (`src/view/saturated.hpp`;
  signed, stops at ±2^60; tick indices and milliseconds).

### 3.2 The line-renderer boundary (K6)

```text
app::ChartSurface ──drawingChanged()────▶ LineLayer.qml ─── LineFeeder (C++), two list models
     │  drawing(): the panes' ranges and series     ├─ lines ───▶ a Shape per series, in a layer
     │  overview_drawing(): the overview's          │             of 4 samples a pixel
     │  window()                                    └─ markers ─▶ a Rectangle per marker
     └─ frame gadgets and list models ──▶ overlays (QML, our text) ◀── the plot (ChartView, ChartPane)
```

**`LineLayer` interface** (`src/ui/qml/chart/LineLayer.qml`), which C-R must keep. The layer is the
plot: `ChartPane` gives it the place right of the gutter. Its top left corner must stand on a whole
device pixel. Qt puts the lines on whole pixels, so from any other corner they would lie up to half
a pixel off their ticks and gridlines.

| Member | Kind | Meaning |
|---|---|---|
| `surface: ChartSurface` | required input | the frame to draw |
| `pane: int` | input | the pane's row in `panes`, read anew on `drawingChanged`. A row that does not exist, such as the -1 of a delegate on its way out, has no lines |
| `overview: bool` | input, `false` | draw the surface's overview, read anew on `overviewChanged`, not a pane |
| `drawnLines: int` | output | lines drawn now (tests, the bench) |

Colors, widths, the dash and the marker's size are `Tokens`', which the layer reads itself; a change
applies at once, without a new frame.

- **Library.** The feeder is in `src/ui/chart/` (`mov_ui_chart`), registered in
  `src/ui/qml_types/line_types.hpp`. Only `LineLayer.qml` uses it.
- **Feeder.** On `drawingChanged` it reads the pane's series, its range and the window from the
  surface's `Drawing`. The overview's feeder reads on `overviewChanged`, which a pan or a zoom does
  not send. It fills two models: a row per series with its polylines, and a row per marker. Rows
  change in place and only where they differ, so a pan makes no items, and a frame that changed only
  the ticks costs a comparison.
- **Lines.** One `Shape` per series with one `ShapePath` and one `PathMultiline`, whose polylines
  are the series' unbroken lines: a gap is between two of them. The observed series comes last, so
  it is drawn over the others.
- **Places.** The feeder gives each sample as a fraction of the window and of the pane's range, in
  doubles, by the function that places the value ticks and the crosshair's dots
  (`view::fraction_between`); `ShapePath.scale` makes pixels of them. So a new plot size needs no
  new frame, and no epoch milliseconds reach a float vertex.
- **Renderer.** `Shape.GeometryRenderer`, for its speed (§2.4). Its joins must be bevels: with round
  ones a dense line is drawn up to three times too thick, with spikes. Caps are flat: a square or
  round cap would reach 1 px into a gap from each side, and so cover a gap of one column.
- **Smooth edges.** The geometry renderer draws hard edges, so the shapes lie in an item with a
  `layer` of 4 samples a pixel. The window itself is not multisampled, since the map shares it.
  A pane without lines has no layer.
  - *Sharpness.* The layer is a texture, and Qt rounds its size and its place to whole logical
    pixels. A plot of, say, 400.67 px at a ratio of 1.5 would then have its lines stretched. So the
    texture is a little larger than the plot (`DevicePixels.whole`) and the plot's edge cuts it. GUI
    tests check this at ratios of 1, 1.25, 1.5 and 2.
  - *Refusal.* A platform that does not have 4 samples gives the nearest count it has. With a driver
    that has no multisampling (Mesa's softpipe) Qt logs "Attempted to set unsupported sample count
    4, using 1 instead". The lines are all there, with steps instead of smooth edges.
  - *Memory.* About 36 bytes for each device pixel of a plot (color and depth at four samples, and
    the texture): 9 MB for Details' first pane at ratio 2 (882 × 280 px), 30 MB for a pane of
    2,560 × 320 px. Computed, not measured.
- **Clipping.** A sample just outside the window can be thousands of plot widths away (§5.3). Where
  a segment enters or leaves the window, the feeder cuts it 1/16 of the plot outside
  (`visible_part`, `line_geometry.hpp`), so no vertex is far from the plot.
- **Dashes** start at the line's first point. During a pan that point is the cut or a sample near
  it, so the dashes shift along the line. Each `Shape` has a height of 0, because the lines lie
  above the item's bounds and Qt draws only the dashes inside them, unless the bounds are empty.
  With another height the predicted line vanished at 24 of 60 places of a zoomed tide.
- **Series** are named by their index in the chart's content, everywhere: `lines(series)`, the
  legend's rows, `setVisible`. A `SeriesLines` holds its series' index and color too, so the
  overview draws its own series whatever the layout of the panes.
- **Markers** are a `Repeater` of small round rectangles, at most 256 per series (§5.2) and only
  those inside the window.
- **Overlays** never read the lines: they place themselves from the frame's pixel positions,
  which `app` computes from the plot's size and the device pixel ratio. These positions are
  relative to the plot's top left.

### 3.3 CMake, gates, packaging

- The chart needs no Qt module beyond Qt Quick's. `QtQuick.Shapes` is in `qtdeclarative`; its
  library's CMake target (`Qt6::QuickShapes`) is marked internal by Qt, and QML needs none.
- `tools/bench/chart_bench` links the application's own layers and nothing else but Qt's semi-public
  `rhi/qrhi.h`, for the GPU's name and times. Every preset with Qt, except the packages', builds it
  (`MOV_BUILD_CHART_BENCH`) and runs its smoke test.
- New sources fall under the existing gates:
  - `qt_free_sources`, `qml_plain_text` (overlays use `TextLabel` and `NumberLabel`),
    `no_blocking_calls`, `all_qmllint`, clang-tidy;
  - coverage: 90 % on `src/core` and `src/view`, 80 % on `src/app`.
- **Packaging.** Qt's deployment finds `QtQuick.Shapes` by the QML import; its 0.7 MB
  are 0.2 of the AppImage's 79 MB. `--self-test=render` draws one line with the real `LineLayer`,
  so the smoke test fails on a missing module. The module is Qt Declarative's:
  `tools/fetch_qt_licenses.py` needs no new one.

### 3.4 How to add to it

Four things that later phases add, and the places that each touches. (A new network has a page of
its own, `docs/adding-a-network.md`.) In the second column a switch without a default, or a
`static_assert`, stops the build until the place is done. Nothing reports a forgotten place of the
last column.

| To add | Stops the build until it is done | To remember |
|---|---|---|
| **A measure** of the comparison (`view::Measure`) | `measure_facts` (`mov/view/compare.hpp`): whether it is a difference. `measures`, the list that the bar offers, is made from it. `member_series` (`src/view/compare.cpp`): which of a member's series it is, or why there is none. `measure_name` and `measure_in_full` (`src/app/compare_words.cpp`). `role_in_name` (`src/view/export.cpp`), if its series have a role of their own: a file is named by what it holds | `is_stand_in`. `heading`, which calls every series of the quantity `difference` one of water levels, as `core::residual`'s are. For a measure that comes and goes, as a model's would: `ComparePanel::measureNamesChanged` |
| **An export format** | Data: the switches over `DataFormat` in `src/view/export.cpp` (its schema, its tables, its extension) and `export_words.cpp`. An image: the words alone | `Export::Format` and `request_of` (`src/app/export.cpp`), and the dialog's list `formats` (`ExportDialog.qml`), which is by hand. Where `src/view/export.cpp` compares a format with `csv` or `imeds`, it asks for a property that the new format has or has not: values only, a position, one name for a station, stand-ins allowed. For an image, "png, else pdf" there and in `src/ui/chart/chart_image.cpp`. A read-back test, and one of cancelling it at every poll |
| **A chart mark**, as the line at now | Nothing | It is drawn twice. On screen: a value in `mov/app/chart_values.hpp` that `ChartSurface` publishes, and an item in `src/ui/qml/chart/` (`NowMark`, `NowLine.qml`). In an image: a shape or a text that `chart_picture.cpp` lays out, with a `PictureInk` of its own if its color is, and `ChartPainter` with `PictureStyle`. The description, if a screen reader should hear of it (`view::chart_facts`). A pixel test of each path |
| **A kind of file** (`io::FileType`) | Its row in `view::file_kind_table` (`mov/view/add_data.hpp`); `reader_of` in `src/app/add_data.cpp`, for a kind whose route reads it; the CLI's `load_type` (`src/cli/convert_command.cpp`); `io::to_token` | `io::detect_file`, which must recognize it, and the reader itself. The route says only where the reader runs: `read_netcdf` for all that calls netCDF-C, `read_text` for the others. `tests/io/test_file_type.cpp`; a fuzz target for a parser |

---

## 4. Threads

| Thread | Runs for the chart, the comparison and the export |
|---|---|
| GUI thread | `Chart`, `ChartSurface`: at most one recompute per frame (decimation of the visible window, ticks, conversion to `QPointF`); cursor-only updates; `LineFeeder`; PDF painting on `QPdfWriter` up to `end()`; every view-model |
| global pool | display derivation, `PlotSeries` and `ZoneOffsets` with it; compare members' derivations; `chart_picture`; PNG painting and encoding; data shaping and writing as one task; the Table view's merged times |
| netCDF queue (S4: one `SerialQueue` runs netCDF work, one task at a time) | station netCDF export: shaping on the pool, then `NetcdfQueue::write` |
| Network's thread | every member's fetch head (GD §3.4 rule 2) |
| C-P's thread (conditional) | decimation, if K3's trigger fires: a dedicated one-thread `QThreadPool` |

- **Decimation on the GUI thread (K3).** A recompute is O(columns × (16 + log n)) per shown
  series for every input, adversaries included (§5.3). The bench measures:
  - on the dev host: the bench's `drawing` (decimation, conversion, ticks, words, readout), which
    K3 judges, and `gui` (the whole GUI-thread frame: also the feeder, overlays, bindings, the
    lines' triangles and their copy), in Release;
  - at the expanded width × DPR 2, at two zooms, judged by the worse. Zoomed out (the whole series
    in view), the edge searches and the index's nodes spread over the whole series. At about 32
    samples a column the scans at the ends are longest, but the frame touches little memory. Zoomed
    out is the costly one: for the edges and queries it takes over 5 times as long (§2.3);
  - with a warm and a cold cache (cold: a buffer larger than the last-level cache streamed
    before each timed frame), and in a pan sweep (the window moved by a fraction of a column a
    frame);
  - at 6 series, with the adversaries (every second sample Dry, outages) and a crosshair sweep; a
    cadence change and uneven times are no slower (§2.3);
  - as the median and p95 of a run on an otherwise idle node.

  The judged run is the owner's, on GH1 hardware (Q27). **2 ms** is a quarter of a 120 Hz
  frame (8.3 ms); the rest is left for the shapes, the render and the shell.

  The trigger looks at `drawing` alone, because C-P takes nothing else off the GUI thread. The rest
  stays there: publishing, the lines' triangles and their copy. On the dev host that is the larger
  part (§2.3). D69 judges the whole frame.

  If only a pan is over, the first remedy is cheaper than C-P: the grid is absolute (K14), so a
  pan at a fixed zoom can keep the summaries of every column it does not push out.
- **C-P, pool decimation, only if the trigger fires.** It runs one frame task at a time, with
  one pending request in a latest-only mailbox. Its inputs are values: the shown series'
  `shared_ptr<const PlotSeries>`, the viewport and the geometry. It runs on a dedicated
  one-thread pool, so the global pool is not flooded by doomed tasks (60 a second while
  panning). The surface draws the last frame that landed, and the crosshair and ticks follow
  that frame's window, not the pointer's. That gives up what the GUI thread has: one frame, one
  window, no lag.
- **No chain is cancelled through a pool stage** (S3: a kept future ends in a GUI stage and
  `cancelChain` never crosses a pool stage). Pool results are dropped by generation:
  - `Details` by its display generation (§6.2);
  - `CompareData` keys results by `MemberId` and the member's display key (§6.3);
  - the Table view by the last merge asked for (§7.2).
- **A user cancel never cancels a running export's future** (K16): a cancelled future has no
  value, so nobody could say what became of the file. Export's stop flag is read by the writers
  between chunks and right before the rename, after the fsync, so a cancel leaves the target as it
  was. The task then finishes with `Cancelled`, and the lock is released. A station netCDF write
  that still waits on the queue has touched nothing: `TaskStop::drop_if_queued` takes it out, so
  the cancel does not wait for the reads before it. A dropped task has a cancelled future, and so
  has one that `cancel_all` stops. The continuation of a cancelled future does not run, so Export
  hears the queue's task through a `QFutureWatcher`.
- **What a cancel can wait for.** Any export: the fsync, on a slow disk. A station netCDF: one
  variable, since the writer polls only between variables while it builds the file. A PNG: the
  layout (3 ms), the encoding (a part of the 0.2 s in §6.4's table), and one dashed line, which is
  one stroke (131 ms for 29 days of a tide); between strokes its paint asks every few of them. A
  PDF: the layout, and the whole paint, since that holds the GUI thread.
- **A station netCDF write holds the queue to its end,** the fsync included: 0.8 to 6.9 s for six
  series with a year of minutes each (release, dev host; up to 6.2 s of it in the fsync). Add data
  waits as long. Only building the file needs the queue, so the bytes could be written on the pool
  if that wait is ever felt.
- **Teardown.** The application quits over a running export only when the user said so (D129,
  §6.4) or at a log out. Export's destructor raises its stop flag, whether or not it was
  cancelled before. Tasks capture values and the flag's `shared_ptr`, never `this`. In GD §3.4's
  teardown list this is step 0. A write blocked on a
  hung network mount is accepted, as the queue's read is (step 3).
- **No wait anywhere.** The file chooser is the asynchronous `FileDialog` (D107), a progress
  toast's Cancel raises the flag, and no test sleeps.
- **Values cross by move.** Shared immutable data crosses as `shared_ptr<const T>`:
  `Displayed` with its plot series, compare members' displays, an export's snapshot and tables, a
  `ChartPicture`.

---

## 5. The chart pipeline (core and view)

### 5.1 `view::PlotSeries` and the drawing index (K1)

`mov/view/plot_series.hpp` and `min_max_index.hpp`. `PlotSeries::make(const
core::TimeSeries&)` runs on the pool. It gives `times()` and `values()` (value samples only),
`runs()`, `index()`, `step()` (the median step) and `nearest(at, tolerance)`. A year of 1-minute
data takes 6 to 8 ms when regular and 12 to 15 ms with jitter and outages (runs of the hidden
benchmarks on a shared node).

- **Packing.** Nothing is drawn at a Missing or Dry sample, so only value samples are kept, as
  two arrays.
- **Memory.** 16 bytes a sample, about 3 more for the index, and about 40 bytes a run at worst
  (8 for its end, up to 32 for its place in the gap tree). A year of 1-minute data is about
  10 MB. If every other sample is Dry, there are 263,000 runs: about 5 MB of samples and up to
  10 MB of runs.
- **`MinMaxIndex`.** Level 0 holds one node per block of 16 values,
  `{double min, max; uint32 imin, imax}` (24 bytes). Each level above joins neighboring nodes
  in pairs. The join takes the smaller value, the earlier index on a tie, and the same for the
  maximum: lexicographic on (value, index), so it is associative and commutative and needs no
  left and right accumulators.
  - `query(lo, hi)` scans the partial blocks at both ends with `ranges::min_element` and
    `ranges::max_element` (both return the first extreme), then joins at most two nodes per
    level.
  - Below 32 values it scans linearly.
  - `minmax_element` is never used: it returns the last maximum, against `Bucket`'s
    first-on-tie rule (`mov/core/series_ops.hpp`).
- **`Runs`** is a type with private invariants: maximal index ranges `[lo, hi)` in the packed
  arrays, sorted, disjoint and non-empty, held as their ends. It also holds the gaps between
  consecutive runs, `gap[j] = times[lo(j+1)] − times[hi(j) − 1]`, with a max tree over them,
  so "the next gap of at least d after run j" is O(log r) (§5.3).
- **Gap rule (K2).** `PlotSeries::make` looks at each pair of successive values. A Dry sample
  between them always breaks the line. With only Missing samples between them, the line breaks
  when the step from value to value is longer than the station's *interval* there, by more than
  a quarter. With no sample between them, it breaks when the step exceeds 3 × the *local step*
  of all the samples. So one rule judges each pair. Wherever a Missing row lies between, it is the
  station's interval, whether or not rows are absent beside it. Where rows are only absent, it is 3
  × the local step.

  **The interval** at a gap is that of the sustained stretch the gap lies in: 12 successive steps or
  more, each within a quarter of the gap's own. A gap in no such stretch has the shortest of these:
  the intervals of the stretches right beside it, and the station's usual interval. The usual
  interval is the median step between the values of the whole series; it needs at least 10 steps.
  With no interval at all, every Missing sample breaks the line. Finding the intervals is O(n): one
  selection for the median, and at most 12 steps looked at on each side of a gap. Decided: Q2, plan
  decision 127.

  **The local step** is the larger of two medians: of the 8 steps before and of the 8 after. Near
  the ends there are fewer. When one side has none, the other counts alone; when neither has one,
  the line does not break by step. The median of an even count is its lower middle, so one outage
  among the neighbors cannot raise the limit and hide the next one. Taking the larger keeps a 60 →
  15 minute cadence change, as USGS sites make inside one request, from breaking the line at the
  change. This rule does not use the usual interval: at 08158000 in January 2014 (15 to 5 minutes,
  with uneven clocks) that would add 18 breaks where nothing was lost.

  Each series has its own steps; nothing uses another series' step.

  - *Why the step between values.* NDBC buoys report waves every 30 minutes in 10-minute rows,
    with Missing in the other two. 41002 in January 2026 has 1,487 wave heights in 4,464 rows,
    30 minutes apart but for one lost report. Breaking at every Missing sample would draw the
    heights as dots, never a line; by this rule they are one line with one gap. One Missing reading
    in a 6-minute water level still breaks the line.
  - *Why the median, not the mean.* In a day of 6-minute readings with a 12-hour outage the
    mean step is 12 minutes, and a lone lost reading would pass.
  - *Why 10 steps.* An hourly product over 24 hours has 24 values, so 23 steps, and must draw a
    line. In 10 steps the median holds with up to five of them spanning a loss.
  - *Why 12 steps.* In the recorded NDBC and CO-OPS series (41002; 8729840, 8761724, 8771450)
    no step lengthened by a loss had a like one beside it. At the USGS sites, an interval that
    replaced another held for at least 112 steps (14211720 in 2007). Twelve lies between the two,
    and is half a day of an hourly product.
  - *Why a quarter.* A lost reading makes the step at least twice the interval, so any limit
    well under 2 finds it. The recorded NDBC steps are exact multiples of the row, so a quarter
    only has to cover uneven clocks. It is also less than one row for an interval of up to four
    rows, so a value one row late still breaks the line there.
  - *Why the stretch beside a gap counts.* Where the usual interval is the slower of two, a loss
    in the faster stretch makes a step no longer than the usual one. Single readings were taken
    out of recorded USGS discharge (00060) one at a time, each left as a Missing row; the table
    counts those drawn through, by this rule and by two simpler ones.

    | Station and period | Intervals, minutes | Median of the 8 steps on either side | Usual interval and own stretch only | As built |
    |---|---|---|---|---|
    | 07374000, 2008-01-06 to 02-20 | 60, 30, 60, 30, 15 | 16 of 2,017 | 596 | 4 |
    | 14211720, 2011-07-18 to 09-02 | 30, 15 | 4 of 1,962 | 955 | 1 |
    | 14211720, 2007-10-01 to 12-31 | 30, some 5 | 10 of 4,447 | 114 | 2 |

    The same test on 41002 and the CO-OPS series hides none, and every recorded gap breaks.
    (Computed with a script; the first case is also a test, on the recorded page in
    `tests/fixtures/view/plot_series/`.) These USGS rows leave a lost reading out rather than
    send it empty, so there the rule for absent rows judges it.
  - *What it still hides.* (1) Every second reading lost, 12 times in a row or more: 2.4 hours
    of a 6-minute gauge. (2) More than half of all the steps spanning a loss, which moves the
    usual interval. (3) One reading lost right at a change of interval, when its step is as long as
    the slower interval. (4) One reading lost with fewer than 12 steps of the faster interval on
    both sides, where the slower interval is the usual one. The readout follows the line (K21): at
    the lost rows of such an outage it shows the nearest value with its time, not "Missing". The
    Table view shows the lost rows in every case.
  - *What it breaks without a loss.* A slower stretch draws as dots when it has fewer than 12 steps,
    or when losses cut it into pieces shorter than that. So does a series of 10 values or fewer with
    Missing rows between. One odd step at a change of interval breaks the line too.
- **Where it lives.** `view::ShownSeries` holds the `TimeSeries` and its
  `PlotSeries`, both private. `ShownSeries::make` builds the `PlotSeries` from the series it is
  given, so the two cannot disagree. `display_series` makes it on the pool. Its inputs have a
  `view::InputRole`. That enum has no residual, since only `display_series` makes one.
- **A zone change shares the series.** The zone only words the tiles, so a `Displayed` holds a
  `shared_ptr<const view::DisplayedSeries>` (`shared()`), and displays that differ in the zone
  alone share it whole. `app::derive_series(Derivation)` makes it, and `app::worded(series,
  context)` adds the text and the chart's content; only `worded` makes a `Displayed`. A
  `Derivation` is all that the series depend on: the source, compared by identity, and
  `DerivationInputs` (units, NDBC column).
- **The same series are never derived twice.** `app::series_plan(wanted, held, under_way)` is
  the one place that decides, and gives a `SeriesFrom`: `ShareSeries` when the series shown (or
  just landed) are of the wanted derivation, else the `Derivation` to make. It gives nothing when
  the display under way will have the wanted series. Then nothing starts, and when that display
  lands it is worded in the zone of that moment. `Details` keeps the derivation under way beside its
  display generation, and `set_state` clears both. `CompareData` uses the same function per member.
- **A unit change rebuilds the `PlotSeries`.** `Runs` and `step()` depend only on the times and
  on which samples are values. A unit change can change the second: `core::convert` turns a
  result that overflows into Missing, so 1e308 m is a value in meters and none in feet, and
  runs kept from the meters would cover a sample too many. Keeping the runs would need a check that
  no value was lost, and it would not pay either. Measured over a year of minutes (Release, the
  hidden benchmark in `tests/view/bench_view.cpp`), keeping them takes 1.7 ms a series against 6.3
  ms for a full `PlotSeries::make` when regular, and 1.7 against 12.3 ms with jitter and outages.
  For a pair with its residual that would save about 14 of 144 ms, or 32 of 163 ms, on the pool,
  once per unit change.
- **A replaced display is freed on the pool.** Dropping a pair with its residual takes 0.01 ms
  as a rule and up to 4.5 ms when the allocator returns the memory to the system (Release,
  Linux, `tests/app/bench_displayed.cpp`), so `Details` hands a replaced or superseded display
  to the pool once nothing on the GUI thread shares it.
- **Memory (computed).** A year of minutes, a CO-OPS pair with its residual:

  | What | MB |
  |---|---|
  | One `TimeSeries` / one `PlotSeries` | 12.6 / 10 |
  | The raw pair | 25 |
  | One `DisplayedSeries` (three of each) | 68 |
  | At rest: raw and displayed | 93 |
  | While a unit change is derived | 161, plus scratch |
  | While a new station of the same size replaces it | 186 |
  | Each further derivation alive at once (a superseded one runs to its end) | +68 |
  | A zone change | +0 |

- **Two steps, one shown.** `DisplayedSeries::interval` and `PlotSeries::step()` are both
  the median of all the times. They differ in one case: with fewer than two value samples
  `step()` is `nullopt`, because there is no line to step along, while `interval` still gives
  the cadence. The footer shows `interval`: "6-min" is true of a series with one value among
  Missing ones. `step()` is never shown. The readout's tolerance and the smallest window use it,
  and fall back to half a column and to 10 minutes.

### 5.2 Polylines: joins, cap, markers (K2)

`mov/view/decimate.hpp`. For the grid's column duration `q` (§5.3), a frame forms
each series' polylines before summarizing. "In view" below means in the grid's columns, which
may reach up to a column past the window at each end.

1. The runs in view, found by binary search over the runs' ends.
2. **Join.** Starting at a run, the polyline extends to the run before the next gap of at
   least `q` (the gap tree's query). Every gap shorter than a column is joined, and every gap
   of a column or more is drawn. A joined gap draws as a vertical stroke at its column: this
   is an approximation, not a pixel-identical one.
3. **Cap.** If more than 256 polylines remain (a gappy series at a wide zoom), only the gaps
   strictly wider than the 256th widest are drawn (`nth_element` over their widths). Equal gaps
   are then all drawn or all joined: a pan cannot make one of them come and go by its place on
   the screen (the limit itself still moves as wider gaps enter or leave the view). Fewer than
   256 polylines may remain. When every gap has one width (every second sample Dry), they are
   all joined. Decided (Q2).

   The cap can draw through a gap wider than a column. The 256th widest gap is at most
   (n + 1) / 256 columns, as 256 gaps at least that wide fit in the grid: 10 columns of 2,560,
   3 of 800.
4. **The window's ends.** The line goes on to the sample just outside the view when that sample
   is on the same polyline: in the same run, or across a gap that would be joined inside the
   view, at `q` or at the cap's width. The cap does not count a gap across an end. With no
   sample in view, the two neighbors make a line if one polyline crosses the view; otherwise
   nothing is drawn.
5. **Markers.** A polyline shorter than `q` also gets a marker at its first sample
   (`Tokens.chartPointSize`), and one of a single sample is a marker alone. The line of a short
   polyline is less than a pixel wide: without a marker, two flat readings between two outages could
   not be seen. Line caps would show them, but would also cover gaps. The line stays beside the
   marker, for its height. A polyline that goes on past the view gets none. The rule goes by `q`,
   not by the columns' edges, so a pan makes no marker come or go. After the cap there are at most
   256 per series, each one item.

**What a gap looks like.** Between level lines a gap of a single column shows. In dense data the
strokes at the gap's ends are nearly upright, and half their width lies in the gap. There it shows
from about the line's width plus a column: 3 px.

Bound: a gap of at least `q` cannot lie inside one column, so each column's samples belong to
one polyline. That gives at most n + 1 polylines before the cap and at most 256 after, so at most
256 lines and 256 markers. The one exception is a window of more than 2^63 ms over one or two
columns, where `q` saturates: a column can then hold a drawn gap, and there are at most 3
polylines.

**Patterns** (`mov/view/line_style.hpp`). The predicted series has short dashes, 4 line widths and a
gap of 3, and nothing else has them. The lines of a project layer have the style that the user chose
in the layer's menu (decision 156): solid, long dashes (10 and 3) or dots (1 and 2). The style is
one of the layer's settings, beside its color, and no part of a series' identity: Details and
Compare draw a new one at once, in the same window and with the same series shown.

**Dashes** (`mov/view/dash.hpp`). The predicted series is dashed while its dashes can be seen, and a
solid line when its ups and downs are too close: a year of tides in 1,280 px is a band, where dashes
tell nothing and cost the most of all (§2.3). `dashes_show` decides, per series and drawing. A
series' *swing time* is the time in which its line travels its whole range once; on the time axis it
must be five line widths wide or wider, 7.5 px for the prediction. That limit was chosen by eye, from tides of one and of three
constituents drawn at 3 to 10.5 px a swing. The smaller strokes of a mixed tide are closer together
than a swing time. Below the limit they are less than a dash's gap apart (4.5 px), and the eye joins
the dashes across them, into rows.

- `swing_time(PlotSeries)`, once a series: the time its line covers over its total variation in
  units of its range. It is 6.2 hours for a tide of one constituent, about 10 for one with springs
  and neaps. A tide of 10 hours turns solid beyond some 70 days in 1,280 px and some 24 in the card.
  Gaps do not count, except in a series whose every value stands alone: zoomed out, that is drawn as
  one line.
- **No flicker.** The rule asks for the time axis' scale (px a swing), and for nothing that the
  window shows. So the value axis never changes the answer, zooming changes it once, and a pan does
  not change it, with one exception. When a pan brings in a wider value label, the gutter grows and
  the plot is narrower; that can change the answer once per zoom. A pinch held at the very limit
  could change it back and forth: the rule has no hysteresis, since a drawing depends on its inputs
  alone.
- The overview has its own width, so it can be solid above a dashed pane. For an exported image the
  rule takes its width in logical pixels, at any resolution. `SeriesLines::pattern` has the answer.
  The swatches in a picture follow it (§6.4); those on the screen do not.
- In high contrast the lines and their dashes are larger, and the limit with them: 12.5 px for a
  prediction. A drawing is told how wide the lines are (`view::LineWidths`).
- **The other patterns have the same rule** (`drawn_pattern`), its limit in proportion to their
  period and to the line's width. Long dashes are 13 line widths from one to the next where the short
  ones have 7. A run's water level has the role "observed", as a gauge's has, and is drawn 2 px wide
  where a prediction has 1.5: its long dashes repeat every 26 px and need 18.6 px a swing, its dots
  10 px. So a tide of one constituent has them for these windows:

  | Line | In the card (441 px) | In 1,280 px |
  |---|---|---|
  | a prediction, short dashes | 15 days | 44 days |
  | a run's water level, long dashes | 6 days | 17 days |
  | a run's water level, dots | 11 days | 33 days |
  | another series of a run (1.5 px), long dashes | 8 days | 23 days |
  | another series of a run, dots | 15 days | 44 days |

  Dots have the limit that short dashes of their width would have, although they stand closer: a band
  shows them no better, and they would cost by its length. A comparison's highlighted line, which is
  wider, keeps the pattern that it had.
- A layer whose series are all predictions has no style to choose: they keep the short dash, and the
  menu's Line style is disabled and says so.
- Without its dashes a prediction is told from the observed line by its color, its width and its
  name in the readout. Without color, as in a grayscale print, its legend has blocks (§6.4).

### 5.3 Column grid and M4 decimation

- **Columns.** `view::Columns` is a strong count, 1 to 65,536.
  `view::checked_count(double) -> std::optional<std::size_t>` turns a floating
  width into a count, rejecting NaN, infinities and out-of-range values. `ChartSurface` makes
  `Columns` from `ceil(width × dpr)` through it, clamped.
- **`view::ColumnGrid::make(TimeRange window, Columns n) -> ColumnGrid`** is total (K14):
  - `q = max(1 ms, ceil(span / n))`;
  - edges at the absolute multiples of `q`, from `window.begin − floor_mod(window.begin, q)`
    (floor division, so times before 1970 work) to the first edge at or after `window.end`;
  - at most n + 1 columns, with edges saturated at `Time`'s limits;
  - a column's samples are the packed index range between two edges. `sample_edges` finds
    them all in one scan: one `lower_bound` for the first edge, then for each next one an
    exponential search from a guess (the previous answer plus the previous column's count),
    O(log d) for a guess d samples off. An empty column emits nothing;
  - `constexpr`, tested with `STATIC_REQUIRE` (integer arithmetic only).
- **`view::decimate(const PlotSeries&, const ColumnGrid&) -> Decimated`** is a reduction by key over
  the packed samples. The key is (polyline of §5.2, column). Each group gives `first` (its first
  sample), `min` and `max` (from the index) and `last`, with the distinct indices emitted in index
  order. The groups come from one merge of two sorted sequences, the columns' sample edges and the
  drawn gaps. A polyline cut by the view's edge also gets the sample just outside, so the line
  reaches the edge. In a sparse series that sample can be many plot widths away; the renderer clips
  the line (§3.2).

  ```cpp
  struct PlotPoint { core::Time t; double v; };
  struct Decimated {
    std::vector<PlotPoint> points;
    std::vector<std::size_t> ends;              // polyline k ends at ends[k]
    std::vector<PlotPoint> markers;             // of polylines shorter than a column
    std::span<const PlotPoint> line(std::size_t k) const&;
  };                                            // at most 256 ends and 256 markers
  [[nodiscard]] std::optional<core::ValueRange> visible_range(const PlotSeries&, core::TimeRange);
  ```

  `visible_range` is one index query over the window (neighbors excluded). It feeds
  autoscale, which is a function of the window, not of the columns (§5.6).
- **Bounds**, for every input: at most 4 × (n + 1) + 2 points per series (reached: four
  distinct samples in every column and a neighbor at each end), at most 256 lines and at most
  256 markers. The cost is O((n + 1) × (16 + log N) + p × log r) for N samples,
  r runs and p polylines before the cap, plus the sample edges.
- **Allocations** per series and frame: at most six vectors, each made once at a size the grid
  bounds. They are the sample edges, the drawn gaps (none when the view is one run), their
  widths (only when the cap acts), and the three of `Decimated`.
- **The tests' reference.** Over `ColumnGrid`'s own edges, for each column ∩ polyline,
  `core::index_window` and `core::summarize` on the original `TimeSeries` give a `Bucket`. Its
  `first`, `min`, `max` and `last` (first occurrence on ties) must equal ours. The bench draws with
  the shipped kernel, so it checks nothing.

### 5.4 Viewport and cursor

`view::Viewport` is a value: the data span (K8), the shown window, and the minimum span. The minimum
span is 10 × the smallest step among the series, hidden ones included, but at least 10 minutes. It
is never more than the span (`min(minimum, span)`), so a chart of one sample works too. Every
operation keeps the window inside the span:
- `zoomed(Time anchor, double factor)`: the anchor keeps its place on screen. The factor is
  clamped to [1e-6, 1e6], and one that is not finite or not positive changes nothing. The new
  width is computed in `double` and clamped to [minimum, span] before it becomes a duration.
  Zooming out to 0.9999 of the span shows all of it, so a wheel turned back takes the pill away.
- `panned(Time::duration by)` and `panned_by_fraction(double)`: keep the width and stop at the
  ends.
- `time_at(fraction)` and `fraction_of(Time)` convert between the window and the screen.
- `reset()` gives the whole span, which is the fetched range (K8, D119); `at_full_span()` asks
  whether the window is the span.
- `clamped_into(TimeRange span, optional<Time::duration> smallest_step)`: the viewport over new
  content. It takes the step because the minimum width depends on it. A window at full span follows
  the new span; a narrower one stays, clamped into the new span. `Restore` uses it (§6.1).

Zoom and pan never fetch (D119). To see more, the user changes Range.

The wheel factor is `1.0015^(−angleDelta.y)`; a pinch gives its scale; a drag
pans by its x translation as a share of the pane width. The tests use factors of 1e±300, NaN
and 0, and a zero-width span. They are runtime tests: `floor`, `ceil` and `llround` are not
`constexpr` in MSVC's STL or libc++ (P0533).

`view::Cursor = std::variant<NoCursor, PointerAt{double fraction}, KeyedAt{Time at}>`. The
pointer's cursor is a place on the plot, a fraction of the window's width, so a pan or new content
under a resting pointer leaves the crosshair under it. The keyboard's is the time of a sample of
the primary series (§5.7): a time stays meaningful when the content changes, whereas a bare sample
index could point past the new series' end. `view::CursorPath` moves the keyboard's cursor. That
cursor is always inside the window: once a pan, a zoom or new content leaves it outside,
`ChartSurface` drops it, and the next arrow key starts at the window's middle.

### 5.5 Zones and time ticks (K4)

- **`view::ZoneOffsets`.** One zone's clock settings over a span of time.
  - Construction: `make(TimeRange covered, ClockSetting initial, vector<Transition>)
    -> expected<ZoneOffsets, ZoneError>` with `ClockSetting{seconds offset; std::string
    abbreviation}` and `Transition{Time at; ClockSetting clock}`, so the first period has an
    abbreviation too. `ZoneError` is `unsorted`, `outside_span`, `offset_out_of_range` (beyond
    ±26 h) or `too_many` (over 10,000). A transition at the span's start replaces `initial`,
    one at its end is dropped (Qt's `transitions(from, to)` returns both), and one that changes
    nothing is dropped, so equal tables compare equal. The fuzzer builds tables from bytes.
  - Offsets are in seconds: Africa/Monrovia was −0:44:30 until 1972, and Chicago's LMT is
    −5:50:36.
  - `local(Time)` adds the offset. `instants(LocalTime) -> LocalInstants =
    variant<Unique{Time at}, Nonexistent{Time next_valid}, Ambiguous{Time earlier, later}>`.
    `first_instant(local_days) -> optional<Time>` is the day's start, `nullopt` for a day that
    was skipped whole. `clock_at(Time)` gives the offset and the abbreviation.
  - `names_tell_apart(LocalTime)` is the rule for wording a local time that occurs twice. The
    abbreviation tells the two apart when they have different ones and neither is empty ("01:00
    CDT"); else the offset does ("01:00 UTC+04:00"). Moscow in 2014 and Pyongyang in 2015 kept one
    abbreviation across a fall-back.
  - Tables are not merged. A chart has one display zone, so the compare feed builds one table for it
    over the hull of its members' spans (§6.3). That cannot fail.
  - `covers()` is the chart's span ± 1 day. Without that day, a chart that ends at 01:30 before
    a fall-back would label its last hour "01:00" without saying which one. Outside `covers()`
    the nearest setting holds, a guess, so the chart's content refuses a zone whose `covers()`
    does not contain its span (`ChartContent::make`).
- **`app::zone_offsets(QTimeZone, TimeRange)`** runs on the pool with the derivation. It takes
  the offset at the start from `offsetData` and the `transitions(from, to)` over the span ± 1
  day. When `hasTransitions()` is false, it builds one entry. Each period's abbreviation comes from
  Qt if it is one, three to six Latin letters (`app::clock_name`); else it is `UTC−05:00`. Windows
  and macOS give "GMT-3" or a zone's long name also where the tz database has an abbreviation. The
  table is built for the content's span (§6.1), and `covers()` is that span ± 1 day. The function is
  total: an invalid zone is UTC, and a span longer than 5,000 years, whose changes no table holds,
  has the setting at its start throughout. The content takes the table alone: the chart asks nothing
  else of the zone.
- **`view::time_ticks(TimeRange window, const TimeAxisSpace&, const ZoneOffsets&) -> TimeTicks`**,
  a class with `step()` and `ticks()`. Each tick is
  `TimeTick{Time at; double x; TickLabel label; std::optional<seconds> offset}`, with `x` in
  pixels from the window's start.
  - **Steps:** 1, 5, 15, 30 minutes; 1, 3, 6, 12 hours; 1, 2, 7, 14 days; 1, 3, 6 months; 1,
    2, 5 × 10^k years up to 10,000 (a USGS daily record runs 146 years). None is below a
    minute, as the `time` label is `HH:mm`: a window of seconds may have no tick.
  - **Room per kind of label:** `TimeAxisSpace{extent_px, TimeLabelSpacing{time_px, day_px,
    month_px}}`. A single spacing for all kinds would have to hold the widest label, and then the
    axis would not match the drawings. With room for "01:00 UTC−05:00" everywhere, three days would
    have one label a day where the drawings have one every 12 hours; with room for "Dec 2026", a
    week would have one every second day. A clock step needs the larger of `time_px` and `day_px`,
    as midnight carries the day; a day step needs `day_px`; a step of months or years `month_px`.
    Without room for a label of each kind there are no ticks.
  - **Choosing a step:** take the smallest step whose own labels fit, counting 28 days
    for a month, 90 for three, 181 for six and 365 for a year; if none is long enough, the
    longest. A skipped hour does not change the step: the spacing rule drops a label that comes too
    close to the skip, so the axis keeps its step while the window pans over a clock change. `ui`
    measures the widths on `ChartSurface.tickSamples` (§6.1) and adds a gap. At 441 px, with 41, 46
    and 64 px: three days every 12 hours, 20 hours every 3, seven days every day, thirty every week,
    two years every half year.
  - **Narrow axes:** with room for fewer than five labels, that step can be longer than the window,
    and a label would come and go with the pan. Then the next smaller step of the list is
    multiplied, by the least factor that gives its labels room: 4 days instead of 7. The multiple is
    not used if it is longer than the step it replaces (a day's label too wide for a month of days).
    So the step follows from the window's width alone. If it still has no tick in the window (room
    for one label or two, or a skipped day), the longest smaller step that has one is taken, spaced
    for its own labels; there, labels can move under a pan. `step()` is `nullopt` when there are no
    ticks.
  - **Anchoring** is absolute, never on the window's start:
    - minutes and hours on the local time of day (every step divides 24 h);
    - multi-day steps on the civil day number since 1970-01-01, mod k;
    - months on `year × 12 + month`, mod k; years on the year, mod k.
  - **The walk is in local civil time**, one stretch of constant offset after another
    (`std::chrono::year_month_day`; no tz database), so the ticks come out in the order of time:
    - a skipped time of day is in no stretch and gets no tick;
    - a repeated one is in two and gets two ticks, each with its `offset` set, so `app`
      labels them "01:00 CDT" and "01:00 CST", or by the offset (`names_tell_apart`);
    - a day, month or year tick is at the day's first instant, which is local midnight or the
      first existing time after it (America/Santiago). Where midnight happens twice
      (America/Havana), the second midnight is a `time` tick with its offset;
    - a day with no instant at all gets no tick (Pacific/Apia, 2011-12-30), and does not take
      the next day's.
  - **Labels.** `TickLabel` is `time`, `day`, `month` or `year`. The step decides it: a month
    step gives `month` on January too, and a day step `day` on the 1st. Within a step of
    minutes or hours the first instant of every day is a `day`, so every day change is named.
  - **Spacing.** During the walk, a tick closer than the step's spacing to the last one kept is
    dropped. If the new tick outranks the kept one (day > time), the kept one goes instead (Toronto
    1919: March 31 started at 00:30, so "Mar 31" stands and 23:00 goes).
  - **Distinct labels.** Two adjacent labels never read the same in a real zone. The fuzzer found
    the one table that breaks this: clocks set back into the day before, then forward again past
    midnight, so the day has had its tick already.
  - **Bounds.** At most `tick_intervals + 1` ticks for the step's spacing. The walk
    costs the ticks plus the transitions in the window (their square, if a table packs them
    around one midnight). Outside the years ±32767 of `std::chrono::year` there are no ticks.
  - `fuzz_time_ticks` builds a table, a window and a space (with its own room for each kind of
    label) from bytes. Against a scan of every period it checks `make`'s verdict and settings,
    `instants`, `names_tell_apart` and `first_instant`. Against a scan of the calendar it checks the
    step, the ticks and their x.
- **Wording.** `app` words each label with `QLocale` by kind (`HH:mm`, `MMM d`, `MMM yyyy`,
  `yyyy`), from `ZoneOffsets::local`. The zone's abbreviation for the window ("CDT";
  "CST/CDT" when the window crosses a transition, "UTC−03/−04" in a zone without names) comes from `clock_at` and `changes_inside`,
  so no `QTimeZone` call runs per frame.

### 5.6 Axis keys, panes, autoscale, value ticks

- **`core::axis_quantity(QuantityId) -> QuantityId`**: `water_level_prediction` gives
  `water_level` and `wind_gust` gives `wind_speed`; every other quantity is itself. Its
  table has a row per quantity (a test's exhaustive switch stops the build for a new one without
  a row), and a static_assert checks that a quantity and its axis have one canonical unit and one
  datum rule.
  The residual does not use it: its rule is narrower (observed minus predicted, in that order,
  and no wind speed minus gust), so `core::residual` is unchanged.
- **`view::axis_key(const SeriesMeta&, const StationRef& owner) -> AxisKey`**, a class with
  `quantity()`, `unit()`, `datum()` and a defaulted `==`. That `==` is D88's rule. Only `axis_key`
  makes a key, so a key never holds a prediction, nor STND or CD as a `CommonDatum`:

  ```cpp
  struct NoDatum {};                                  // the quantity has none (wind, residual)
  struct CommonDatum { core::VerticalDatum datum; };  // compares from station to station
  struct StationDatum { core::VerticalDatum datum; StationRef station; };  // STND, CD: one station's
  using AxisSource = std::variant<CatalogRef<P>..., LayerId>;  // a network's station, or a file
  struct UnsetDatum { AxisSource source; };           // applicable, but the series names none
  using AxisDatum = std::variant<NoDatum, CommonDatum, StationDatum, UnsetDatum>;
  using AxisUnit = std::variant<core::Unit, UnsetUnit /* {AxisSource source} */>;
  ```

  `core::comparable_across_stations(VerticalDatum)`, a column of core's table of datums, tells `CommonDatum`
  from `StationDatum`. So a gauge's observed and predicted series share a pane, and so do wind
  speed and gust. The residual (`difference`, no datum) gets its own pane, as does direction.
  Two USGS gage heights (STND) at two sites never share one. Decided: Q8.
  - **Generic quantities.** `datum_applicable` is true of a generic quantity unless
    `core::detail::datum_free_tokens` lists it. The list has USGS parameters whose official
    description measures something other than a height (turbidity, pH, dissolved oxygen). Those have
    `NoDatum`, and two sites share their axis. Any other generic quantity without a datum has
    `UnsetDatum`, and each site of a network gets its own pane. That is the safe side, and the reason
    to check a parameter's description before it is added to the list.
  - **An unset datum or unit** is told apart by its source. A file has one column for all its
    stations, so what it leaves out for one it leaves out for all, and their values share an axis.
    Two files that leave it out do not, nor do two stations of a network, each an answer of its own.
    What the user states of a layer's column holds for all its stations, so they still share.
  - **The unknown quantity.** The generic `value`, which v4 netCDF files and some IMEDS files give
    every series, is one quantity. Two stations of one file share its axis in any case, and those of
    two files when both name the unit and the datum and they are equal. So a wave height and a water
    level that both say meters above MSL overlay, too (Q34, §11.4). An IMEDS file whose header names
    a water level is read as one (CD §5.2).
  - **Against the export.** The key is at least as strict as `io::assemble`: what a table refuses
    (`QuantityConflict`, `DatumConflict`, `UnitConflict`) never shares an axis. The one exception is
    two generic series that differ in their labels alone (§6.4). A test checks this over every pair
    of the key table's series, with each conflict among them. A table is looser: its columns are
    labeled per station, so STND, an unset datum or an unset unit may repeat in it, and it converts
    units.
- **`view::axis_groups(span<const AxisKey>) -> vector<AxisGroup{AxisKey key; vector<size_t>
  series}>`** is a stable group-by in the order of first appearance: one pane per group, all
  on one time axis (D88: no dual y-axes). `view::member_panes(span<const MemberAxis>)` is
  `axis_groups` within each member, for Stacked (§6.3). The members come in the order they first
  appear. Each has a pane, or one per axis when its series need several, since a pane has one value
  axis. A member's panes are adjacent even when its series are not. `MemberAxis` is made only from
  `(meta, owner)`, so its member and its key cannot name two stations.
- **Hidden series.** The groups are made from the chart's whole content, hidden series included,
  so `AxisGroup::series` always holds content indices.
  `view::shown_groups(vector<AxisGroup>, const vector<bool>& visible) -> vector<AxisGroup>` then
  drops the groups with no shown series; one that stays keeps its hidden series. `make_drawing` uses
  `shown_groups` for the panes it draws. It never groups the shown series alone: their indices would
  be those of another list. The panel shows at most 3 panes, with a line naming the rest; the
  expanded chart shows all (Q8).
- **Pane titles.** A registry quantity names its pane. A generic one's token (`usgs_63680`) does
  not, so that pane is titled from its first series' label.
- **`view::PlotRange`** is finite, with `min < max` and `max − min > 64 × ulp(max(|min|,
  |max|))`. Only `autoscale`, `with_headroom` and `PlotRange::initial` make one. The width alone does not keep ticks apart: 64 ulps over up to 1,000 intervals is a step below an ulp. So `value_ticks` also takes a step of at least 4 ulps of `max(|min|, |max|)`. With both limits every tick is distinct.
  `fraction_of(value)` is exactly 0 at `min` and 1 at `max`; a difference that would pass the
  largest double is taken halved, so it is infinite only where the fraction itself is.
- **`view::autoscale(std::optional<core::ValueRange> visible) -> std::optional<PlotRange>`**
  is stateless. It is the join of the pane's shown series over the window
  (`visible_range`), padded 5 % on each side:
  - padding is clamped so the result stays finite (±1e308 data);
  - a flat or near-flat range (padded width at most 64 ulps) widens to ± one power of ten at
    the order of magnitude of its center (`std::midpoint`, which keeps a subnormal center),
    ±1 at 0, and at least 128 subnormal steps;
  - headroom (K23): `view::with_headroom(PlotRange, double fraction)` raises the maximum so that
    the top `fraction` of the pane is free: `max' = min + (max − min) / (1 − fraction)`. The
    fraction is the free pixels over the pane's height, clamped to [0, 0.5], and the result stays
    finite. `ChartSurface` applies it to the first pane, before the value ticks;
  - `nullopt` when nothing is visible. The surface keeps the last range
    (`value_or(previous)`), and its first frame with nothing visible uses [0, 1].
- **`view::value_ticks(PlotRange, TickSpace) -> ValueTicks`**, a class with `step()`,
  `first()`, `count()`, `notation()` and `values()`:
  - the step is the smallest of 1, 2, 2.5, 5 × 10^k of at least 4 ulps that is `min_spacing` long on
    screen, `s / (max − min) × extent ≥ min_spacing`, found by multiplying powers of ten (no
    `log10`). So adjacent ticks are at least `min_spacing` apart, less the rounding of each tick to
    a double. That rounding is two ulps of the range's magnitude, and reaches 8 % of a gap only for
    steps of a dozen ulps (a near-flat range at −1e308); - the rule asks for the distance between
    ticks, not for a count of intervals. A count would take an interval that the range's end cuts as
    a whole one, and so refuse steps whose ticks have room enough. For example, −0.25 m to 0.78 m on
    140 px, 24 px a label, has six labels at a step of 0.2, 24.7 px apart; by a count it would have
    two; - `tick_intervals`, which bounds the ticks, is the exact floor of extent / spacing,
    computed in integers. A rounded quotient can count intervals that do not fit: one at ordinary
    lengths, hundreds at subnormal ones;
  - where no step up to the range's magnitude is that long, or a pane has no room for a label, the
    step is the first one past the magnitude: at most one tick (three at ±1e308). When the rule's
    step has no multiple in the range but there is room for one label (`tick_intervals ≥ 1`), the
    step is the widest candidate with a multiple in it: [1.104, 1.896] on 22 px, 20 px a label,
    shows "1.5";
  - tick i is `m × step` for `m` in `views::iota(first, first + count)`, so there is no
    `+= step` loop to stall. `first` and `count` come from a saturating conversion local to
    `view` (`detail::saturated_int64`, ±2^60, shared with the viewport's millisecond
    conversion; §3.1). The indices stay below 2^51 (asserted), and `count` is clamped to
    `max(tick_intervals + 1, 3)` inside `value_ticks`;
  - **`notation`** is a `LabelNotation = variant<FixedNotation{int decimals},
    ScientificNotation{int exponent; int significant}>`, chosen so no two adjacent labels
    read the same. Fixed takes the step's decimals (`max(0, −exponent)`, plus one for 2.5);
    labels are scientific when that is over 10 (a step below 1e-10, such as a residual of 1e-13) or
    when |tick| reaches 1e15 (fixed labels at 1e308 are 309 digits of a computed step's rounding).
    Each scientific label has its own exponent, and `significant` digits: from the largest tick's
    exponent to the step's last digit. Where two adjacent labels would still match, they get one
    digit more, then 17 significant digits, which tell any two doubles apart;
  - `view::reference_label(double, LabelNotation)` is the reference wording: `std::format`,
    so the "C" locale. `value_ticks` checks labels with it (into a buffer, no allocation), as
    do the tests and the fuzzer; `ui`'s localized `NumberLabel` writes the same digits;
  - the value labels, the grid and the painter draw the same ticks;
  - a `difference` pane also draws its zero line in `Tokens.axisLine`;
  - `fuzz_value_ticks` drives autoscale and value_ticks from bytes, including 5e15 ± 1 and
    1e-300; an aiming block makes near-flat ranges and mid-range interval counts common. It
    checks the properties, not the formula: the ladder form of the step, the count bound,
    ticks increasing, inside the range and in [0, 1] on it, every multiple present, the
    on-screen spacing (but for the widest step there is, 1e308), and all labels distinct. The unit
    tests also compare the step with a brute-force search at ordinary magnitudes.

### 5.7 Readout and facts

- **What is under the cursor (K21).** `PlotSeries::nearest` sees values only: Missing and Dry
  samples are not packed. Used alone it would show a neighbor's value inside an outage. So the
  readout works from the shown `TimeSeries`, and asks the line only where that has no value:
  1. Find the sample nearest the cursor in the series' own times, every sample counted. The
     tolerance is the larger of half a column and half the series' `step()`; ties go to the
     earlier sample (`view::nearest_time`). A series with fewer than two values has no `step()`. The
     mean step of its samples stands in, so a gauge that was out for the whole range still reads
     "Missing" between two samples.
  2. A value: show it, with a dot on the line.
  3. Missing, or no sample within the tolerance, where the line runs through unbroken
     (`PlotSeries::nearest_on_line`): show the line's nearest value with its time, "1.25 m at
     12:40", and the dot on that sample. Waves every 30 minutes in 10-minute rows are Missing at
     two rows of three, and none of them is an outage. "Unbroken" is the gap rule's word (§5.1),
     not the drawing's: an outage narrower than a column is drawn as a stroke and still reads
     "Missing". The outages that the gap rule draws through (D127) read this way too.
  4. Missing where the line is broken, or Dry: show the word "Missing" or "Dry" and no dot.
  5. No sample within the tolerance and no line: show "—" and no dot. After now, a Missing or Dry
     sample of any series but a prediction reads "—" too, since a provider may send empty rows
     there: nothing is missing yet. A value there is shown: hiding it would hide a wrong clock.
- **The keyboard's stops** (`view::CursorPath`, `app::stepped`). The arrow keys step along the
  samples of the primary series: the first series drawn on the surface that has a value in the
  window, else the first one drawn. A series in a pane left out is never the primary one. A Missing
  sample is a stop only where the line is broken: there the user hears of the gap. Past the primary
  series' last sample the steps go on along the first pane's shown series that has a later one, and
  back the same way, so the prediction after now can be read. The window pans by half its width when
  the crosshair leaves it.
- `view::value_notation(const ValueTicks&) -> LabelNotation` is the ticks' notation with one
  digit more: at most 10 fixed decimals (as many as a tick label can have, so the readout never
  shows fewer than its axis) or 17 significant digits. `app` words values in it with `QLocale`
  and the unit symbol. The minus sign is the locale's, as on the stat cards ("-0.12 m" in English,
  "−0,12 m" in Swedish).
- **One count of digits for the card.** All values of one unit on a readout use the finest
  notation among their panes (`view::refined`), so Observed, Predicted and Residual line up:
  0.448 − 0.330 = 0.118. Each value is rounded on its own, so where the data has more digits than
  the card, the last one can still differ by one. The card never adjusts a value to hide that.
- `KeyedAt` is the time of a stop. When other series are drawn (new content, a series hidden or
  shown, another layout) that stop may be gone. The surface then moves the crosshair to the nearest
  one, or clears it when no series is shown. With new content (in compare a hidden member may land
  first after a refresh) a cleared crosshair waits and comes back with the first series shown,
  unless Escape, the pointer or the window's leaving its time comes first. When the user hid the
  last series, it does not come back. The first key press without a crosshair puts it at the stop
  nearest the window's middle. A hover at the place the pointer already had leaves a keyboard
  crosshair alone, since an item that moves under a resting pointer may cause one.
- `view::chart_facts(const FactInputs&) -> vector<ChartFact>`, with
  `FactInputs{vector<SeriesDrawn> series; TimeRange window; vector<vector<size_t>> panes}`, where
  `SeriesDrawn = variant<Hidden, Shown{optional<core::ValueRange> values}>` and a pane is its
  series' indices (`AxisGroup::series`). In reading order, `ChartFact` is
  `variant<SeriesShown{size_t series, optional<ValueRange>}, SeriesHidden{size_t series},
  WindowFact{TimeRange}, PaneRange{size_t pane, ValueRange}, PaneEmpty{size_t pane}>`: the shown
  series, the hidden ones, the window, the panes.
  - A series has its own range in the window (`visible_range`), so `app` can word §7.5's
    "Observed from -0.12 m to 1.25 m".
  - A pane's range is the join of its shown series' ranges (`core::join`), as `autoscale` is given
    it. It is not the pane's `PlotRange`, which has padding and headroom and outlives the data it
    was made from. `PaneEmpty` means shown series without a value; a pane whose series are all
    hidden gives no fact.
  - A chart without series gives no facts, not even its window.

  `app` words them for `Chart::description` (§7.5).

---

## 6. Application objects

### 6.1 `Chart` and `ChartSurface` (K5, K19)

**`app::Chart`** (QObject, GUI thread):
- **Content:** `ChartContent` is a value with a checked factory, `make(Fields{vector<ChartSeries>
  series; view::ZoneOffsets zone; optional<TimeRange> span}) ->
  expected<ChartContent, ZoneDoesNotCover>`. It holds the panes of all its series in each
  `PaneLayout` (overlay: `axis_groups`; stacked: `member_panes`) and the span that it is given:
  `view::chart_span` in Details (K8), the comparison's window in compare (§6.3). Samples can lie
  outside that span, and neither the window nor the keyboard reaches them. The surface chooses which
  layout is drawn. `ChartSeries{shared_ptr<const view::ShownSeries> series; StationRef owner;
  ChartColor color; QString label; bool starts_visible; optional<Debut> debut}`: the shared pointer
  aliases into its owner's `Displayed::shared()`, so nothing is copied. A `ChartColor` is a series'
  color or a compare slot. `starts_visible` is the feed's choice, since the residual starts hidden
  in Details and shown in compare's Residual measure. `debut` is set for a line that a fetch has
  just brought, which draws in (§7.1). `set_content(ChartContent, ContentPolicy)` takes a
  `ContentPolicy = variant<Reset, Restore{ChartState}>`, with `ChartState{view::Viewport;
  vector<bool> visible; optional<Time> keyed}` from `Chart::state()`. The policy decides the window
  and the visibility together:

  | Policy | Window | Visibility of each series |
  |---|---|---|
  | `Reset` | the whole span | `starts_visible` |
  | `Restore` | the state's, `clamped_into` the span | the state's |

  A feed works the policy out with a pure function: `content_policy` in Details (§6.2),
  `compare_policy` in compare (§6.3). Its inputs are the chart as the user left it and what that
  chart showed. Neither function asks whether the chart was cleared in between. Both feeds make the
  content with `content_in_zone`, the one place that goes from series, zone and span to a zone table
  that covers them. The table is made with each content, since a zone followed from the system can
  become another one. `Restore` also puts the keyboard's crosshair back in the panel, at the nearest
  sample, unless the pointer has taken it meanwhile. The expanded chart's is not kept: that view
  closes for a fetch (§7.2).
- **Visibility:** one `vector<bool>`, the flags that the chart draws by. In Details there are no
  others. In compare the set's flags come first, and the feed keeps the two equal (§6.3).
  `setVisible(i, bool)` sets one flag and `set_visibility` all at once. `visibilityChanged()` names
  no series: an earlier slot may have set other content, where the index would be another series or
  none. `SeriesListModel` (the chips) is a view of a `Chart`: it holds nothing. Compare's rows show
  the member's flag.
- **Window:** one `view::Viewport`, shared by the surfaces. `Q_INVOKABLE`
  `zoomAt(fraction, factor)`, `panBy(fraction)`, `panToStart()`, `panToEnd()`, `resetZoom()`, and
  by times, for the overview brush, `panStartTo(start)`, `setWindowStart(start)`, `setWindowEnd(end)`.
  Each surface has its own gadget of the window, with `atFullSpan`: a surface shows the window that
  its lines are drawn in, and until its next turn that may be the previous one.
- **`description`** (a property) follows the window when that has been still for 500 ms
  (`TimerSource`), never on every pan frame, and at once for everything else. After a zoom or a
  pan from the keyboard, QML calls `describeNow()`.
- **Now:** `nowChanged()` comes once a minute while now is before the span's end. The clock is read
  once per frame.
- **Surfaces:** `panel` and `expanded`, `CONSTANT` `ChartSurface*` members.
- `contentAboutToChange()` comes before anything has changed, for the list models: Qt wants a
  reset begun over the old rows.
- A setter changes all of its state, then emits, so a slot may call any setter. No slot may destroy
  the chart.

**`app::ChartSurface`** (QObject), one drawing:
- **Inputs:**
  - `active`, which starts false; the QML item that shows the surface sets it. A surface that goes
    inactive drops its crosshair, the pointer's and the keyboard's;
  - `stacked`: the pane layout, the expanded chart's switch in compare. It is each surface's own, so
    the panel overlays whatever the expanded chart does;
  - `setGeometry(SurfaceGeometry{widthPx, devicePixelRatio, paneHeightsPx,
    timeLabelSpacingPx, dayLabelSpacingPx, monthLabelSpacingPx, minValueSpacingPx, zoomPillPx,
    nowLabelPx, observedLinePx, otherLinePx, overviewWidthPx})`, with the plots' width,
    `ChartView.plotWidth`. The three label spacings are one `view::TimeLabelSpacing` in C++ (§5.5):
    for each kind, the widest of `tickSamples`' texts plus a gap. `zoomPillPx` and `nowLabelPx` are
    K23's free pixels, 0 where the pill or the label stands elsewhere. Where both are there, the
    larger counts;
  - `setHover(double fraction)`, `clearHover()`, `stepCursor(int)`, `stepCursorByTick(int)`,
    `clearKeyedCursor()`, which returns whether the keyboard had a crosshair to clear;
  - `announceWindow()`, for a key that moved the window. After the keyboard has rested for
    `announce_time` (150 ms, on the `TimerSource`) the surface emits `announced(text)`: the
    crosshair's readout, or the window if a key moved that last (§7.5);
  - `placeTimeLabels(TimeLabelSizes{widthsPx, gapPx, nowWidthPx})`, which changes nothing. It
    returns where the drawing's time labels and "Now" stand, given how wide QML draws them (§7.1).
- **Two levels of invalidation:**
  - level 1, for content, visibility, window, layout and geometry: lines, markers, autoscale, value
    ticks, time ticks, then level 2;
  - level 2, for the cursor and the minute: crosshair, readout and now line only. A hover never
    refills a line. The minute that takes now across an end of the window is level 1: the first
    pane's room for "Now" and an empty pane's words depend on it;
  - the overview has its own mark: content, visibility, its width, the room of its dates and the
    widths of the lines, which decide on their dashes (§5.2).
- **Coalescing.** An input marks what is stale and, if none is pending, arms a zero-delay
  `TimerSource` timer. The timer computes one frame per turn, while `active`, and publishes it
  once. An inactive surface computes one frame only: the empty one, when its chart is cleared. So it
  does not hold the last station's lines, or show them again for a frame. An input that arrives from
  a slot while a frame is published (a wider gutter, say) goes into the next turn.
- **One turn a frame.** In the application the timers are `ui::FrameTimerSource`
  (`src/ui/chart/`), whose zero delay ends in the window's next frame, when Qt Quick polishes its
  items. A plain zero timer ends with the event loop's turn. A mouse of 1000 Hz makes many such
  turns between two frames, each with a drawing that nobody sees. The polish comes after the
  pointer's last move and before the scene is copied, so the frame shows the newest window. The
  polish also goes on until nothing asks for more, so a wider gutter and the drawing for it are in
  that same frame. (`afterAnimating` comes after the polish: with it the lines would be a frame
  late.) A hidden or minimized window has no frames, and the delay is a plain zero. Where a window
  counts as shown but draws no frames, the delay is at most 100 ms. Moves are not merged in QML. A
  chart that never settled would hold up the event loop, so after eight turns the rest waits for the
  next frame, with a warning.
- **A change of height alone** decimates again, though the lines come out the same. Keeping them
  would not pay: the panes have fixed heights in the card, a resize of the window is no pan, and
  whatever asks for a height within a frame is answered by that frame's one or two drawings.
- **Publishing.** The frame is computed whole before the first signal. The models then take their
  new rows in three steps over all of them (`ChartListModel`): each announces what it is about to
  insert or remove, while the old frame can still be read; all swap, without a signal; each
  announces what changed, and the surface's own signals follow. So a slot on any signal reads
  the old frame or the new one, never a mix. A pane's delegate is the reader that needs this: it is
  made inside the panes' `rowsInserted`, with its own views of the ticks and the readout. If a model
  had swapped rows in and not yet announced them, such a view would insert them twice. So the panes
  are announced last. `FrameModels` holds the three steps and that order. `test_chart_surface.cpp`
  reads the whole frame in a slot of every signal. It finds the old frame in the signals of rows
  about to come or go, and the new one in all others.
- **Frame** (read-only, notified):
  - `window` (gadget: start and end in ms, the span's, `atFullSpan`, and the zoom pill's text,
    short and in full), `zoneText`, `omittedPanes` (the titles of the panes past the panel's
    three) and `drawnSeriesCount`;
  - `cursor` (gadget: whether it shows and whether the keyboard moved it, x, its time, and the
    readout as a sentence for the announcement);
  - `now` (gadget: whether it lies inside the window, x; §7.1), with a signal of its own. If it
    shared `cursorChanged`, each new minute would announce the keyboard's readout again;
  - `tickSamples` (gadget: `times`, `days`, `months`), with `tickSamplesChanged`: the texts to
    measure for the label spacings, times in the plain font and the others semibold. `times` is
    "00:00", or the repeated hour's texts when the chart's span holds one ("01:59 CDT",
    "01:00 CST"). These texts follow the span, not the window, so a pan across a clock change keeps
    the step. `ui` measures them again on the signal, and the next frame has the new spacing; the
    frame that brought them still has the old one. `chart_picture` measures the same texts;
  - `ticks` (`TimeTickListModel`: x, label, `namesDate`) and per pane a `ValueTickListModel` (y,
    label, `zeroLine`); rows change in place, so delegates stay. A time tick's row is known by its
    time, so a pan changes x alone, also when a tick leaves at the left;
  - `panes` (`PaneListModel`: title, unit, `leadsContent` (whether it is the content's first pane,
    which a heading over the chart names), value ticks, the words of an empty pane). A pane's value
    tick model lasts as long as the pane. The feeder has the pane's value axis and series from
    `drawing()`;
  - `readout` (`ReadoutListModel`), a row per series of the content, hidden ones too, so the
    legend and the card read one model: label, color, whether it is visible and drawn,
    value text and state, and the dot's pane, x and y;
  - `drawingChanged()`, with `drawing()` for the line feeder (§3.2), and `lines(series)` and
    `markers(series)` by value. All are for C++ alone, not `Q_INVOKABLE`: qmllint and qmlcachegen
    6.11.3 crash on QML that calls a method returning a list of lists;
  - `overviewChanged()`, with `overview_drawing()`, `overview_lines(series)`,
    `overview_markers(series)`, `overview()` (its value axis) and, for QML, `overviewDates`. The
    overview shows the first overlaid pane's shown series over the whole span: only one value axis
    fits a strip 64 px high.
- **Pure parts.** `make_drawing` (`chart_drawing.hpp`, level 1), `make_readout`
  (`chart_readout.hpp`, level 2), `chosen_panes` (`chart_panes.hpp`: what a surface has room for),
  the keys' steps (`chart_keys.hpp`) and `chart_words` are functions over values. The surface
  decides when they run. `make_drawing` takes a `DrawingSize`: a size and the pixels to keep free at
  the top, without saying what stands there. The surface makes it from its geometry, and the picture
  from its page. `Drawing::x_of` and `PaneDrawing::y_of` are the one way from a time and a value to
  a pixel.
- **Costs** are counted and timed per stage (drawing, overview, readout, publishing) behind
  `take_costs()`, so the bench can read the times, and the tests the counts.

**`app::chart_picture(PictureInputs) -> ChartPicture`** is a pure function, run on the pool.
`PictureInputs` holds the content (which shares its series), the visibility, the layout, the window,
now, the image's size in device units, the DPI, the lines' widths, the title block's lines and
the footer, the locale, and a function that measures a text, since `app` has no fonts. That function
comes from `ui` and runs on the pool. It owns plain values (family, weight and size per
`PictureFont`) and makes its `QFont` and `QFontMetricsF` there: captured fonts would share data with
the GUI thread's. `ChartPicture` is plain Qt Core values: panes with rectangles, polylines and
markers in page coordinates (decimated at the page's resolution by the same `make_drawing`), rules,
and every text with its place, legend and title block included. It names inks and slots, never
colors: `ui`'s painter maps them (§6.4).

Registration: `Chart`, `ChartSurface`, the list models and gadgets have `QML_FOREIGN` entries
in `src/ui/qml_types/chart_types.hpp`, beside `app_types.hpp`'s.

### 6.2 Details

`mov/app/details.hpp`, `details_chart.hpp`, `displayed.hpp`.

- **One result.** `app::worded(series, DisplayContext{owner, requested, zone, now})` runs on the
  pool and makes a `Displayed` of three parts: the series, the text and the `ChartContent`. The
  chart, the tiles and the footer therefore never show two units or two zones, and the GUI thread
  copies pointers only.
- **The zone table** (`zone_offsets`) is made there too, over the content's span, so it lasts as
  long as the content. A new zone, new units or a new fetch makes a new table; a minute's tick or a
  pan does not.
- **The requested range** is the query's, resolved at the time the request was sent
  (`SelectionFetch::sent()`), not at the time the answer came.
- **`Details::chart`** (`CONSTANT Chart*`) has content exactly while the state is `Ready`. A
  change of state sets the state first, then the chart (and with it the chips), the tiles, and
  emits `stateChanged` last, all in one turn. A slot on the way may change the state again: then
  the outer change stops, and the inner one has shown everything.
  `install` can run inside `Query::displayChanged` or `DisplaySetting::changed`, and so inside
  `chooseZone()`, because `.then(this, …)` runs at once when the pool has already finished.
- **What each change keeps.** `app::content_policy(last, next, series)`, a pure function,
  compares the `ChartSubject` (station, parameter, range) of the last display with the next
  one's:

  | Cause | Window and the keyboard's crosshair | Hidden series | Policy |
  |---|---|---|---|
  | Units, zone, datum | kept | kept | `Restore` |
  | Retry or refresh, also after an error or a stall | kept, clamped into the new span | kept | `Restore` |
  | Cancel | as left | as left | `Restore` |
  | Another parameter over the same range | kept | each series' first state | `Restore` |
  | Another range | the whole new span, no crosshair | kept | `Restore`, with the window reset |
  | Another station; another parameter and range at once | the whole span, no crosshair | each series' first state | `Reset` |
  | Loading, an error, a cancel with nothing to go back to | no content; what the last display had is remembered | as the window | — |
  | The selection changes or is cleared (closing) | no content, no timer; what was remembered is freed | as the window | — |

  - Another parameter keeps the window: someone who has zoomed into a storm wants the next parameter
    for the same hours. The value range is the new series' own, as with every content. (Decision:
    main session, 2026-12-24, provisional.)
  - The crosshair goes with the window, and to the nearest sample of the new series.
  - The pointer's crosshair is a place on the screen, so it stays under the pointer throughout.
  - A window at its full span follows the new span ("Last 24 hours", fetched an hour later, is
    whole again).
  - Hidden series are matched by role, quantity and label (without the note of a shift, which
    `ChartSeries::label` does not have), not by their index. So a hidden Observed
    does not hide the Predicted that stands alone in a range after now.
  - A station selected again after another is a new chart, whether or not the other's data came.
  - The range is the Range field's setting, not its instants. The NDBC parameter is the column
    shown, so choosing the default column by name changes nothing. A project station has no range.
- `Cancelled` shows the last `Ready` again (GD §4.3). If the units or the zone changed meanwhile,
  that is in the old ones at first, and it is displayed anew at once.
- A project station takes the same path (`Details::show_project`), and is displayed again when its
  layer's settings change (GD §4.9). Its span is its samples' extent, since nothing was requested.

### 6.3 Compare (D59, D88; K18)

**The parts.** `app::Compare` (`mov/app/compare.hpp`, `AppState::compare()`) owns the set, the data,
the Undo, the chart feed, the panel and the announcer. Each of these knows only those named before it.
`Compare` decides nothing itself. The map and the search take its set, QML its panel, and `Export`
its `export_source()`.

**Set.** `app::CompareSet` (a plain `QObject`, `Compare::set()`) holds
`std::array<std::optional<Member>, 6>`, indexed by `view::CompareSlot`, with
`Member{MemberId id; view::MemberChoice choice; bool shown}`. It has the members and nothing of the
panel: no rows, no mode, no candidate. `CompareData`, the chart feed and the map marks listen to the
set, and none of them needs a panel.

- `view::MemberChoice` (`query_state.hpp`) is `StationChoice`'s alternatives without `NoStation`.
  The type is derived from `StationChoice`, so a new network's choice needs no edit. Its
  operations stay in the type: `start_member`, `relist_member` and `station_of` are total, and
  `adopt_member` is `nullopt` only when the member is not that site. `as_member` takes over the
  `Query`'s choice, and `station_choice` puts a member's in a `RequestState`. The member's
  `StationRef` is derived from its choice, so there is no second copy to disagree.
- `MemberId` is a per-set counter that is never reused, and only the set can make one. It stands for
  the member's stay in the set, not for what the member asks: it survives `choiceChanged`.
- `view::CompareSlot` is a strong 0–5 with `letter()` A–F. A member keeps its slot until it
  leaves, so a color follows its station, never its rank.
- `place_for(StationRef) -> expected<CompareSlot, AddRefused>` says what `add` would do: the lowest
  free slot, or `layer_gone` (a project station whose layer was removed), `already_member` or
  `full`. The candidate row asks it too.
- `add(StationRef)` returns nothing. It ends in `added(member, slot)`, or in
  `addRefused(station, why)` with nothing changed, so a refusal has one way to be announced
  ("Compare holds 6 stations"). The choice is the `Query`'s current choice when that is the
  station's (the user's product and datum), else `view::start_member`.
- Who calls what: search's Shift+Enter calls `add`, Shift-click calls `toggle`, and Details' "Add to
  compare" is the panel's `addCandidate`.
- `add` and `toggle` tell of a station let in (`letIn`) or taken out (`takenOut`) after its `added`
  or `removed`. The listeners that follow the members take the latter two, and the announcer the
  former, so a change to many members is not one message for each.
- `remove(id)` and `set_shown(id, shown)` do nothing for a member that has left. One station taken
  out has no Undo (Q10).
- `clear()` takes all members out and returns them as `KeptMembers`: a `KeptMember{choice, shown}`
  for each slot that was taken, without its `MemberId`. `removed` comes for each, then
  `cleared(count)`. `put_back(kept)` makes them members again in their slots, with new ids: `added`
  for each, then `restored(count)`. It works on an empty set only, and leaves out a station whose
  project layer is gone. A choice without its menus (a session's, `view::from_saved`) gets them from
  the installed catalog, or from the next one.
- `adopt(MemberId, StationId, SiteSeries, now)` applies `view::adopt_member` at the sink's `now` and
  returns the member, or null when it has left. It emits nothing, since the member's fetch calls it.
  (`Query::adopt` does emit `menusChanged` and `choiceChanged`; what it leaves out is
  `requestEdited`.) `adopt`'s signature names USGS, the one network asked in two stages. A second
  such network needs its own.
- A newly installed catalog applies `view::relist_member` to every member, with `choiceChanged(id)`
  for each one that it changed. **The request may still be the same**, when only the menu grew. So
  `CompareData` makes `view::edited_request` again at the instant of the request it sent and
  compares, as `SelectionFetch` does, before it fetches.
- A choice is made from a catalog for CO-OPS only. `app::choice_catalog` is the one place that
  finds it, for the `Query` and the set.
- A removed project layer's members leave with it (`forget_layer`). The station has no name by then,
  so the announcement is one message naming the layer (`layerForgotten`), not one a member.
- **State before signals.** Every change is made before its first signal. When a layer goes, all its
  members have left when the first `removed` comes, and so it is for `clear()`. `put_back` has them
  all in when the first `added` comes. When a catalog lands, every choice is new when the
  first `choiceChanged` comes.
- **No listener of the set's signals adds or removes a member** (`qFatal`, counted as in
  `StationFetch`). So a signal is still true when the last listener hears it, and nobody has to look
  for a member again. `adopt` and `set_shown` are allowed there: a fetch started on `added` can land
  from the cache, and adopt, at once.
- **Hidden.** The flag "shown" belongs to the member, not to its line. A member can be hidden while
  it loads or sits out, when `Chart` has no line to keep a flag for, and it stays hidden when its
  series land. The set keeps the flag (`set_shown`, `shownChanged(id)`), and the export's
  `CompareMember::shown` reads it. The chart's flags are copies, which the feed keeps equal (below).
- No set-wide datum switch, and no per-member edits (Q9). The set lives for the run (Q11).
- **Highlighted member** (§7.3: Enter in the list, the filled ring). The set holds it, as an
  `optional<MemberId>` (`highlighted()`, `highlight(id)`, `highlightedChanged`). It never names a
  member that has left: when one leaves, `highlightedChanged` comes before the first `removed`. A
  hidden member can be highlighted.

**Clear and Undo (D152).** `app::CompareUndo` clears the set and holds what an Undo brings back: an
`optional<ClearedCompare>` (`offer()`). A `ClearedCompare` is the `KeptMembers` with the range as it
was asked for, and has at least one station, so nothing to undo is `nullopt` and never an empty one.

- The set does not know the range, and `CompareData` forgets it with the last member. So `clear()`
  reads it first, and `undo()` calls `set_range` right after `put_back`, before the next turn starts
  the fetches. The data load again once the range has settled (400 ms, below). A Latest range is
  resolved anew. A set that was cleared before it had a range starts with the `Query`'s.
- The first `added` ends the offer. Clearing an empty set leaves it as it is.
- Meanwhile the kept choices are relisted when a catalog lands (`view::relist_member`), and a
  removed project layer's stations leave them. The offer still knows how many were taken out:
  "5 stations removed from compare", and "Undo, bring back 4 stations". With none left it ends.
- Not brought back: the highlight, the chart's window, a Cancel. The measure is the chart feed's and
  did not change.

**Panel.** `app::ComparePanel` (`QAbstractListModel`, `AppState::comparePanel`) is the model of the
Details card in Compare mode. It works over the set, the fetches, the chart feed, the `Selection`
and the `Query`. QML sees the panel, not the set.

- **Rows.** One per member, in slot order. The member itself gives `seriesColor` (its slot's, with
  the letter; §7.5), `name`, `sourceName`, `shown` and `highlighted`. The rest words what
  `CompareData::standing_of` says of it: `kind` (Loading, Drawn, NoLine, Problem), `severity`,
  `detail` (source · datum · interval, or source · state), `peak` and `peakTime` ("peak Sep 11,
  19:00", in the set's range), `stateText`, `note`, and `sentence` for a screen reader. QML names a
  member by its row (`remove(row)`, `setShown(row, shown)`). No role is called "slot", since a slot
  could be passed as a row by mistake. `app::compare_words` has the words, each a pure function.
- `action` is what the row's button does: `retry(row)` and `cancel(row)`, by `can_retry` and
  `can_cancel`, or `showRange(row)`. It is one role because a row's roles change one by one: with
  two, a button that goes from Cancel to Retry would lose the focus. `showRange(row)` is for a
  member whose values all lie outside the set's range (`Elsewhere`, below). It sets the set's range
  to the time that those values cover, or to the last `show_at_most` of it.
- **For the card:** `chart` (the feed's), `title`, `memberNames`, `chartTitle`, `heading`,
  `unitLine`, `loadedText`, `allLoaded`, `hasChart`, `noChartText` (why no line is drawn),
  `measureNames` and `measureIndex`. `close()` ends Compare mode and clears the selection; the set
  stays.
- **Highlight.** `toggleHighlight(row)` highlights the row's member, or none. A double click undoes
  what its first click did (`takeBackHighlight`).
- **Range.** `range` is a `RangeField`, as the `Query` is, so the bar has the same field and popover
  in both modes. `CompareRangeField` offers the days of the network that goes back furthest, or
  every day when a file's station is in the set, and the days ahead when a member has predictions.
  For an empty set it is disabled with its reason, and so it is for a set of project stations only
  ("The data come from a file"), where it reads the time that the chart spans (GD §4.7).
- **Mode.** `comparing` changes neither the set nor the selection.
- **Candidate.** While `comparing` is on, a selected station that `place_for` lets in is the
  candidate row (Add, Details), with the slot it would take. In a full set it is the row too,
  without a slot. The panel works the candidate out when asked. So it never offers a member, or a
  station whose layer is gone, whether the set or the selection hears of a change first. `Selection`
  and `Details` are unchanged.
- **Opening a member's Details** (`openDetails(row)`) selects the station, hands the member's choice
  to the `Query` (`Query::start_with`), so Details shows the datum that the row showed, and ends
  Compare mode. PROVISIONAL: the owner has not seen this yet.
- **Announcements.** `app::CompareAnnouncer` listens to the set and the fetches, and words what they
  tell. In Compare mode the card announces that (`ComparePanel::announced`). Outside it a toast says
  it, since there is no row to show it. A refusal is always a toast. A removed layer is one message
  (`CompareSet::layerForgotten`), and so are a cleared set (`cleared`) and its Undo (`restored`).
- **Clearing.** `clear()` and `undoClear()` are `CompareUndo`'s. `canUndoClear`, `clearedText` and
  `undoName` are what the emptied card shows.

**Fetch seam.** `app::StationFetch` is one station, one request and one `KeptChain`, with the stall
timer, the generation, the two stages of USGS and the outcome signals. `start(EditedRequest,
core::Time now)` takes its request by value. An adopt sink `(StationId, SiteSeries, core::Time now)
-> EditedRequest` is called synchronously in the USGS series stage. StationFetch reads the clock
once for it and passes `now` in, so the request the sink returns is resolved at the instant recorded
with it (`sent().now`). Without that argument the sink would read a clock of its own, and a Latest
range could resolve at two instants. Then `SelectionFetch` would see an edit where there is none and
fetch again. The sink adopts (it never returns `SeriesFirst`) and does not throw.

- **The open session's answers** (`app::SavedAnswers`, `docs/phase6-design.md` §5). A member that
  starts, and one whose USGS series have just come, takes the answer given to its question over the
  set's instants, and sends nothing. `restore_range(asked, at)` settles the set at the instants it was
  saved with. Asked for again later, the same range has those instants again, as long as a member
  has a given answer of them. A first member with an answer brings the answer's instants. `refresh()`
  and `retry(id)` ask the network. What a member showed stays meanwhile, and when nothing comes
  (`not_refreshed(id)` says why); one that showed nothing takes its answer over the set's instants.
- `SelectionFetch` is the `Selection`/`Query` adapter over one `StationFetch`; its sink calls
  `Query::adopt`.
- `CompareData`'s sink calls `CompareSet::adopt`.
- Generations count per object: two members' generations can be equal. So compare keys on
  `MemberId` with the generation, never on a generation alone.
- **A fetch is never destroyed inside its own signals or sink.** Removal stops it at once
  and hands it to `deleteLater`.

**Data.** `app::CompareData` (`Compare::data()`) holds one `StationFetch` and one display per
member. It follows the set by itself. The UI tells it of a new range, a refresh, a Retry or a
Cancel, and reads `state(id)` and `range()`.

- **It emits nothing and starts nothing while the set emits.** A member that joins is `Waiting` at
  once, whichever of the set's listeners asks first: `state(id)` and `range()` look at the set
  before their own data. Its fetch starts on the next turn of the event loop, and `run_turn` is the
  one place where fetches start. A cache hit, a refusal or a seed ends inside that start, so it
  lands after every listener has heard of the member. A listener of `stateChanged` may therefore add
  and remove members, which the set forbids inside its own signals. The set's listeners may not call
  `set_range`, `refresh`, `retry` or `cancel`, since these emit (asserted).
- **State before signals.** A change to several members is made for all of them before the first
  signal. So at every signal the data of each `Ready` fetched member are of the range that `range()`
  gives, but for one that waits for newer ones or got none (`refreshing(id)`, `not_refreshed(id)`).
  **Fetched members** are all but the project stations (`view::is_fetched`, a fact of the
  member's choice; `CompareSet::any_fetched` for the set).
- **Range.** The set has a range of its own. It is resolved from the Query's range when the first
  member's fetch starts, again by `set_range`, and by the first data that a `refresh` brings. A Retry and a later member
  reuse the instants. An empty set has no range, and the Range field is disabled then. Zooming the
  compare chart fetches nothing (D119). `CompareRange` is `SettlingRange{asked, shown}` or
  `SettledRange{asked, at}`. `shown` is the range that the fetched members have data of until then.
  `at` is an `expected`: a range that fits no Time makes every fetched member `NotOffered`. In a set
  with project stations only, no member uses the range.
- **A project station** is not fetched. Its turn ends in `StationFetch`'s `InMemory`, as in Details,
  and its member takes the file's series from the layer. When Details shows the station, the member
  shares Details' `Displayed`; else it makes a display of its own, which counts toward the two at a
  time (below). It goes `Waiting`, `Displaying`, `Ready`, never `Fetching`. Its data are the whole
  file's, whatever the set's range (its `Arrival` is a `ProjectArrival`). So a new range starts it
  again only if it failed, and a refresh only if it failed or was cancelled (a set of files alone has
  no refresh). A project station is
  therefore still `Ready` when `rangeChanged` comes, and a listener may not take that signal for an
  empty chart.
- **A removed layer** is let go in these steps, all but the last in one call. Steps 2 and 3 do not
  depend on each other.

  | Step | Who | What is let go |
  |---|---|---|
  | 1 | `ProjectLayerListModel::remove` | its own share of the layer's data; `find(id)` is null from here on |
  | 2 | `removed` → `Selection::forget_layer` → `Details` | what Details showed of it, on the pool |
  | 3 | `removed` → `CompareSet::forget_layer` | all of the layer's members leave, then `CompareSet::removed` tells of each |
  | 4 | `CompareData`, for each | its fetch stops and is deleted on a later turn; its state and its display go to the pool |
  | 5 | a display that was being made lands | it finds no member and is dropped on the pool |

  `AppState` makes both connections. The compare feed lets go of its line in step 4 too.
- **A dragged range** is announced at once (`rangeChanged`) and fetched when it has stood for 400 ms
  (`range_settle`, PROVISIONAL). The steps of a drag or a picker send one batch, and a member that
  joins meanwhile waits for the range to settle.
- **What a settled range starts again:** every fetched member, when the range's instants changed.
  In any case it starts the members that failed or stalled, and those whose range was not over when
  they were fetched.
- **A refresh** starts every fetched member, and the others that failed or were cancelled, over a
  Latest range at the new now. A member with a line stays `Ready` with it (`refreshing(id)` says how
  far the newer data are), and `range()` moves when the first newer data are shown. A second refresh
  does nothing until all have ended (`can_refresh`). Whatever else asks again for what is shown, a
  Retry after a refresh in vain or the same range asked for again, keeps the line in the same way.
- **A range past now** (D121) is offered when at least one member's parameter includes
  predictions. The others keep the range, show what they have, and say "No data after today"
  in their row.
- **Seed.** A member can take its data from Details and send nothing. It does so when Details holds
  a `Ready` that answers the member's request over the set's instants. It shares the same
  `Displayed` when the units, zone and column are the same, else it makes a display from the same
  raw series. The first members to join also take Details' instants, if the Query's range is still
  the one Details asked for. Data of a Latest range, or of a range that was not over when they were
  fetched, can be taken for ten minutes (`seed_age`, PROVISIONAL); after that everything loads anew.
  (A project station asks nothing, so its display is shared by the series alone, above.) A request
  that Details is still waiting for is sent a second time (§12). A refresh and a Retry take no
  seed: the user asked for newer data, and gets what the network has.
- **A changed choice** (`choiceChanged`) is compared on the next turn with the request answered or
  under way, at that request's instant, and fetched again only when it differs. Data that land
  before that turn are labeled with the request that brought them.
- **Results** count for a member while its `MemberId` is in the set and its display key is still the
  one they were made for. The key changes with each start of the member's fetch as well as with each
  display, so it stands for the fetch generation too. The id alone is not enough: a new catalog can
  move a member from MHHW to MLLW during its stay. A display that lands under other inputs is made
  again, as in Details; both use `display_on_pool` (`display_task.hpp`) and `series_plan`.
- **Displays, two at a time.** A changed `DisplaySetting` fetches nothing: the series already held
  are displayed again, and the old display stays until the new one lands. At most `max_displays` = 2
  are made at once, in slot order; a superseded one counts until it is done. Measured (a debug build
  on Linux, through a unit change), with the display tasks alone:

  | Six members of | Heap at rest | Heap, peak | Process, peak |
  |---|---|---|---|
  | a year of minutes, observed and predicted, two displays at once | 520 MB | 690 MB | 800 MB |
  | the same, six at once | 520 MB | 1,020 MB | 1,040 MB |

  The next table goes through `CompareData`, with series that can really be asked for. CO-OPS pairs
  observations with predictions only at six minutes or an hour, so a year of minutes is one series.

  | Six members of | Heap at rest | Heap, peak | Process, peak |
  |---|---|---|---|
  | a year of minutes | 244 MB | 322 MB | 623 MB |
  | the same, a cached range and a seventh station in Details beside them | 374 MB | 565 MB | 817 MB |
  | six years of 6-minute pairs | 684 MB | 851 MB | 1,449 MB |
  | the same, with cache and Details | 975 MB | 1,357 MB | 1,824 MB |

  The limit of two covers the members' displays only. Memory also goes to the result cache (up to
  256 MB), to Details' own series and display, and to the parses and merges, which nothing limits.
  After the members leave, the heap is free, but the process keeps most of its size (§12).
- **Leaving** stops the fetch at once and deletes it on a later turn. `CompareData` emits nothing
  for it: `CompareSet::removed` has said it.
- **States.** `MemberState` is a variant: `Waiting` (nothing asked yet), `Fetching{FetchProgress}`,
  `Displaying` (the data are here), then Details' `Ready`, `Unlisted`, `NotOffered`, `Failed`,
  `Stalled` and `Cancelled`. `standing(state, measure, range)` says what the row shows, with the
  data for it. For most states that is the state itself. A `Ready` gives its line (`Drawn`),
  `NoValues`, `Elsewhere` or why it sits out (`SitsOut`). A station that answered that it has no
  data gives `NoValues` too. `Elsewhere{values}` is a line without a value in the time that the
  comparison covers; it holds the time that its values do cover. `standing_of(id, measure)` is a
  member's standing now, over `covered()`. The feed and the list both ask that.
- **Cancel** ends the work for a member in each of the first three states (`can_cancel`), and
  `stateChanged` tells it. One that is refreshing keeps its line (`takes_cancel`). A cancelled member is fetched again only by its Retry or by `refresh`,
  not by a new range or a new catalog. **Retry** goes by the same rule as in Details
  (`takes_retry`): `Failed` (which includes a station without data), `Stalled`, `Cancelled`, and a
  member that was refreshed in vain and shows its older data. On any other `Ready` member it
  is refused: `refresh` is the way to newer data, for the whole set.
- **Politeness.** `CompareData` has no limit of its own: every request passes the request gate,
  which lets one at a time through to NDBC and two to CO-OPS, whoever asks. The selected station
  goes before the compared ones (`fetch::Priority::secondary`), and those before a catalog refresh;
  none starves (PD §5.3).
- **Stall and the request gate (measured, Q31).** Three rules for the stall clock were tried.
  Started at the request, it ended one of six buoys `Stalled` at 25 s a file (one place at NDBC:
  five files ahead are 125 s), and four of seven gauges at 40 s a request (two places at CO-OPS).
  Standing still while the request waits at the gate, it cured that, but hid a silent host for 390
  to 1,260 s. As built, the clock runs, and starts again when the host answers anyone (GD §4.3).
  Both cases then end `Fetched`, and a silent host is reported at 120 s, whether one, two, three or
  six members wait, and to the selected station behind them. A row can say that its member waits for
  others: `FetchProgress::wait`.

**Measure (K11).** `view::Measure{observed, predicted, residual}` is a closed enum
(Q7). `measure_facts` says what each one is, and `measures` lists them in the order of the bar.

```cpp
struct NoObservations {}; struct NoPredictions {};
struct ResidualUndefined { core::ResidualErrc why; };
using SitsOut = std::variant<NoObservations, NoPredictions, ResidualUndefined>;
[[nodiscard]] std::expected<std::shared_ptr<const ShownSeries>, SitsOut>
member_series(Measure, const std::shared_ptr<const DisplayedSeries>&);
```

- Observed is the member's first observed series, else its first other series, else its prediction.
  A prediction station without a gauge has nothing else. The drawn series' role then says
  `predicted`, and its row must say so, because a gauge whose observations did not come looks the
  same to `DisplayedSeries`.
- Predicted is the prediction, with or without observations beside it: a prediction station does
  not sit out of its own prediction.
- Residual needs the pair. Without one, a member with a prediction, or with no series at all, has
  `NoObservations`; any other has `NoPredictions`.
- It goes by roles, never by values: an empty or all-Missing series is still the measure's.
- A member that sits out stays in the set, dimmed, with its reason worded.
- Mixed quantities are allowed and fall into their own panes (Q8).

**Chart feed.** `app::CompareChartFeed` owns a `Chart` and the measure. It sets the chart's content
from the members' lines. Each `Ready` member gives the series that `CompareData::standing_of` draws,
in slot order, in its slot's color, named after its station.

- **A prediction that stands in for observations says so** in its name, "Shell Beach (predicted)",
  under the measure Observed alone. `view::is_stand_in(measure, series)` is the one rule; the list's
  row and the export's names ask it too.
- **Panes.** Overlay makes one pane per axis group, and Stacked one pane per member
  (`member_panes`). The switch is `ChartSurface::stacked` of the expanded surface; the feed has no
  part in it, and the panel always overlays.
- **Span.** `CompareData::covered()` decides it by the members' stations, not by the lines at hand.
  With at least one fetched member (`CompareSet::any_fetched`) the chart always spans the set's
  range. A project station has all of its file's data, and these can lie years from that range: a
  2008 storm beside a gauge's last day would press both into slivers. A member without a value there
  has no line, and its row is `Elsewhere`. With project stations only, the chart spans the hull of
  their data, as Details shows them. No member uses the set's range then, and the Range field is
  disabled with the reason.
- **Window.** `compare_policy(last, of, series)`, a pure function, decides it from the chart's last
  state and the range that state was for: the range as it was asked for, and its instants. The same
  range gives `Restore`, and so do the same instants under another name. So a zoomed window stays,
  clamped, when a member lands or leaves, with another measure, other units or another zone, and
  over a refresh. A range over other instants,
  a change between a range and files' data, and an emptied set give the whole span (`Reset`), as in
  Details (§6.2). It makes no difference which lines were cleared in between: a project station
  keeps its line over a new range.
- **Who is shown.** The set's flag decides, since a member has it before it has a line. A box in the
  list writes to the set, and the feed passes the change to the `Chart`. A box in the chart's legend
  writes to the `Chart`, as in Details, and the feed passes the change to the set (it hears
  `visibilityChanged`). A line belongs to the member whose slot is in its color, whichever station's
  data it draws. So the legend and `ChartView` need not know of a set, and no box disagrees with
  another. When the set changes, the chart takes all of the set's flags in one step
  (`Chart::set_visibility`), and the feed does not listen to the chart meanwhile. With one flag at a
  time, the way back would undo a change of a member that is still being announced.
- **Who stands out.** The set's highlighted member. The feed gives its slot to the `Chart`
  (`set_highlighted`, `highlightedLetter`), which draws its line wider and over the others.
- **One zone table** (`ZoneOffsets`) for all lines: the display zone's over the chart's span, made
  with each content.
- **One system of units.** After a change of units the members' displays land one after the other,
  two at a time. The chart waits for the last of them: in two units, the lines of one quantity
  would stand in two panes for a moment. A member that lands meanwhile waits too. Another measure
  does not wait: the lines of the previous one go at once, and the chart is empty until the last
  display lands. So it never shows another measure than its control says. The zone changes at once.
- **Datum and letter in words.** In compare the readout writes a value with its datum,
  "0.589 m MLLW", since the panes do not name each station's. The crosshair's sentence and the
  chart's description put the letter before the name: "A Pensacola 0.589 m MLLW".
- **Freed on the pool.** The chart is often the last owner of a series that a member has let go,
  so the feed drops the replaced content there.
- **Cost of a landing** on the GUI thread, six gauges with a year of 6-minute values (87,600 a line;
  `mov_app_tests "[benchmark][compare_chart]"`, debug build): a landing takes 0.3 ms for the first
  and 0.8 ms for the sixth. That includes the zone table (0.03 ms for a year of the system's zone)
  and the chart's description. The panel's frame that follows takes 3 to 16 ms, 2.6 ms a line. It is
  drawn once a turn, however many members landed in that turn (§6.1; §2.3 has the release figures).
  Expanded, six stacked panes at 1,080 px take 27 ms and their overview 25. Another measure takes
  0.7 ms.

The compare panel shows this chart. Expand in Compare mode opens the same chart in
`ExpandedChart`, with Overlay | Stacked in its head and the letters at its lines' ends.

**What happens to a member, and who does what:**

| What happens | Set | Fetch | Feed and chart |
|---|---|---|---|
| it is added | `added` | `Waiting`; starts on the next turn | no line yet; the first fetched one beside files' stations makes the span the set's range |
| it lands | — | `Ready`, `stateChanged` | its line; the window stays |
| it fails, stalls or is cancelled | — | `stateChanged` | no line |
| it is hidden in the list | `shownChanged` | — | all of the set's flags; the content stays |
| it is hidden in the legend | the feed calls `set_shown`: `shownChanged` | — | the flag first, then the set |
| it leaves | `highlightedChanged` if it was, then `removed` | stops it; no signal | its line goes |
| the last one leaves | the same | has no range any more | cleared, and its window forgotten |
| another measure | — | — | new lines, or none while units change, then `measureChanged` |
| other units | — | displays again, two at a time | waits for the last |
| another zone | — | displays again | at once, by its own table |
| a range is asked for | — | `SettlingRange`, `rangeChanged` | nothing |
| it settles on other instants | — | all `Waiting`, `rangeChanged`, then a `stateChanged` each | cleared in `rangeChanged`, but for files' stations; the whole span if other instants were asked for, else as it was left |
| a catalog lands | `choiceChanged` where it changed one | next turn, only if the request differs | the names read again |

### 6.4 Export (K9, K13, K15–K17)

**Types** (`mov/view/export.hpp`):

```cpp
enum class DataFormat : std::uint8_t { csv, imeds, station_netcdf };
enum class ImageFormat : std::uint8_t { png, pdf };
enum class SeriesChoice : std::uint8_t { shown, all };
enum class RangeChoice : std::uint8_t { whole, window };
struct DataExport { DataFormat format; SeriesChoice series; RangeChoice range; };
struct ImageExport { ImageFormat format; };
using ExportRequest = std::variant<DataExport, ImageExport>;
using ExportSnapshot = std::variant<StationSnapshot, CompareSnapshot>;
```

`io::ExportFormat::series_json` has no `DataFormat` (Q15).

**The snapshot.** At press, `app` takes an `ExportSnapshot`. Which alternative it holds is the
scope; a request has no scope of its own, so the two cannot disagree. A snapshot holds only values
and shared series:
- `StationSnapshot`: the `ExportStation`, each of the chart's series with whether it is shown,
  and the window;
- `CompareSnapshot`: the measure, the window, the time that the comparison covers
  (`CompareData::covered()`, §6.3), and by slot the members. Each member has whether its row is
  shown. With data it has its `ExportStation` and its `DisplayedSeries` (`Displayed::shared()`).
  Without, it has its id and name and the reason: `NotReady` (loading, failed, stalled, cancelled,
  not offered, unlisted), or `NoSamples` when its station answered that it has no data in the range.

`mov/app/export_source.hpp` takes the snapshots. An `ExportSource` is one thing to export. It has
the chart, the snapshot or why there is none, an image's words, and `on_change`, which tells when
any of these may differ. There is no snapshot (`NoSnapshot`) when nothing is selected, when the
station's data are loading or failed, while units are changing, and for a Details chart with series
of several stations: a file has one station, and would file them all under the first. `Export` has
two, by `Export::Scope`: `station_source`, over Details, and `compare_source`, over the compare set,
its fetches and its chart's feed. It connects both and passes them on as `sourceChanged(scope)`.

**While the units change** (`CompareChartFeed::units_are_changing()`) the members' displays are in two
systems, and the chart has the old lines or none. The comparison has no snapshot then, and every
format is refused until the last display has come.

An `ExportStation` is made from one source, so its identity and what the file says of it cannot come
from two stations: a catalog's `core::GaugeStation`, a `ProjectStationRef` with its file's
`core::FileStation`, or a `CatalogRef` alone. The last is a station that its catalog does not hold,
such as a USGS favorite that a refresh dropped: it can have series, but has no name and no
position, and none is made up.

`now` is not in the snapshot: only the station netCDF writer takes it. A change of selection or
compare set during the export does not touch the snapshot.

**The plan.** `view::plan_export(const ExportRequest&, const ExportSnapshot&) ->
expected<ExportPlan, ExportProblem>` runs on the GUI thread. It reads metadata and the ends of the
time axes, never a sample, so there is no separate summary type. The export dialog asks
`Export::refusal()` for each format, and disables those that are refused; `refusal()` makes the plan
and words why not. Export plans again at the press. `ExportPlan` has a private constructor and
`FileSaver` takes one, so no unchecked request is written. It holds:
- `task()`, a `variant<DataPlan, ImagePlan>`. A `DataPlan` has the format, its tables with the
  chosen series in them, and the range to keep. It shares the series, so nothing goes back to the
  snapshot by index;
- `notes()`, a `MemberNotes`: what the user should know of the compare members and the series, and the
  file does not show by itself.
  - `skipped`: members that the request asks for but that give nothing, each with its slot and a
    `SkipReason`: `NotReady`, `SitsOut` (under Shown), `NoSamples` in the range,
    or for IMEDS `OnlyPredictions` (below) or `OnlyComputed` (a run's speed: its two components are
    more than the one series that the file holds of a station). Under Shown a hidden member is not
    asked for;
  - `stand_ins`: members whose prediction stands in for observations (`view::is_stand_in`, §6.3);
  - `out_of_view`: members that an image names in its legend, though they have no value in its
    window;
  - `altered`: the series that the user shifted, or stated something of, and what
    (`ShownSeries::note`), for every format and for a station too. A netCDF file says it itself, a
    line for each in its `comment` attribute (`StationNetcdfTable::comment`); a CSV has only its
    column names and IMEDS only its three header lines, so there the dialog and the toast say it;
  - `computed`: the names of the series asked for that a data file leaves out because the application
    computed them (the speed and direction of a run's components); a station's file has this note too.
    The file has the two components instead, also when they are hidden (`FromComponents`);
- `file_name()`, below.

A `DataPlan` holds its tables by format, `variant<CsvPlan, ImedsPlan, StationNetcdfPlan>`: several
for CSV, one for the others.

Under Shown a compare member gives its measure's series, if its row is shown; under All, every
series it has, whatever the measure and the row.

**Series without samples.** A series without a sample in the range is left out before anything is
checked: it adds no rows, and it cannot make a format refuse the others (IMEDS of a gauge that is
down holds its tide). "Sample" here means one that the format writes. CSV and station netCDF write
Missing ones, so an all-Missing series stays in: the gauge did report. IMEDS writes values only, so
there a series without a value is left out, and the days in the file's name are those of values.

**Predictions for observations.** Under Observed a member with predictions alone shows those (§6.3).
In CSV, station netCDF and the images they are named as what they are, and the dialog and the toast
say which stations have them. An IMEDS file has one quantity for all its stations, in its header, so
there such a member is left out (`OnlyPredictions`), and with no other left the format is refused.
IMEDS of the measure Predicted or Residual holds one quantity and is allowed. Its header names the
quantity, for a single station too (CD §5.2).

**A comparison's whole chart** is the time that the comparison covers. A project station's data are
its whole file's. Beside a gauge's last day, a storm of years ago is not on the chart, and so not in
the file either. Such a member is `NoSamples`, for an image too. Project stations alone give all
they have.

The checks run in this order, which is that of `ExportProblem`'s alternatives:
1. `NothingToExport{why, skipped}`: there is nothing; all is hidden (a station's series, or the
   members); the members are not ready or sit out (`skipped` says which); the window is asked for
   and there is none; no sample is in the range (an image needs only a shown series); or an IMEDS
   file of observations would have predictions alone;
2. `DuplicateStation{station, first, second}`: two members (by slot) have one station id, such as
   a gauge and the same gauge from a file. For CSV only when they also share an `io::CsvRowKey`
   (quantity token, unit, datum): otherwise its rows are told apart (`io::format_csv`'s
   precondition);
3. `NoPosition{station}`: a station without a position, in IMEDS or station netCDF, which write each
   station's position. CSV writes none and goes on;
4. `io::DuplicateQuantity{station, quantity}`: one station would put a quantity in two columns;
5. `ImedsOneSeriesPerStation{station}`: IMEDS with a station contributing more than one series;
6. `ImedsOneQuantity{station, found, first_station, expected}`: IMEDS whose series are not all one
   quantity (an IMEDS header names one for the file);
7. `io::QuantityConflict`: a format of one table with two generic quantities of one token. They
   are two when they differ in standard name, or when both have a label and the labels differ (a
   label that only repeats the token, as a netCDF round trip gives, counts as none);
8. `io::DatumConflict`: a format of one table with one quantity in two datum tokens (Q23; for
   IMEDS, one datum for the file: Q29);
9. `io::UnitConflict`: a format of one table with one quantity in units that do not convert;
10. `ImedsOneName{name, first, second}`: IMEDS with two stations of one name, below;
11. `io::FormatError`: what the writer would say of the columns or the times: a registry quantity
    without a unit or a reserved variable name in station netCDF, a unit named "unknown" or a year
    outside 0000–9999 in IMEDS, a time that no file holds.

The conflicts are `io`'s own values, so they name both stations. Their words can depend on the
format, which the caller knows from its request. There is no check for daily values: a `ShownSeries`
is a series of instants, so none can get here. Whoever shows daily values gives them a type of their
own and a check against `io::accepts_daily`.

**One set of rules.** The rules are `io`'s functions, without samples: `duplicate_quantity`,
`quantity_conflict`, `datum_conflict`, `unit_conflict` and `table_schema`, which `io::assemble` uses
too; `csv_row_key`, which `format_csv`'s assert uses; and `check_imeds_schema`, `imeds_holds` and
`check_station_netcdf_schema`, which the writers use. `assemble` asks them column by column and
`plan_export` rule by rule, so the CLI and the app can name another conflict first. A plan always
gives its tables, and its writer takes them: only the disk can still fail. A test compares each
plan with `io::assemble` and the writers, table by table, over every compare set of up to three
members from a pool that breaks each rule.

**Names in IMEDS.** An IMEDS block has its station's name and position but not its id, and a model
point is often named after its gauge and has the same position. Where two names would read alike as
written (`io::imeds_name`), each of those stations is written as `<name>_<id>`. Where the result
equals another station's name ("Bay" of id 1 beside "Bay_1"), every station gets its id. Names that
are still equal are refused (check 10). A station without a name is always written as its id.

**Labels.** A netCDF variable's `long_name` describes every station's data, so `table_schema` keeps
a label only when all its series have it; otherwise the writer uses the registry's name, or the
token.

The tables:
- **A station** makes one table, the CLI's shape, so the CLI goldens hold.
- **A compare set** makes one CSV table per export column key, in the order the keys are met,
  member by member (K17). The key is `ExportColumnKey{QuantityId; optional<Unit>;
  optional<VerticalDatum>}` and a generic quantity's label. It compares datum tokens, not
  `AxisDatum`: STND rows at two stations are each labeled truthfully in a file, though they cannot
  share a pane.
- **IMEDS and station netCDF** always make one table, so they refuse at checks 3 and 5 to 11. A
  table takes the first station's unit; `io::assemble` converts the others.

**Shaping and writing** start from the plan. They are one task, or two for a station netCDF:
- `view::prepare_export(const DataPlan&) -> PreparedExport` cannot fail. For each table it makes
  `io::StationColumns` from the chosen series (display units, as the user sees them), then runs
  `io::assemble`. `RangeChoice::window` slices with `core::slice`. `PreparedExport` is
  `variant<CsvTables, ImedsTable, StationNetcdfTable>`: several tables for CSV, one for the others,
  so its type says which writer takes it. A station without a position is at 0, 0 in a CSV's table,
  since `core::FileStation` needs one; the CSV does not write it. `prepare_export` cannot be
  cancelled (it takes about half a second for six members with two years of minutes); the result of
  a cancelled export is dropped, never written.
- `io::assemble`'s errors are checks 4 and 7 to 9: `DuplicateQuantity{station, quantity}`,
  `QuantityConflict{station, token, first_station}`, `DatumConflict{station, quantity, found,
  first_station, expected}` and `UnitConflict`, which carries the two units and the first station
  the same way. The CLI words them all (`docs/cli.md`). The app meets none of them after a plan.
- CSV and IMEDS run on the pool (`run_guarded`): shape, then
  `io::write_csv(path, span<const StationTable>, stop)` or `io::write_imeds(path, table, …)`.
  CSV writes one header, then each table's rows, and each row carries its own datum. Its
  precondition is that no two columns of its tables share an `io::CsvRowKey`; check 2 guarantees
  that. IMEDS writes its one table: the header line names the file's one datum and unit, so a
  per-block datum cannot be written (Q29).
- Station netCDF shapes on the pool, then posts the `shared_ptr<const StationTable>` to
  `NetcdfQueue::write(table, path, now, stop)`, which runs `write_station_netcdf` on the
  queue. It converts to canonical units itself and reports `unit_converted`.
- The stop token reads both Export's flag and, on the queue, the task's own stop. Every task returns
  `Written`, which is `expected<io::FileWritten, WriteError>` with `WriteError = variant<io::Error,
  fetch::Thrown>` (`mov/app/write_error.hpp`). `io::FileWritten` has the writer's warnings. When the
  file is there but its folder could not be synced, it has that error too (`not_durable`), so
  neither is lost. An image's own error does not belong in `WriteError`, which `NetcdfQueue` also
  returns: Export ends in `Exported` (below).
- A file is written beside its target under a temporary name, then renamed over it (CD §4.4). A link
  at the target stays, and the file it names is written. This has costs, which we accept. The target
  gets a new inode, so hard links to the old file keep the old content. Its permission bits are
  kept, but not its owner, ACLs or extended attributes. The folder must be writable, with room for
  both files. A crash can leave a temporary file: the next export into that folder removes those
  older than a day.

**Images (K13).** A *picture* is the layout, an *image* the file made of it.
`mov/app/chart_page.hpp` is `app`'s side; `mov/ui/chart/chart_image.hpp`, `chart_painter.hpp` and
`picture_file.hpp` are `ui`'s. `app` never sees `QImage` or `QPdfWriter`, only bytes. `FileSaver`
takes any picture as an `ImageJob` (`app::chart_job` makes the chart's); the scatter plot of high-water marks
is the other one (`docs/phase6-design.md` §8).
1. At the press Export asks `ui` for a `ChartPage` (`ExportServices::chart_page`, with the format
   and the number of panes): the page's size and resolution, the lines' widths, how wide a
   text is, and a function that paints a picture into a file's bytes. All are plain values.
   `ui::picture_style` reads the colors from `Tokens.palette` and the sizes from `Tokens` through
   the engine; none is copied into C++. `app::picture_inputs` adds the chart as it is and the words
   on the page.
2. The image pool (`FileSaverServices::image_pool`, not the global one: GD §3.4) runs
   `chart_picture`. A picture without panes ends the export (`no_room`). A chart without a window,
   such as that of a file's station without a row, never gets here: an `ImagePlan` holds the window,
   so `plan_export` refuses with `no_window`.
3. **PNG:** the same task paints the picture on an opaque `QImage` and encodes it, in the theme and
   the contrast shown. The image is 960 logical pixels wide and 540 high, at 2 pixels to a logical
   one. Each pane past the second adds 150 to the height, and a second row of the legend adds to it
   too; the most is 8,192, for some 50 panes. The size does not follow the window's: the panel's
   chart is 472 px wide, too narrow for a title and a legend, and one chart gives one file on every
   screen.
4. **PDF:** the GUI thread paints the picture on a `QPdfWriter`, through `end()`: one landscape
   page, Letter in the territories where CLDR says so (the United States, Canada, Mexico, Puerto
   Rico and ten more), else A4, half an inch free on every side, 300 dpi. Lines are paths, texts are
   text with Inter embedded, and nothing is transparent. The colors are the light theme's.
5. The pool writes the bytes with the same atomic write.

A stage that throws ends the export with a toast, also the one on the GUI thread
(`fetch::guarded`).

**A comparison as an image** is the comparison's chart. While the expanded chart is open the image
has its layout, else it is overlaid (`Chart::image_layout`; the dialog names the layout by
`Chart::imageStacked`). It has some things that a station's image does not:
- the title counts the stations, and the line under it names the quantity and the measure ("Water
  level · Observed", "Water level · Observed minus predicted"), since a stacked pane is titled by its
  station. `compare_words::heading` makes it, for the expanded chart's title too;
- a line for each station left out: "Not shown: C Panama City (its download failed)". Whoever gets
  the image has neither the dialog nor the toast;
- the legend has each station's letter, name, source and id ("B  Shell Beach · NOAA CO-OPS ·
  8761305", `PictureInputs::legend_notes`);
- each line ends in its letter (`ChartPicture::letters`), on a disc and with a leader as on screen
  (§7.3): in print without color the letter alone tells the lines apart. `line_letters` takes the
  image's scale, so the discs are as large on paper as in the window.

**On the page** stand the station's name; its network or file, and its id; the window in the zone
shown; the legend, where a series without a value in the window says "no data in this window"; each
pane's title (§7.1) with its unit and datum; the zone at the time axis; at the foot the application,
its version and when the image was made, in UTC. A line wider than the page ends in "…"; a pane's
title is cut before its unit.

**Different from the screen,** on purpose:
- lines down at the time ticks: on paper there is no crosshair to read a time by;
- value labels at least two label heights apart, since the picture's texts have other sizes than
  the window's (`Tokens.chartValueSpacing`);
- blocks in the legend, as follows;
- the time steps are those of 960 logical pixels, or of the page, whatever the window's width.

Widths, dashes, colors and the dashes' limit are the window's `Tokens`.

**A dense line in print.** Where a predicted line is too dense for dashes (§5.2) it is solid, and
without color only its gray tells it from the observed one. A line of 1.5 px in the legend shows a
gray poorly, so for the series of that pane the legend has blocks of color instead
(`PictureSwatch::Shape::block`). A pane whose observed line is as dense, by the same measure
(`SeriesLines::dense`), has blocks too, because that line is a band. A station's own image has no
names at the lines' ends: they would stand in the band that both lines make there. The swatch of a
line with a pattern has the pattern (`PictureSwatch::pattern`), scaled so that two dashes fit.

**Strokes in pieces.** Qt's raster engine works out all the places where a stroke crosses itself: a
year of tides, observed and predicted, took 10 s as one stroke each. On an image `ChartPainter`
therefore strokes 8 points at a time, with pieces that overlap by a segment or two, so that no bend
is open. A line that swings several times within a pixel's width is nearly vertical there. What is
steeper than 8 to 1 is drawn segment by segment, without joins, because the engine has a quicker way
for single segments. Six noisy series over the whole pane take 14 s in pieces of 16 points, 7 s in
pieces of 8, and 0.9 s with the steep parts in segments. Such a segment is half a device pixel (a
quarter of a logical one) longer at either end, since the engine rounds the ends of a single line.
On a PDF's page a line is in pieces of 16 points, for the reader's engine. Its points are rounded to
quarters of a dot (0.06 pt), because the numbers of the paths are most of the file and most of the
time in `end()`. A dashed line is one stroke on both.

**Inter's `calt` is off** in pictures. This font feature sets the ":" of "06:00" in a glyph for
which a PDF names no character, so text copied from the page had "0600". A space has the tab's
glyph, so some readers copy a tab for it. Inter has Latin, Greek and Cyrillic; other scripts come
from the machine's fonts, embedded too, and are boxes where it has none.

**Measured** (Release, on the shared build machine; the mean of two runs; hidden benchmark in
`tests/ui/test_chart_image.cpp`), six series of six-minute samples in one pane:

| Series | PNG, painted and encoded on the pool | PDF, painted on the GUI thread |
|---|---|---|
| a year of tides, 1 m apart | 193 ms, 128 kB | 85 ms, 212 kB |
| five years of the same | 267 ms, 116 kB | 116 ms, 290 kB |
| a year of noise, each over the whole pane | 911 ms, 129 kB | 108 ms, 342 kB |
| 27 days of predictions, in dashes | 271 ms, 554 kB | 97 ms, 352 kB |

Beside the letters' column the plot of a PNG is 816 px wide, and a tide of 12.4 hours has dashes there
for up to 28 days (§5.2).

The layout, on the pool, takes 1 to 6 ms. The PDF takes about Q25's 100 ms: the window pauses once,
right after the file is chosen. The PDF stays on `QPdfWriter`. A gauge's observed and predicted
lines over a year are 86 kB.

**Errors.** `ImageExportError` is `no_room`, `paint_begin_failed` or `encode_failed`. Export ends in
`Exported`, `expected<io::FileWritten, ExportError>` with
`ExportError = variant<WriteError, ImageExportError>`.

**Two types.** `app::Export` answers the dialog: what a format refuses or leaves out, and at the
press the plan. `app::FileSaver` (`mov/app/file_saver.hpp`, `AppState::fileSaver`) saves one file at a
time, whatever it is of: the proposal, the tasks, the toasts, Cancel. What else there is to save goes
to it too (`docs/phase6-design.md` §8).

**Lifecycle.** A save goes through these steps:
- **One at a time.** While an export runs, the dialog's Export button is disabled. The Export
  command and the button in Details stay enabled: they open the dialog, which has the running
  export's Cancel (§7.4).
- **At the press,** `propose()` takes the snapshot and the plan and gives the URL for the save
  dialog, in the folder of this session's last export (first the documents folder). `saveTo()`
  writes that plan, `dropProposal()` lets go of it. Until one of the two, the proposal is
  `pending`, and every other is refused: so what an open save dialog names is what is written. `saveTo()` without a proposal is a fault of the caller: it writes nothing, logs a warning
  and shows an error toast.
- **Progress.** After 1 s a toast shows "Exporting…" with Cancel (D110's pattern,
  `TimerSource`). It has no bar, since the writers do not say how far they are.
- **Cancel** (`FileSaver::cancel()`, also the toast's action) raises the flag. The toast says
  "Cancelling…", without an action, until the export has ended, and the lock (`busy`) stays until
  then. `saving` ends at once, and the dialog follows it, whoever cancelled. A cancel that comes
  after the last poll, right before the rename, is too late, and the toast says the file is written.
  A second cancel does nothing.
- **The one end** (`finish`) releases the lock and turns the toast into the result:
  - done: the file name and folder, with the writer's warnings worded in its details (`rows_omitted`,
    `value_reads_as_missing`, `unit_converted`; Phase 2 open item 8, Q19) and the plan's `notes()`:
    the skipped members ("D Shell Beach: still loading; not exported", Q24), the stand-ins
    ("Predicted, not observed: A Pensacola"), those out of an image's window and the computed series
    left out. The toast's text counts each kind. The next export is proposed in the same folder, if it is still there;
  - cancelled: "Export cancelled", with the target as it was;
  - failed: an error toast.
- **Quitting** (D129, `mov/app/quit_guard.hpp`). While an export is being saved the application asks
  first: "An export is still being saved. Quit anyway?" (`QuitDialog.qml`). Nothing is asked before
  the save dialog is accepted, nor once the export has been told to stop.
  - *One place.* Every quit closes the main window first. The window's own button does so directly.
    `Qt.quit()` (brand menu, Ctrl+Q) sends a quit event, which Qt turns into closing the windows; on
    macOS the application menu's and the Dock's Quit send the same event. `Main.qml`'s `onClosing`
    asks `QuitGuard::requestQuit()`; if it says no, the close is refused, which stops the quit, and
    the question opens. No event loop is nested.
  - *Keep saving* (the default; also Escape and Close) goes on as before. *Quit* cancels the export
    and quits at once; the old file stays, unless the rename had been done already.
  - *The export ends while the question is open* (provisional): saved with nothing to add, the
    application quits. If it was not saved, or was saved with a remark (a warning of the writer's, a
    `notes()` entry, a disk that did not confirm), the question closes and the application stays, so
    that the user can read the toast (`FileSaver::End`). An IMEDS file always has one: the format holds
    no station ids.
  - *With unsaved work* in the session too, one question stands for both: the session's
    (`UnsavedDialog.qml`), which adds that the export will be cancelled.
  - *A log out or a shutdown* does not wait for an export alone: it is cancelled and nothing is asked.
    With unsaved work the session's question holds the log out up (`phase6-design.md` §6.8), and the
    export goes on until the user has chosen to go. `mov/ui/session_end.hpp` asks
    `QuitGuard::request_log_out()` on Qt's `commitDataRequest`, and refuses with
    `QSessionManager::cancel()`. No window has to close for that.

    | Platform | Log out or shutdown | Known from |
    |---|---|---|
    | Windows | Qt makes the request when Windows asks (`WM_QUERYENDSESSION`). While there is a question or a save the answer is no: Windows then names the application it waits for, and goes on once that one is gone. The user can log out anyway there, which ends the process | Qt's source and Microsoft's documentation; not run |
    | Linux, X11 with a session manager | Qt makes the request. To refuse, Qt asks the session manager for an interaction and calls the log out off in it. Without one the windows are closed later, and the question is asked then. A checkpoint, which ends nothing, looks the same and asks too | Qt's source; the handler in a test |
    | Linux, Wayland or no session manager | Qt says nothing. A process that is ended leaves the old file and a temporary one, removed later. A desktop may close the windows instead. The application cannot tell that from the user's own close, so an export alone is asked about too | Qt's source; not run |
    | macOS | Qt makes the request at every quit; the system's quit event may have a reason (`session_end_mac.mm`). A log out, restart or shutdown: as above, and the refusal calls it off (`NSTerminateCancel`). For a quit of all applications, no reason, or one we do not know, it is a quit as any other (`ends_session`), since a needless question costs a click and a needless cancel costs the file | Qt's source and Apple's header; the decision in a test; the reading never compiled here |

    If another application then refuses the log out, the session goes on. An export alone is cancelled by
    then, and its toast says so.
- **Wording.** The activity is an "export" everywhere: the command, the button in Details, the
  dialogs and the toasts; only D129's question says "being saved". `mov/app/export_words.hpp` words
  an `ExportProblem` with the request's format and the stations' names (an id for one without a
  name, or that shares it), a skipped member, and the toasts while it runs and at each end; an
  `io::Error` has `to_message`'s words. Two cases get their own sentence:
  - `FileWritten::not_durable`: the toast of a written file with "The system could not confirm that
    it reached the disk.", a warning;
  - `io::target_refused(error)`, a rename that Windows refuses without saying why: "<file> could not
    be replaced. It may be open in another program, or you may not be allowed to change it."
- **Paths.** The chooser's `QUrl` becomes a path through `toLocalFile().toStdU16String()`.
- **File names.** `ExportPlan::file_name()` proposes `<stem>-<YYYYMMDD>-<YYYYMMDD>.<ext>`
  (compare: `compare-<n>-stations-…`, with the number exported, and `compare-1-station-…` for one).
  A file that holds only predictions or only residuals has `-predicted` or `-residual` before the
  days, for a single station too. The days are the UTC days of the first and last sample written, as
  the files' times are UTC; an image has its window's. They are left out when there are none or a
  year is outside 0000–9999. Only a plan has a name, so a refused format has none.
- **The stem.** `view::file_stem(const ExportStation&)` is one total function for file names. (A
  PDF's title is the station's name, as on the page.) A catalog station gives `<provider
  token>-<id>`. A project station gives `project-<name>`, with `-<id>` when the id is not the name;
  a `ProjectStationRef` alone has no name, so the function takes the `ExportStation`. Each run of
  some characters becomes one `_`: those that a file system refuses, that a URL reads as syntax
  (`#`, `%`: the dialog takes a URL) or that cannot be seen (controls, bidirectional overrides, a
  no-break space). Each part is cut at 64 bytes, between characters, and loses spaces, dots and `_`
  at its ends. Where that changed something, `-n<k>` follows, the station's number in its layer
  counted from 1, so "A/B" and "A:B" of one file get two names. Two layers can still give one name,
  and the save dialog asks before it overwrites. A catalog id has no such number to add. So a new
  network must be added to `catalog_stem`'s list, which asks whether the network's ids come through
  unchanged. The prefix keeps every stem off Windows' reserved names (CON, NUL).

---

## 7. User interface

### 7.0 The drawings

§7's visual reference is `~/.cache/metoceanviewer-dev/tmp/mockups/chart/` on the development host
(outside the repository, as D79 asks), drawn at real size over the Details card with real CO-OPS
data: `details-*.png` (§7.1), `expanded-dark.png` (§7.2) and `compare-dark.png` (§7.3). The owner
approved them (D125).

Where a drawing and this text differ, the text holds. It differs on purpose in three places: the
Station and Compare switch and the measure's row (§7.3), the zone name's color (§7.5), and "Now"
while zoomed (§7.1).

### 7.1 The Details chart

`src/ui/qml/chart/ChartView.qml` takes `chart: Chart` and `surface: ChartSurface`, both required.
The units and the zone are in the chart's content.

- **Around it.** The Parameter, Datum and Range bar is pinned above the scrolled content.
  The title, the units line and the series chips stay directly above the chart. The units line
  edits `DisplaySetting`; the chart is then derived again and keeps its window (`Restore`, §6.1).
- **Layout.** One pane per group in a column, sharing x, with one time axis under the last:

  | Part | Height | Token |
  |---|---|---|
  | first pane's plot | 140 | `chartHeight` |
  | the same under a table of runs in a low card | what is left, 64 to 140 | `chartLowHeight` |
  | each further pane: its title row, then its plot | 34 + 96 | `chartPaneTitleHeight`, `chartPaneHeight` |
  | time axis | 22 | `chartAxisHeight` |

  One pane is 162 in all, two are 292. Each pane is a `LineLayer` instance in the plot's place,
  with the overlays over it. `ChartView.plotWidth`, the view's width less the gutter, is the one
  width of the plots: the panes, the time axis and the surface all have it from there.
- **Pane titles.** The heading above the chart names the content's first series, shown or not, so
  only the pane of that series (`leadsContent`) goes without a title. Every other pane has its
  own: the name in semibold and its unit, "Residual m". A residual names no datum. With the observed
  and the predicted level hidden, the residual's pane is the only one, at the top, with its title
  over it. A title too long for the pane is cut off, never its unit. A stacked pane of a compared
  station is titled by the station, "A · Pensacola", since the card's head names the quantity. While
  the panes have several quantities the title is "A · Water level · Pensacola". An overlaid pane
  keeps its quantity as title, also with one station in it.
- **Nothing to draw.** With every series hidden the first pane's place says "Every series is
  hidden" and the card keeps its height. Under the chart, "Not shown here:" names the panes
  past the third (Q8).
- **Value labels (K12, Q4).**
  - `ValueLabels` is a `Repeater` of `NumberLabel`s at the pane's value ticks, in a gutter
    left of the panes.
  - The view gives the surface `Tokens.chartValueSpacing`, 24 px as in the drawings, as the least
    distance between two labels (§5.6). Three days at Pensacola have six labels on the first
    pane's 140 px. That plot has three labels or more for all but a few ranges in a thousand. A
    further pane has 96 px, and only two labels for about three ranges in ten.
  - The gutter is as wide as the widest label of every pane, or as the zone's name, so stacked
    panes line up. At the full span the gutter is measured on every frame, so hiding a series with
    wide labels narrows it. While zoomed it only grows: a pan shifts the plots for a wider label and
    never back. Other content measures it again. The gutter ends on a whole device pixel, from which
    `DevicePixels` counts the places of the thin lines.
  - No cycle: value ticks and the zone's name depend on the pane heights and the window, not on the
    width. A frame whose labels need another gutter is followed by one more, and the plots show
    once the first gutter is known.
  - The names of a window with clock changes are cut off past `Tokens.chartZoneMaxWidth`, 104 px,
    which the widest two, "UTC+10:30/+11:00", do not reach. One name is never cut off: "UTC+05:3"
    would be another zone.
- **Overlays:**
  - `GridLines` in opaque `Tokens.gridLine`, since gridlines cross;
  - the crosshair (`Tokens.crosshairWidth`, with dots at each series' value);
  - under the last pane, `TimeAxis`: ticks and labels, with the labels at midnight ("Dec 21") in
    semibold, and the zone's abbreviation at the left, under the value labels. `ChartView` gives
    the surface the room for each kind of label: the widest of `tickSamples`' texts in the
    label's font, plus `space4`. `view::place_tick_labels` says where each stands. A label that
    would leave the plot moves inside it. Of two that would then touch, one goes, and a date
    outranks a time of day, as among the ticks (§5.5). While zoomed "Now" is such a label too, and
    outranks all others.
- **Lines:**
  - observed `chartLineWidth` (2), others `chartSecondaryLineWidth` (1.5);
  - the predicted series is dashed (`Tokens.lineDashes`) as long as its dashes can be seen (§5.2), so
    it differs from the observed one without color too (P10; Q5). A layer's lines have its line style.
    The swatches in the chip, the readout and the legend have the line's pattern at every zoom; a
    compared station's letter disc has none;
  - a dimmed line is an opaque tint toward the surface.
- **`ReadoutCard`** is a small `RaisedSurface` 12 px beside the crosshair, at the top of the first
  pane; it flips sides at the pane's edge. It has the time in the zone, then a row per shown series
  (swatch or letter, label, value). While zoomed it stands under the pill's 34 px, also for a
  keyboard crosshair, so that the pill stays in view. It is not enabled: the pointer, its wheel and
  its presses go through it to the plots.
  - It covers about 160 of the plot's 441 px beside the crosshair, and we accept that. It never
    covers the line at the crosshair, it moves with the pointer, and it goes when the pointer
    leaves. The other places are worse: the chips row has no width for three values beside the
    units line, the stat tiles are 160 px away from the pointer and scroll out of view, and a row
    of its own would cost height that the smallest window does not have. The expanded chart covers
    nothing (§7.2).
  - With more than three rows (Compare) it lists letter and value only, in two columns.
- **Pointer:**
  - hover moves the crosshair (level 2 only) and a drag pans;
  - Ctrl (⌘ on macOS) with the wheel, or a pinch, zooms about the pointer;
  - the plain wheel keeps scrolling the Details panel (Q3), and so does a drag up or down;
  - no gesture ever fetches (D119).
- **The feel of the pointer.** `ChartGestures` lies over the plots and draws nothing;
  `ChartMotion` moves the window on after the hand has let go. It feels like the map's. A wheel turn
  glides to its zoom (`Tokens.glideTimeConstant`, 80 ms, `MapZoomer`'s too). A pinch follows the
  fingers directly. A drag let go in motion runs on for 0.5 s, over a fifth of the distance that its
  speed covers in a second (the flick of Qt 6.11.3's `MapView.qml`). A press, a pinch, a key, the
  pill and new content stop it. The keys do not glide.
  - A hand that has not moved for `Tokens.handRestTime` (60 ms) is at rest, and the window stays
    where that hand lets go. Qt keeps the speed of the last move however long ago it was, so
    `MapView` would still flick; `StationMap` ends that flick, by the same rule.
  - On a touch screen a second finger makes a drag a pinch, with no run-on in between. When one
    finger of a pinch lifts, the other never makes the window jump. It pans on if it was down first,
    and does nothing if the two came together (Qt then never offers it to the drag).
  - Only a moving pointer takes the crosshair from the keyboard. A resting pointer does not, though
    things move under it: the plots, when their labels need a wider gutter, and the pill, when it
    comes and goes.
  - The hover is over the whole column of panes, their title rows included, and not over the pill.
  - Qt sends no hover while a button is down, so the drag moves the crosshair itself.
  - Qt's translation of a touchpad's pinch cannot be used (6.11 counts it from the window's corner),
    so the pan of a pinch is taken from the fingers' middle.
  - Ctrl + wheel from a touchpad is accepted on every platform, because Windows sends a touchpad's
    pinch as that.
- **The zoom pill (D119).** While zoomed, a pill at the top right of the first pane reads
  "Showing Dec 21, 06:00 to Dec 22, 02:00 · Reset", in the display zone. Pressing it, or the 0 key,
  returns to the fetched range (K8's span). With the pill the window glides there, with the key it
  does not.
  - **Wording.** Within one day: "Showing Dec 21, 06:00 – 14:00". When the window starts and ends
    at midnight, whole days: "Showing Dec 3 to Dec 4", the last day included. Years show only when
    the two ends differ in year. If the text is wider than the plot, "Showing" is left out. The
    accessible name always has the years, the times and the zone.
  - **Room.** The pill is about 283 px wide and 26 tall. While it shows, the first pane keeps its
    top 34 px free of lines (K23). In the expanded chart the pill stands in the first pane's title
    row and needs no free space.
  - The Range field keeps naming the fetched range, so the two are never confused.
- **Header.** Expand is enabled while the card has a chart, and Export by `Shell.exportOffered`
  (§7.4).

**Now, and a range that runs past it (D121, K20; Q32).** With "Water level" and a
range to next week, Observed stops at the last observation and Predicted runs to the end.
- A thin vertical line marks now in every pane. Its label "Now" stands at the top of the first
  pane, right of the line, or left of it near the right edge; the pane keeps its top 16 px free
  for it (K23). While zoomed the pill has that place. The label then stands on the time axis under
  the line, wherever now is, so it does not jump during a pan; it replaces any tick label it would
  touch. The line passes behind the pill, and behind the series' lines. It is `Tokens.nowLineWidth`
  (1) in `textSecondary`, and solid, so it is not taken for the crosshair or for the dashed
  prediction. It shows only when now lies inside the window.
- "Now" is the `Clock`'s, moved once a minute by a `TimerSource` while the span contains it.
  An image carries the time of the export's snapshot. The line is not where the observations
  end: the space between them is the provider's delay, and it shows truthfully.
- The end of the observations is an end, not a gap. No line, stroke or marker follows it.
- **Residual** exists only at times both series have (`core::residual`), so it ends with the
  observations. It is never drawn as zero, nor held at its last value. Its pane keeps the shared
  time axis and is empty after now.
- When the window holds no residual at all (zoomed into the future, or a range wholly after
  now), the pane says "No observations yet" in its middle. A pane can be empty for other reasons:
  every sample is Missing, or the zoom is into an outage. Then it says "No values in this range"
  when the window is the whole span and "No values here" when zoomed. A line that runs through the
  window between two samples is not empty. The image has the same words. The chips of Observed and
  Residual are off with the same reason when the whole range has none.
- The readout after now gives Predicted its value and Observed and Residual "—" (§5.7).
- The y axis fits what the window shows, predictions included. "Peak predicted" covers the whole
  fetched range, so it may name a time to come; its tile shows that time.
- **What CO-OPS sends for observations after now** (tried 2026-12-23, provider-apis §2.2): for a
  range that runs past now, the observations so far and no rows after them; for one wholly after
  now, HTTP 200 with "No data was found". Nothing fails either way: a pair without observations
  keeps its predictions alone (`fetch::coops::PartialPair`). A recorded reply of each:
  `tests/fixtures/io/coops/water_level_past_now.json`, `water_level_after_now.json`. Should
  empty rows ever come after now, they would show as nothing too: a Missing sample draws no line,
  and after now the readout says "—" for it (§5.7).
- **Where the range's end is not now.** A Custom range may end before or after now, a preset at
  the now of its fetch. The time axis therefore takes its end from the range (K8), and only
  the line at now from the clock.

**The card, the drawer and the map's controls (K22; decisions 163 and 164).** The map's controls
have the window's bottom left corner to themselves, so nothing about Details concerns them; the scale
bar stands beside the attribution. `MapLayout.qml` has the numbers: the controls' place, the card's
height, the toasts' room and the free map. The Shell makes it; the Shell and `Main.qml` place their
items by it, and `StationMap.qml` moves the map by it.

- **Controls.** 16 px from the window's left and bottom, 42 px high. Their place depends on the
  window's height alone. The open drawer and the toasts end 8 px above them.
- **The card** is as tall as its content asks, but ends 8 px above the room the attribution takes (38
  to 40 px above the bottom, by the font), which leaves the scale bar its place under it. With its top
  at y = 74 it is 533 px tall with one pane and 663 with two. At 1280 × 800 the whole card
  shows. At 960 × 600 it is 486 px: the first pane and its time axis end at y = 533, inside the
  viewport's 540. The residual pane and the footer scroll.
- **Toasts** stand centered at the bottom, above the controls' row.
  - While the drawer is open they stand right of it, between it and the card or the window's edge,
    where that leaves `Tokens.toastRoomMinWidth` (330). So they do not cover "Add data…".
  - While the drawer and Details are closed they stand in the window's middle, 230 px clear of both sides
    (`Tokens.toastSideRoom`), so that they do not meet the map's style menu while that is open.
  - Beside Details they stand left of the card, and over the open drawer's foot where the drawer
    leaves them too little. At 960 × 600 a toast has 330 px, too little for a title and four buttons
    on one line, so `Toast` is stacked when its text does not fit on one line.
- **The first-run card** waits for Details to close where the two would meet.
- **Flying to a station.** The window's center is under the card at 960 px. A flight therefore
  puts the station in the center of the **free map**: right of the drawer, left of the card, below the
  top row and above the attribution.
  - The card's place counts also while Details is closed: the station a flight goes to opens it.
  - At 960 × 600 that is about (252, 317).
  - If the free map is under 120 px wide (960 px with the drawer open), the open drawer is
    ignored: the station is then under the drawer, not under the card.
  - `view::center_for` (flights) and `view::nearest_center_for` (clicks, below) are the pure parts,
    and `MapCamera` hands them to QML. Near a pole the center stops at the world's edge.
- **A click on a station** moves the map only when the card covers the station, and then by the least
  that brings it into the free map.
  - "Covers" is judged with the station's whole mark (`Tokens.mapMarkRadius`, 24 px: a compared
    one's letter reaches that far), against the card as tall as it is.
  - It is judged in the frame after the click, when the card has its new height, and again as the
    card grows with its data. A station lower down is thus uncovered when the card reaches it, not
    in advance: a tall window whose card never does keeps still.
  - The map pans once per click. Once the user has moved the map, or another station is selected,
    the growing card moves nothing. A click on a station stops a flight or a glide under way.
- Tests: `tests/view/test_camera_view.cpp`, `tests/ui/test_map_layout.cpp` (every number here),
  `test_shell.cpp` (with the real chart: its time axis inside the card's viewport at 960 × 600), and on
  a map `test_map_keys.cpp` (the controls' places and pixels in four window sizes, whatever opens, and
  in every frame of the drawer's motion) and `test_map_layers.cpp` ("[uncover]").

**What moves (decisions 144 and 147).** Motion shows where something comes from or goes to; nothing
else in a chart moves. The times are `Tokens.durationShort` (120 ms), `durationMedium` (200) and
`durationLong` (300), and for the lines `durationDraw` (800). While `Tokens.motion` is off they are
all 0, and every change below happens at once.

| Change | Motion |
|---|---|
| Data that a fetch brought: a station's first display, another station, parameter or range, Retry, a compared station's first line or another range's | The lines draw in from left to right in 800 ms (`easingDraw`, InOutQuad), while the card grows in 300. A lone point shows as the edge passes it. The axes, labels and tiles are there at once |
| A series shown again brings its pane | The card grows by the pane (130 px) in 300 ms. The pane is laid out at its place and fades in over the last 180 ms; its line does not draw in |
| The last series of a pane is hidden | A picture of the pane fades in 80 ms, the card shrinks in 200 |
| Chart \| Table, Overlay \| Stacked, Compare's measure | A picture of the old view fades over the new one in 120 ms |
| The zoom pill | The window glides to the whole span as for the wheel |
| Everything else: a pan, a zoom, a resize, the theme, units, zone, datum, a refresh, a buoy's other column (fetched already), a series shown in a pane that is there | None |

- **The application says which data are new,** not the view. `Details` and `CompareChartFeed` give
  the series of such a fetch a `Debut`, a number from `Chart::new_debut()`; the same data in another
  form keep their number. `Chart::unseenDebuts` has the debuts that no view has shown yet. So the
  lines draw in once, where someone looks: a chart that is hidden meanwhile draws them in when it
  shows, and the expanded chart, opened after that or meanwhile, shows them at once.
- **The lines are laid out once.** `LineLayer` clips each line to a share of the plot's width that
  `LineDebuts` animates. The surface computes no frame for it. Each debut has its own run, so a
  compared station that lands leaves the others alone. Data that replace the chart meanwhile draw in
  from their own start. The pointer and the keys work from the first frame.
- **The card** (`CardGrowth`): the content has its final layout at once, and `MapLayout` the card's
  final height, so the map's controls move once. What lags is the card's lower edge. The time axis,
  what stands under the chart and the footer lag with it, drawn above their places. A second change
  during the motion goes on from where the first one is. Nothing lags before a frame has shown the
  card.
- **The picture** (`FadingSnapshot`) is taken as the next frame is drawn, and the change is made
  then: a frame later than the press. If a second change comes before that, the first is made at
  once. The value labels beside the plots are the new ones at once. A picture stands outside the item
  it shows. Inside, it would be drawn into the texture it is read from, which OpenGL shows as nothing
  and Metal as a pink box over the plots.
- Images and exports do not animate: `ChartPainter` draws the content, not the view.
- Tests: `tests/app/test_details_chart.cpp`, `test_compare_chart_feed.cpp` ("[debut]": what is new and
  what is not), `tests/ui/test_chart_motion.cpp` and, for the pictures, GUI
  `test_chart_motion_pixels.cpp`, on a clock of their own (`mov/test/manual_animation.hpp`).
  `Tokens.motion` starts off, so nothing moves in the others. `motion-*.png` show the steps.

**The Range field** gives dates only and is at most 212 px wide: Parameter (at least 120), Datum
(132) and the gaps leave no more of the bar's 480. With times it would take about 264. The rest is
in GD §4.7.

### 7.2 The expanded chart (D58)

`ExpandedChart.qml` is a `DialogFrame` (a `ModalHost` with the drawn header) over the window, inside
`space6` margins. It shows the same `Chart` on its `expanded` surface, so the window and what is
hidden carry both ways. The panel's surface is inactive meanwhile, and its `ChartView` is `paused`.
The layout is A2's (§0.4).

- **Header:** the glyph, the title ("Pensacola · Water level"), a line with the provider, the ID and
  the unit, and Close. Left of Close, in `DialogFrame.headerControls`, stand two `SegmentedControl`s
  and Export (the dialog of §7.4, on this chart). The first is Overlay | Stacked, in compare only:
  `ChartSurface::stacked`, which the chart keeps while the app runs. The second is Chart | Table.
  Overlay | Stacked has no meaning for the table, so it is hidden while that shows.
- **Export opens over it,** and the expanded chart stays open beneath, as it was: the window, the
  boxes and the keyboard's crosshair. Escape or Cancel closes the export dialog alone and gives the
  focus back to the button; so does Export…, before it asks for a file. If the chart goes meanwhile,
  the expanded chart closes under the export dialog, which keeps the focus and later gives it to
  the map.
- **Legend column** (`ChartLegend`, 272 wide): each series, or in compare each member, with a
  check box for its visibility (through `Chart`, which in compare passes it on to the set: §6.3),
  its swatch or letter, its label and the value at the crosshair. The column's head gives the
  crosshair's time, and its foot says what the pointer and the keys do. There is no `ReadoutCard`
  here, so nothing covers a line. A flag on the time axis repeats the time under the crosshair. The
  flag hides the labels it touches and moves none, so they do not jump as it passes.
- **Panes** share the height. When the first pane is followed by others, it gets two parts and each
  other one part (drawn: 300 and 150); stacked panes are equal. Each plot is at least 120
  high, and each pane has its title row, the first one too. The zoom pill stands in the first one's
  row, so "Now" keeps its usual place at the top of the plot while zoomed.
- **More panes than fit** scroll over the time axis, which stays, as do the pill, the focus ring and
  the overview: three panes in the smallest window (960 × 600), four in one of 1280 × 800. They
  scroll by a drag up or down, by ↑ and ↓, and by the wheel beside the plots. Over the plots the
  wheel zooms, with Ctrl or without.
- **Overview** (`OverviewBrush`, `Tokens.overviewHeight`, 64), only here (Q18): the whole span, drawn
  by a `LineLayer` with `overview: true`.
  - The window is a band with an accent border of 2 and handles of 8 × 26. Dragging the band pans,
    dragging a handle moves that end, and a press outside the band centers the window there and
    holds on. A handle's target is 24 px wide. A band shorter than its handles is panned by a press
    beside it. A finger does all of this too. The chart's keys move the same window, and so do the
    table's zoom keys (§7.5).
  - It moves the window by times: `Chart::panStartTo`, `setWindowStart` and `setWindowEnd`. Steps
    (`panBy`) would drift, since the band is up to a frame behind the hand and stops at the span's
    ends while the hand goes on.
  - The dates under it are the ticks of the whole span that name a day or more
    (`ChartSurface::overviewDates`). They are there also with every series hidden. A pan draws
    nothing of the overview anew, unless it changes the overview's width: while zoomed, a wider
    value label can widen the gutter.
- **Opening:** the Expand button, or Enter on the card's chart (`CardChart`), the station's or the
  comparison's, whichever the card shows. The chart has the focus at once, with
  its ring if the keyboard opened it. Opening stops a motion of the panel's chart, since the two
  share one window. The body is made when the dialog opens and goes when it closes.
- **Escape** closes one thing at a time: the export dialog, when it is open over this one; then the
  keyboard's crosshair, wherever the focus is in the dialog; then the dialog. The pointer's
  crosshair does not count, and the table is no step of its own.
- **Closing** gives the focus back to the button or the chart it was opened from, as `ModalHost` does.
  The dialog also closes by itself, when its chart goes: for a fetch (another range, parameter or
  datum), when the station is deselected, and when a refresh of the catalog no longer lists it. What
  opened it is then hidden or disabled, and the map has the focus (`ModalHost.focusFallback`).
- **No crosshair carries over,** either way: a surface that goes inactive drops its own (§6.1).
- **One `ChartView`.** `ExpandedChart` copies none of its wiring (focus, keys, announcements, gutter,
  label room, scrolling). What differs from the panel is an input, at first as the panel wants it:
  `headingOutside`, `readoutOutside`, `wheelZooms`, `sharedHeight`, `hasOverview` and `paused`.
- **Table view** (`ChartTable.qml` over `app::ChartTableModel`), chosen by Chart | Table
  in the header; the dialog always opens on the chart. The window's samples: a column per shown
  series, a row per time that any of them has a sample at.
  - The rows' times are the union of the series' (`core::merged_times`), made on the pool, one merge
    at a time. When only the window has moved on meanwhile, the result is shown all the same, though
    it is for the window of a moment ago. The next merge then starts for the chart as it is now, so
    the rows follow a hand that is faster than a merge. A result for other series than those shown
    now is dropped. Other content empties the table at once. A merge that fails leaves no rows, and
    the table says so.
  - A cell is found by a search when its row shows: there is no dense table. Another window adds or
    removes rows at the end and changes the others, with no model reset. A row has a cell for each
    column, not for each new value. So the delegates stay. No delegates are kept out of view, since
    each of them would follow every move too.
  - A move of the brush costs the GUI thread 8 to 10 ms with three series and 11 to 16 with six, the
    hidden chart's drawing of 1 to 4 ms included (medians in Release over five years of 6-minute
    data, 18 rows in view, on a shared host; 18 to 20 and 25 to 32 with model resets). What is left
    is the layout of the texts: a scroll by as many rows costs as much.
  - Rows stand evenly to 2.4 million of them (2^26 px, where the scene graph's 32-bit floats round
    to 8 px), four and a half years of one-minute data; past that they are up to 8 px off (§12).
  - A cell has the sample of just that time: a value, "Missing" or "Dry", or "—" for none. So the
    Missing rows that a line runs across are seen here, unlike in the readout. A Missing sample
    after now is "—", as there.
  - **The digits are the series' own** (`view::ShownSeries::notation`), whatever the window and the
    boxes are: the table is there to show the values, the readout and the axis to compare them. A
    series has as many decimals as the longest of its fetched values, so a gage height of 12.34 ft
    reads "12.34" in a flood too. In another unit it has the fewest decimals that keep steps of that
    last decimal apart (`view::scaled`: 0.01 ft is 0.003 m, three decimals), not the digits that the
    multiplication makes. A file's values, which a model computed and may store with nine decimals,
    have no more than their unit's display precision (`view::file_digits`, `view::display_decimals`:
    three for m, two for ft, m/s and °C, one for hPa; three for a unit nobody states), unless the
    whole series spans too little for them: 1.934930585 m reads "1.935". A residual has the decimals of the finer of its pair. A value without a
    last digit (a third) was computed, and is written as finely as on an axis over the whole series.
    The exported file has every value in full.
  - A time has its year when the chart's whole span needs one, as in the readout.
  - The table is one tab stop. ↑ ↓, Page Up, Page Down, Home and End move the current row, which is
    read out politely when the key has rested for 150 ms. +, − and 0 zoom the window as the chart's
    keys do (`ZoomKeys`), about its middle, and the new window is announced. The table has the
    chart's description. Page Up, Page Down, Home and End move through the list here, so only the
    pointer pans the overview's band.
  - The reader keeps their place when the rows change, by a box, a pan, a zoom or other content: the
    current row and the first one in view are each the first at or after the old time, or the last
    row when all are before it.
  - Columns are 144 wide, less when they do not fit, and at least 112; only then ← → scroll them, and
    the hint in the legend's foot says so. The scroll indicator has a strip of its own.
  - The `ChartView` stays under the table, transparent and disabled. It is neither invisible nor
    `paused`, because its surface would then go inactive. The legend and the overview show what that
    surface has drawn last, and stand where it says. So the legend's boxes still choose the columns,
    and the brush still moves the window. The crosshair goes as the table comes.

### 7.3 Compare panel and map

- **Panel.**
  - **The switch (N2)** is a checkable `IconButton` "Compare" in the card's header, left of
    Export, with the member count as its badge. It costs no row in either mode. It is there
    with an empty set too, so Compare can be found: Compare mode then shows the selected station
    as the candidate row, with Add. That is Details' "Add to compare".
    - It fits. The header's row is 480 px: the 40 px badge, 12, the title, 12, and six buttons of
      34. The title keeps 212 px; the ID and position line needs about 200. A longer station
      name elides and has a tooltip.
    - Checked, the button's tooltip reads "Back to <station>", or "Leave compare" when no station is
      selected. The star hides in Compare mode.
  - **Remove all (D152)** is an `IconButton` in the star's place, `compareClearButton`: "Remove all
    5 stations from compare". It shows from two stations on. At one the row's cross does the same,
    and at none there is nothing to remove. It is the leftmost, so the others do not move when it
    comes or goes, and the row stays at six buttons. It asks nothing, and has no shortcut and no
    menu command. The expanded chart does not have it.
    - The rows go at once, without their fade.
    - The emptied card has, in the list's place over the hint, "5 stations removed from compare" and
      Undo (`compareCleared`), for as long as `CompareUndo` offers it (§6.3), also after the card
      was closed and opened again. It is no toast, which leaves after 6 s.
    - The focus goes to Undo, and from there to the list's current row, with its ring when the
      keyboard pressed the button.
  - **Refresh (D158)** is the button of `docs/gui-design.md` §4.7, for all stations at once. Each line
    stays until its newer one is here. The rows say how far each is, in place of the source and the
    datum, with Cancel, beside the peak of the line that is drawn, and the footer "Refreshing 3
    stations". A row that got nothing keeps its line, its note says "Not refreshed: …", and Retry asks
    for that station alone. The footer counts such rows, also those cancelled: "1 of 3 stations not
    refreshed", without the green check. Refresh is off
    while anything is on its way.
    - A `Station | Compare 3` segmented control is 216 px. It fits in the bar only when Parameter
      and Datum are gone, that is in Compare mode, so Station mode would have no way in.
  - **In Compare mode** the header reads "Compare · 3 of 6 stations", the measure or quantity, and
    the members' names. The pinned bar has the measure (`SegmentedControl`: Observed, Predicted,
    Residual) and Range, the set's; Parameter and Datum belong to one station (Q33). The measure
    has at least 480 − 8 − 212 = 260 px, 86 a segment.
  - Below come the member list, the candidate row, and `ChartView` on `CompareChartFeed`'s chart
    (Overlay, at most 3 panes).
  - At 5 and 6 members the rows become two-column chips (GM-A4). A chip has two lines, where the
    drawing has one: the name, and under it the peak or the reason. The chip is 230 px wide, and
    beside the letter, the eye and the cross a single line would not hold both. Cancel, Retry and
    "Show its days" are one icon button there.
  - Three or four members stay rows, also where the card has to scroll (960 × 600). A row takes
    42 px and a line of chips 50, so chips would save 34 px with three members and 76 with four,
    and cost the datum, the interval and the peak's time.
  - While no line is drawn the chart's place says why: "Loading the stations' data", or "None of
    these stations has a line to draw".
  - Expand is for the chart that the card shows, and is disabled while Compare has no line. Export
    is enabled when either chart is there: the dialog asks for the scope (§7.4), and starts with
    Compare's in Compare mode.
- **Opening and closing** (PROVISIONAL: the owner has not seen this yet).
  - A selection opens the card, as in Station mode. In Compare mode the card stays open when the
    selection clears: it shows the set, which does not need one.
  - Close leaves Compare mode and closes the card. The set stays, and its count is on the header's
    Compare button when the card opens again. The command "Compare stations", in the menu while the
    set has members, leads back without a selection.
  - Opening a member's Details selects the station first (as `Reveal::fly_to`), then ends the mode.
    The candidate's Details button only ends the mode: its station is the selected one.
- **Rows.**
  - Each row has a letter badge, the name, provider · datum · interval, the peak value and
    time, a state (loading, failure with Retry, "Sits out: no predictions"), show/hide and
    remove. The peak is the highest value in the set's range, or of residuals the largest; a direction has
    none (`core::is_direction`). Its value
    and its time are written as on a stat tile (GD §4.7).
  - A file's station without a value in the range says "No values in this range", with its own
    days, and has "Show its days", which sets the range to them, for all stations. That range is at
    most the last 365 of those days, because the other stations are asked for it too (PROVISIONAL,
    §6.3).
  - A line that is not what the measure says, or that ends early, has a note: "Predicted only",
    "No data after today".
  - Red is for a failure only. A provider that went silent has the warning icon in gray, and a
    cancelled station the info icon. Details has the same rule (`severity_of`,
    `mov/app/data_state.hpp`).
  - When the units change, the rows follow one after another, as each one's data are converted.
  - The list is one tab stop: ↑ ↓ move (← → too in two columns), Home and End, Space shows or
    hides, Delete or Backspace removes, Enter highlights the line, Ctrl+Enter opens the member's
    Details. Tab goes on to the current row's Retry, Cancel or "Show its days"; when that button
    goes, the row has the focus. The keys are in the list's accessible description and in Help's
    shortcuts.
  - By hand: a click highlights, a double click opens the Details and leaves the highlight as it
    was. The row's tooltip says both; a chip that has a reason in place of the peak says all of it
    there. The eye and the cross are for the pointer only. A screen reader has the row's toggle
    action (shows or hides) and its press action (highlights); the user removes a station with
    Delete.
  - A highlighted station's row has the accent's background and its color's outline, and its line
    is 3.5 px wide and over the others, which stay as they are.
  - A row is named like "B, Shell Beach LA, NOAA CO-OPS, MLLW, peak 1.06 m at Sep 11 19:00,
    shown".
- **Candidate row.** Dashed, with the hollow letter it would take and Add and Details buttons.
  At 6 members Add is disabled with the reason, announced.
- **Letters at the lines' ends** (`LetterColumn.qml`). Members often end
  at nearly the same value, so the letters would lie on each other. Compare panes keep 24 px free at
  the right for a column of 15 px letter discs.
  - Each letter wants the height at which its line ends. That is the height of the last value in the
    window, or, where the line runs on to a value past the window, the line's height at the window's
    end. `view::spread_labels` moves the letters apart to 17 px (less if the pane is too short for
    all, never under 15), and moves them as little as it can (least squares). It keeps their order
    and keeps them inside the pane. Equal heights go in slot order, so two letters never swap back
    and forth. A pane too short even for discs that touch (90 px for six) has no letters; the
    panel's lowest pane is 96.
  - A thin leader in the slot color joins the line's end to its disc. A line that ends more than
    24 px before the right edge gets no leader, only its disc.
  - The pane is scaled to the values in the window, so a line that runs on past the window can leave
    the pane before its right edge. Its leader then begins at the pane's edge. A line can also end
    more than a disc outside the pane, as one does that crosses the window wholly outside. It has
    its disc at the edge where the line went, and no leader.
  - A hidden member has no letter, nor has one of which nothing is seen in the window. A line that
    crosses the window between two values is seen, and has its letter.
  - `app::line_letters` makes them from a `Drawing`, and `ChartSurface::letters`
    (`LetterListModel`: `pane`, `seriesColor`, `discY`, `leaderShown`, `leaderX`, `leaderY`)
    changes with the drawing. The plot's width that QML gives leaves the column out, so the discs
    stand from the plot's right edge on. `Tokens` has the sizes of `mov/view/letter_column.hpp`
    (`letterDiscSize`, `letterColumnWidth`), and a test holds the two equal.
- **Map.**
  - `MapPointer::tapAt(point, modifiers)`: with Shift it toggles membership and selects nothing,
    else it selects.
  - **Marks.** `MapMarks::compared` is one GeoJSON source with a point for each member, which has
    its `letter`, `highlighted` and `level` (`view::compare_feature`). Every member is marked,
    because the mark says that the station is in the set. A member whose row, network or project
    layer is hidden has its mark too, then round an empty place. A member that no catalog holds has
    no mark until one does.
  - Each has a 3 px ring in the slot color and a letter sprite (a `GlyphSprite` for each slot and
    theme): a 15 px disc like those at the lines' ends, at every zoom. The style names the images of
    both themes from the start, and a theme switch shows the other six, which are ready by then. An
    earlier version had one image for a letter and replaced it under its name. In a pixel test on a
    busy machine a letter once stayed in the other theme's colors. That could not be made to happen
    again; the likely cause and the rule that follows are at `GlyphSprite`. An image that comes late
    changes nothing by itself: a tile laid out without the image shows it only when the layer's
    layout changes too. The letters' layout does change, since a letter has size 0 until its sprite
    is written.
  - **Members at one place** (nearer than about 170 m; 8735180 and DILA1 at Dauphin Island share a
    position) would hide each other's letters. `view::letter_levels` gives each a level, and the
    letters stand in a column, each a disc above the one before. The column goes upward, because the
    station's label is at the right. The members' rings lie on each other, the highlighted one's on
    top.
  - **A letter is a target** for its station, and comes before any marker (`view::pick_letter`),
    since it often lies on a neighbor's marker. The letter's place comes from
    `mov/view/compare_mark.hpp`, for the style and the pointer alike. So a click on the letter of a
    member whose marker is hidden selects it, and one inside its ring does not.
  - **On any basemap.** The ring lies on a halo of `Tokens.markerStroke`, 1 px beyond it and through
    the gap to the marker, and the letter's disc has an outline of it. Each slot color has 3:1 on
    `markerStroke` in both themes (`test_tokens`). So a mark does not depend on the map under it: it
    works with the dark theme's colors on the Color map. Over satellite imagery the marks have the light
    theme's colors in both themes, as every mark does there (`docs/gui-design.md` §5.2). High
    contrast changes nothing here, as it changes no ring on the map.
  - **Several marks on one station**, from the marker outward: the member's ring; the hover's or
    the selection's, which starts 2 px from the marker on a station that is no member, and 6 px
    on one that is (round a gauge; the marks of a smaller marker start at the same radius, with the
    map between); the letter over all of them, at the top right. So a member looks the same whether
    or not it is selected. A favorite has no mark on the map.
  - **The highlighted member's ring** is filled: it starts at the marker and ends where the others
    do. Its halo and ring lie over the other members', and its letter over theirs, in layers of
    their own: the order of a source's points holds within one map tile only. Letters lie over every
    ring, so a neighbor's letter can cover a part of the filled one. `MapMarks` and `MapPointer` ask
    the set which member is highlighted (`CompareSet::highlighted()`, §6.3).
- **Search.** Shift+Enter adds the current row (`StationSearch::addToCompare(row)`), and the list
  stays open for the next one.
- **Announcements** (all from `CompareAnnouncer`): "Pilots Station East added to compare as E";
  "Pilots Station East removed from compare"; "Compare holds 6 stations", each time a station is
  refused. A fetch that failed is announced by itself. The stations that loaded are announced
  together, once none is on its way any more: "6 of 6 stations loaded", or after a refresh that some
  did not get, "1 of 6 stations not refreshed". Six messages in a row would
  each cut off the one before. A removed layer is one message that names the layer, since its
  stations have no name by then. "Remove all" is one message, "5 stations removed from compare", and
  its Undo another, "5 stations back in compare".

### 7.4 Export dialog

There are two dialogs: `ExportDialog.qml` (a `DialogFrame`), and `ExportFileDialog.qml`, the save
dialog. The Shell holds the first. It opens from the button in Details, from the expanded chart's
button (§7.2) and from the Export command (brand menu, macOS menu bar). `Shell.exportOffered`
enables all three: Details or the comparison has a chart, or an export is under way. The save dialog
is in `Main.qml`, as Add data's file chooser is: `Shell.saveFileRequested(file, nameFilter)` asks
for it. While it is open (`FileSaver::pending`) the command is disabled and the button opens
nothing.

The dialog offers:
- **what** (selected station or comparison: the scope), while a station is selected and the set has
  members. The dialog opens on what the card shows, so Export pressed in a station's card means the
  station. It stays there until the user chooses the other scope: data that land or fail never
  change it. A scope without a chart says why each format is refused ("The station's data are still
  loading.");
- **format** (CSV, IMEDS, station netCDF, PNG, PDF), a `ChoiceList` (GD §6.4) with a line on what
  each holds. A refused format is disabled, with `Export::refusal()`'s words in place of that line;
- **series** (shown or all; for a comparison "As shown" and "Everything fetched", which has the hidden
  stations too) and **time range** (whole chart or visible window), kept for the next
  export while the app runs. An image is always of the shown series in the visible window. While an
  image format is chosen, both choices show that and are disabled. The format's line in the list
  says so too, and which layout the image has (overlaid or stacked).

Under the formats, below "Not in this file:", stand the compared stations that a file of the chosen
format would not have, each with the reason (`Export::leftOut()`). They do not refuse the format
unless no station is left. Those with predictions for observations have a line of their own,
"Predicted, not observed: A Pensacola" (`Export::standIns()`). For a screen reader the first list is
a group. Changes to both are announced politely, and both are in the description of Export.

The series that a file has with the user's changes are listed under "In this file with your
changes:" ("Water level: raised 0.12 m", `Export::altered()`).
The computed series that a data file leaves out stand in the same list ("Wind speed: computed from
its components", `Export::computed()`), for a single station too, and are announced and described
like the others.

The formats are asked again when the dialog opens, when a choice changes, and while it is open when
`Export::sourceChanged` names its scope. While the user's format is refused, the first possible data
format stands in for it, and the user's comes back when it fits again. So the list does not rest on
a disabled row, which the keyboard could not leave. An image format never stands in. It would lock
the time range, and with no data in the visible window the range is the way out. For the same reason
an image format that is itself refused locks nothing.

The Export button calls `Export::propose()`, closes the dialog, and asks for the save dialog on the
proposed file, with the format's name filter. When the save dialog is accepted it calls `saveTo()`,
when it is dismissed `dropProposal()`. Then the toast takes over (§6.4). Opened while a file is
written, the dialog shows a bar and Cancel export (`FileSaver::cancel()`), and Export is disabled.
Closing it cancels nothing.

**Its height.** At 960 × 600 the dialog may be 552 px high (a `ModalHost` keeps 24 px at each edge).
It is 506 px with IMEDS refused in two lines, and 552 with the row of an export under way. To fit,
series and range share a line, which makes the dialog 562 px wide, and 700 with a comparison's
longer labels. With more in it (the scope's row, the stations left out, more refusals) it scrolls.
The choices are a `Flickable` with a `ScrollMark` (GD §6.4) that follows the keyboard's focus, and
the export under way stays in view below them.

**The name in the overwrite question.** `ExportFileDialog` sets no `defaultSuffix`, only the name
filter. With a `defaultSuffix`, `QtQuick.Dialogs` adds the suffix after the dialog has closed.
Wherever the dialog asks about the name as typed, a user who types "water" would then replace
`water.csv` without a question. By dialog (Qt 6.11.3):

| Dialog | Without a suffix in the name typed | Known from |
|---|---|---|
| Qt's own | asks about, and writes, the name as typed | a test (`test_export_dialog.cpp`, `[save]`) |
| GTK's and the desktop portal's (Linux) | the same | Qt's source: neither helper adds a suffix |
| macOS | the filter's suffix is added, then the question | Qt's source; not run |
| Windows | the filter's suffix is added, then the question | Qt's source; not run |

Qt's own dialog leaves its name field empty for a proposed file that does not exist yet; Save still
writes the proposed name.

**To try on a Mac** (and steps 1 to 3 on Windows):
1. Open a station, Export (the button in Details), CSV, Export… The save panel opens in Documents
   with a name such as `noaa_coops-8729840-20261219-20261222.csv`. Save it.
2. Export again, type `water` without a suffix, and Save. The file must be `water.csv`.
3. Export again, type `water` again. The panel must ask whether to replace `water.csv`, by that
   name; Cancel must leave the file as it is. Repeat steps 2 and 3 with IMEDS and station netCDF.
4. For Documents, Desktop, Downloads, an iCloud Drive folder and a USB drive: export there. The app
   writes a hidden temporary file beside the chosen one and renames it. Note whether macOS asks for
   access to the folder, whether the export works after Allow, and what the toast says after
   Don't Allow. `tccutil reset All <bundle id>` makes macOS ask again.
5. While the save panel is open, File > Export… in the menu bar must be disabled. While one of our
   dialogs is open (Settings, Export, the question before a quit), every entry must be but Quit.
6. Dismiss the save panel with Cancel: the focus must be back on the button in Details (Space opens
   the dialog again).
7. Export a year of a gauge as PDF and as PNG. Open the PDF in Preview: one page, Letter or A4 as
   the system's region has it; a search finds "NOAA"; it prints. Note whether the window
   pauses to be seen as the file is saved. The PNG must open at 960 points' width.

**To try on a Mac: quitting while an export is saved** (D129). Each needs an export that takes some
seconds: a year of a gauge with several series as station netCDF, to a slow USB drive if need be.
1. Quit in each way while "Exporting…" shows: the window's red button, Quit in the brand menu,
   Command+Q, Quit in the application menu, Quit in the Dock icon's menu. Each time the question
   must open in the window and the application stay; Escape and Keep saving close it, and the file is
   written.
2. The same with the window minimized (Command+Q and the Dock): the window must come back.
3. Quit in the question: the application ends, and a file of that name from before is unchanged.
4. Leave the question open until the export is done: the application quits, and the file is there.
   The same with IMEDS: it stays, and the toast says what the file does not hold.
5. Log out, and once restart, while an export runs: no question, the log out goes through, and the
   old file is unchanged. With the export done, a log out works as before.
6. Log out with unsaved changes, once also with the window minimized: the window comes up with "Save the
   changes?", and macOS says that the application interrupted the log out.
   - Cancel: the application stays, with the changes.
   - Save: it saves and quits; the next log out goes through, and the file opens afterwards.
   - Don't save: it quits at once.
   With an export running too, the question says that it will be cancelled; after Cancel it goes on.
7. Save a session to a slow USB drive and log out while "Saving…" shows: the application quits once the
   file is there without a question, and it opens afterwards.
8. Each of steps 1 to 3 with unsaved changes in the session and no export: the question is "Save the
   changes?". Save saves and then quits.
9. The File menu of the menu bar: Command+N, O, S and Shift+S each work once, Open recent opens as a
   submenu with the last sessions, and its entries are disabled while a dialog is open.
10. Look in the log (Console, or start the application from a terminal) for "quit event with the
   unknown reason", above all after the Dock's Quit, and send the code: with an
   export alone it asked, and if it was a log out it should not have.

### 7.5 Keyboard, accessibility, tokens

**Keys.** A pane column is one tab stop, with the focus ring on its frame:
- ← → move the crosshair one stop, a sample of the primary series and past its end of the others
  (§5.7); Shift ← → one tick step;
- + and = zoom in about the crosshair, else the center; − zooms out; 0 resets to the fetched
  range;
- Page Up and Page Down pan by half the window; Home and End go to the span's ends;
- Enter in the panel opens the expanded chart; there ↑ and ↓ scroll panes that do not fit (§7.2);
- Escape clears the keyboard's crosshair. When there is none the chart leaves the key to others; a
  crosshair of the pointer does not count, and stays.

`ChartKeys` is the one place that knows these keys (the ones that zoom are its `ZoomKeys`, which the
table has too). Two are elsewhere: Enter in `DetailsPanel`, and Escape in `ExpandedChart`, where it
works wherever the focus is. The Keyboard shortcuts dialog lists the chart's keys and the table's
(§7.2); the table's hint names its own too. A zoom key makes the window half or twice as wide, the
step of the map's. The zoom pill is a button for the pointer and for screen readers but no tab stop,
since 0 does the same. A press on the plots focuses the chart without the ring, as on the map.

**Accessibility.**
- The pane column is `Accessible.Chart`, named "<title> chart, <station or set>", in the panel and in
  the expanded chart.
- It is described by `Chart::description`: the series (and the hidden ones), the window in
  the zone, and each shown series' range in it ("Observed from -0.12 m to 1.25 m"). These are
  `chart_facts` worded in `app`.
- While the chart has the focus, what a key did is announced politely once the keyboard has rested
  for 150 ms (`ChartSurface::announce_time`). After a move of the crosshair that is the readout
  ("Sep 11 19:00 CDT: Observed 1.25 m, Predicted 0.98 m"). After a key that moved the window it is
  the window, with its years and zone. A held key is announced at its first step, because the
  keyboard waits longer than 150 ms before it repeats, and again where it ends. The pointer
  announces nothing.
- Every text is a `TextLabel` or `NumberLabel` (S10: house text components only, plain text,
  gated), value labels included. The harness's plain-text check walks the chart.
- The Table view (§7.2) is the readable alternative to the lines: a list, each row named by its
  time and every shown series' value.

**Tokens** (`Tokens.qml`; values from A2, §0.4):

| Token | Light / dark | High contrast |
|---|---|---|
| `chartLineWidth`, `chartSecondaryLineWidth` | 2, 1.5 | 3, 2.5 |
| `crosshairWidth` | 1 (`textTertiary`) | 2 |
| `lineDashes`, by `view::LinePattern`: solid, short dashes, long dashes, dotted | [], [4, 3], [10, 3], [1, 2] | the same |
| `chartPointSize` | 4 | 5 |
| `nowLineWidth` | 1 (`textSecondary`) | 2 |
| `crosshairDotSize` | 9, with a 1 px rim in `surfaceSolid` | 9 |
| `chartPillInset`, `chartPillHeight`, `chartPillRoom`, `chartNowRoom` | 2, 26, 34, 16 | |
| `glideTimeConstant`, `handRestTime` (ms; the map's too) | 80, 60 | |
| `letterDiscSize`, `readoutLabelMaxWidth` | 15, 160 | |
| `letterColumnWidth`, `letterLeaderWidth` | 24, 1 | 24, 2 |
| `chartHighlightLineWidth` | 3.5 | 5 |
| `memberDiscSize`, `compactButtonWidth` | 22, 26 | |
| `chartHeight`, `chartLowHeight`, `chartPaneHeight`, `overviewHeight` | 140, 64, 96, 64 | |
| `chartPaneTitleHeight`, `chartAxisHeight` | 34, 22 | |
| `chartValueSpacing`, `chartLabelGap`, `chartZoneMaxWidth` | 24, 8, 64 | |
| `chartRuleWidth`, `chartTickLength` | 1, 4 | |
| `swatchBars`, `swatchBarWidths`, by pattern; `swatchGap`, `swatchHeight` | 1, 2, 2, 6; 12, 5, 10, 2; 2, 3 | |
| `lineSampleWidth` (the line in the menu) | 56 | |
| `brushHandleWidth`, `brushHandleHeight`, `brushBorderWidth` | 8, 26, 2 | 8, 26, 3 |
| `overviewShadeOpacity` (of `surfaceSolid`, beside the band) | 0.62 | |
| `legendWidth`, `chartSharedPaneMinHeight` | 272, 120 | |
| `compareSlots` | pink, ochre, violet, teal, orange, green; `projectPalette` begins with them | |
| `compareSlotText` | the letter on a slot: `surfaceSolid` (white / #1b1e24) | |
| `gridLine` | #dde1e7 / #30353f | `axisLine` |

`Tokens.palette(dark, highContrast)` returns the chart colors for an explicit theme. The
painter uses it, so PDF's light colors come from the same source as the screen's.

A series' color goes from C++ to QML as one value, `app::ChartColor` (QML's `chartColor`). It says
whose color it is: that of the series' own part in Details, or that of its station in compare, with
the station's letter. Every role and property that holds one is named `seriesColor`, and
`Tokens.seriesColor(series)` alone turns it into a color, as `ChartPainter` does for an image. A
third kind is one more alternative of `ChartColor::Kind`; the compiler or `test_tokens.cpp` then
names each place without its case.

The contrast test (`tests/ui/test_tokens.cpp`) holds every line color to 3:1 against
`surfaceSolid` (SC 1.4.11), in both themes and in high contrast. A series color that failed
had its OKLab lightness moved until it passed, by D96's rule (Q5): the light
`predicted` and the light amber of `seriesColors`. Axis
labels, pane units and the zone's name are `textSecondary`, which has 4.5:1; pane titles are
`textPrimary`.

The compare slots use the tokens, not GM's hues: none of them is the CO-OPS blue. As lines they have
at least 5.1:1 on the light card and 5.5:1 on the dark one. The letter on its disc has the same
contrast, since the letter is in the card's color. The letter beside every line (legend, readout,
line end) says which station it is, as GM proposed (Q6).

---

## 8. Testing

| Tier | What | Label |
|---|---|---|
| `core` | `axis_quantity` and `comparable_across_stations` tables; residual unchanged | every preset; 90 % gate |
| `view`: kernel | `MinMaxIndex` against brute force (ties, block edges); `ColumnGrid` absolute edges, pan stability (same edges after a pan by whole columns), negative times, extreme spans, `Columns` bounds (`STATIC_REQUIRE`); `PlotSeries` packing, runs, the local gap rule across a cadence change; Missing samples as an interval (41002's waves; 07374000's four changes) and as an outage; `joined_before` against `polyline_end`; `decimate` against `core::summarize` over the grid's edges; join property (every drawn gap ≥ `q`, every joined one < `q`); cap property (only gaps wider than the 256th widest drawn); the window's ends inside a run, a joined and a drawn gap; the same points in every shared column after a pan by any time; point and polyline bounds on the adversaries; markers | every preset; 90 % gate |
| `view`: axes, ticks | `Viewport` anchor under zoom, clamps, `min(minimum, span)`, factors 1e±300, NaN, 0, zero-width span, `clamped_into`; `ZoneOffsets::make` errors; `time_ticks` over hand-made tables for UTC, America/Chicago (both transitions), America/Santiago (midnight skipped), Australia/Lord_Howe (30-minute DST), Asia/Kathmandu (+05:45), Africa/Monrovia (−0:44:30), Pacific/Apia 2011 (a skipped day), a zone with no transitions, a 146-year window, every step, absolute anchoring under a pan, no two ticks closer than their kind of label needs, the drawings' five windows, the tick bound; `value_ticks` steps, 5e15 ± 1, 1e-300, ±1e308, the notation (`value_notation`); `autoscale` all-Missing and flat; `nearest_time` ties, and a Missing sample between two values reading Missing; `CursorPath` over an unbroken line, a broken one and several series; `with_headroom` (±1e308, fraction 0 and past 0.5); `spread_labels` (six equal values, a 96 px pane, order kept, smallest moves against brute force); `center_for`; `axis_key` table (STND at two stations, unset units), and against each of `io::assemble`'s conflicts; the laws of `axis_groups` and `member_panes` over every short sequence; `shown_groups` with the first series hidden; `chart_facts`; `digits_of` over decimals, floats and computed values, `scaled` per unit, `notation_of` | every preset; 90 % gate |
| `view`: compare, export | `as_member`, `station_of`, `start_member`, `relist_member` and `adopt_member` over every choice; `member_series` per measure and `SitsOut`; `plan_export` for each problem, and the pinned order (a request with two problems reports the first); over every set of up to three members, refused exactly when `io::assemble`, the writer or the CSV's precondition would, else the same table, sample by sample; compare tables grouped by column key; a mixed-datum compare CSV as whole text, station netCDF and IMEDS samples read back; two stations of one name in IMEDS; two labels of one token; skipped members with their reasons; `file_stem` for every `StationRef` kind and over hostile names; the names' days | every preset; 90 % gate |
| `io` | `assemble` and `in_system`; `DuplicateQuantity`, `QuantityConflict`, `DatumConflict`, `UnitConflict`; multi-table CSV goldens; CLI goldens byte-identical | every preset |
| Fuzz | `fuzz_decimate` (bytes → times, Missing patterns, window, columns: equal to the reference, bounds held); `fuzz_time_ticks` (bytes → `ZoneOffsets::make`, window, width); `fuzz_value_ticks` (bytes → autoscale, value_ticks): no crash, no UB, bounds held; `fuzz_file_stem` (bytes → a project station's id and name): a legal, short, valid UTF-8 name | `fuzz` preset |
| `app` | `zone_offsets` against `QTimeZone` for the zones above, with the abbreviation fallback; `ChartSurface`: `setHover` leaves the `drawingChanged` count alone, n inputs in one turn give one recompute, a re-entrant geometry change is deferred, an inactive surface does nothing; the readout on a Missing, a Dry and an absent sample, on a Missing row inside an unbroken line, and after now; the keyboard past the last observation, into the prediction and back; the now line in and out of the window, and its minute tick; zoom, pan and reset send no request; `ContentPolicy` cases; visibility through `Chart` only; `Details::chart` per state, `Cancelled` restore; `StationFetch`; `CompareSet` slots, cap, refusals, a station that comes back as another member, adopt and relist, a removed layer, all taken out and put back, what each change tells, and the state at each signal; `CompareUndo` what comes back, how long it is offered, a layer removed and a catalog landing meanwhile; `ComparePanel` rows against slots, the model inside its own begin and end, the mode, the candidate; `CompareData` with `FakeTransport` and `ManualTime`: nothing told while the set tells, members independent, a failure isolated, the range resolved once, units refetch nothing, removal cancels (`live_jobs() == 0`), remove and re-add into the same slot mid-derivation (no stale landing), seed from Details (no request sent), seven multi-unit CO-OPS jobs at `max_in_flight` 2 with no spurious Stalled at 120 s, `[stress]` with members added and removed at random, a member removed from its outcome slot; `Export`: every format into scratch directories, each `plan_export` refusal, cancel at every poll of the stop token and while the write is queued (target unchanged, lock released, toast "cancelled"), Export destroyed at every poll (target unchanged, no temp file left), a read-only target, a missing folder, a folder as target, a link, skipped members listed, warnings and `not_durable` worded, the 1 s toast; `ChartTableModel`: rows, digits and years, only the last merge shown, a failed one said | `qt`, every CI OS; 80 % gate |
| QML | `QuickHarness` with the real `LineLayer` (K10): keys of §7.5, focus ring, tab order, the accessibility tree (role Chart, name, description), announcements; gutter width shared across panes and stable under pan; the zoom pill's text and Reset; the pill's wording per case (one day, whole days, two years); the layout and flight cases of §7.1; the header with five buttons and a long name; the Compare button's badge and both ways; Remove all and Undo by hand, by keyboard and by a held key; expanded chart open, Escape twice, focus return; brush drag; compare list keys and names; candidate row; export dialog and its disabled formats; the table (what a row reads, its keys, columns at 960 × 600, the crosshair and the overview under it); plain text over each | `qt` |
| GUI | Xvfb and Mesa, the chart's pixels at ratios of 1, 1.25, 1.5 and 2: a line's color at a sample; the background at a gap wider than a column; a stroke through one narrower; markers; the crosshair pixel; the now line, with no observed pixel after it; no line pixel under the zoom pill or "Now"; dark theme; high-contrast width; residual pane stacked; Overlay and Stacked; compare rings and letters on the map; PNG export decoded (size, a line pixel); PDF export: the plot is paths (no image object in the file), page size by locale, the title's text present; the plain-text check over the chart; screenshots saved for review (D85) | `gui` |
| Bench | `tools/bench/chart_bench` on the application's chart; the stages of a frame, p50 and p95; the adversaries; 6 × 87,600 (a 6-minute year) in overlay and 6 stacked panes; reported, not judged. Its smoke test checks the report's shape | by hand, Release; the smoke test `gui` |

No test asserts a duration. Qt tests turn the loop only through `drive_until`. After a refill, a
test waits for one frame inside `drive_until`, or calls `grabWindow()`, which renders the
new lines; it never sleeps.

---

## 9. Which files, and what waits

A `*` stands for the parts of one name. `mov/view/`, `mov/app/` and `mov/ui/` are the include
folders of `src/view`, `src/app` and `src/ui`.

| Topic | Files | Tests |
|---|---|---|
| Lines: packing, gaps, decimation (§5.1–5.3) | `mov/view/plot_series.hpp`, `time_steps.hpp`, `min_max_index.hpp`, `column_grid.hpp`, `decimate.hpp`, `dash.hpp` | `tests/view/test_plot_series*.cpp`, `test_time_steps*.cpp`, `test_min_max_index.cpp`, `test_column_grid*.cpp`, `test_decimate.cpp`, `test_dash*.cpp`, `fuzz_decimate.cpp`; `bench_chart_kernel.cpp` |
| Window, ticks, value axis (§5.4–5.6) | `mov/view/viewport.hpp`, `zone_offsets.hpp`, `time_ticks.hpp`, `tick_space.hpp`, `tick_label_places.hpp`, `value_axis.hpp`; `mov/app/zone_offsets.hpp` | `tests/view/test_viewport*.cpp`, `test_zone_offsets.cpp`, `test_time_ticks.cpp`, `test_tick_label_places.cpp`, `test_value_axis.cpp`, `fuzz_time_ticks.cpp`, `fuzz_value_ticks.cpp`; `tests/app/test_zone_offsets.cpp` |
| Panes, keyboard stops, facts (§5.6–5.7) | `mov/view/axis_key.hpp`, `cursor_path.hpp`, `chart_facts.hpp`, `chart_span.hpp` | `tests/view/test_axis_key.cpp`, `test_cursor_path.cpp`, `test_chart_facts.cpp`, `test_chart_span.cpp` |
| Chart and surface (§6.1) | `mov/app/chart*.hpp`; `mov/ui/chart/frame_timers.hpp`; `src/ui/qml_types/chart_types.hpp` | `tests/app/test_chart*.cpp`; `tests/ui/test_frame_timers.cpp`, `test_chart_types.cpp` |
| Details feeds it (§6.2) | `mov/app/details.hpp`, `details_chart.hpp`, `displayed.hpp`, `series_list_model.hpp` | `tests/app/test_details.cpp`, `test_details_chart.cpp`, `test_content_policy.cpp` |
| Compare (§6.3) | `mov/view/compare.hpp`; `mov/app/compare*.hpp`, `station_fetch.hpp`, `stall_clock.hpp`, `range_field.hpp` | `tests/view/test_compare.cpp`; `tests/app/test_compare*.cpp`, `test_station_fetch.cpp`, `test_stall_clock.cpp` |
| Export (§6.4) | `mov/view/export.hpp`; `mov/app/export*.hpp`, `netcdf_queue.hpp`, `quit_guard.hpp`, `write_error.hpp`; `mov/ui/session_end.hpp` | `tests/view/test_export*.cpp`, `fuzz_file_stem.cpp`; `tests/app/test_export*.cpp`, `test_compare_export.cpp`, `test_netcdf_queue.cpp`; `tests/ui/test_export_dialog.cpp`, `test_main_window.cpp` (`[quit]`) |
| Images (§6.4) | `mov/app/chart_page.hpp`, `chart_picture.hpp`; `mov/ui/chart/chart_painter.hpp`, `chart_image.hpp` | `tests/app/test_chart_page.cpp`, `test_chart_picture.cpp`; GUI `tests/ui/test_chart_image.cpp` |
| Lines on screen (§3.2) | `src/ui/qml/chart/LineLayer.qml`; `mov/ui/chart/line_feeder.hpp`, `line_geometry.hpp` | `tests/ui/test_line_geometry.cpp`, `test_line_layer.cpp`; GUI `test_line_layer_pixels.cpp` |
| The chart in the card (§7.1, §7.5) | `src/ui/qml/chart/ChartView.qml` and what it holds; `src/ui/qml/design/ChartPalette.qml` | `tests/ui/test_chart_view.cpp`, `test_chart_interaction.cpp`, `test_tokens.cpp`; GUI `test_chart_view_pixels.cpp`, `test_chart_interaction_pixels.cpp` |
| The map beside the card (§7.1) | `src/ui/qml/MapLayout.qml`; `mov/view/camera_view.hpp`; `mov/app/map_camera.hpp` | `tests/view/test_camera_view.cpp`; `tests/ui/test_map_layout.cpp` |
| What moves (§7.1) | `src/ui/qml/chart/LineDebuts.qml`, `FadingSnapshot.qml`; `src/ui/qml/CardGrowth.qml`, `LagsBehind.qml` | `tests/ui/test_chart_motion.cpp`; GUI `test_chart_motion_pixels.cpp` |
| Expanded chart and table (§7.2) | `src/ui/qml/chart/ExpandedChart.qml`, `ChartLegend.qml`, `OverviewBrush.qml`, `ChartTable.qml`; `mov/app/chart_table_model.hpp` | `tests/ui/test_expanded_chart.cpp`, `test_chart_table.cpp`; `tests/app/test_chart_table_model.cpp`; GUI `test_expanded_chart_pixels.cpp` |
| Compare in the card (§7.3) | `src/ui/qml/Compare*.qml`, `chart/LetterColumn.qml`; `mov/view/letter_column.hpp`; `mov/app/chart_letters.hpp` | `tests/ui/test_compare_card.cpp`, `test_chart_compare.cpp`; `tests/view/test_letter_column.cpp`; `tests/app/test_chart_letters.cpp` |
| Compare on the map (§7.3) | `mov/view/compare_mark.hpp`, `compare_feature.hpp`; `mov/app/compared_marks.hpp`, `map_marks.hpp`; `mov/ui/map/station_style.hpp`, `sprite_file.hpp` | `tests/view/test_compare_mark.cpp`; `tests/app/test_map_marks.cpp`; `tests/ui/test_station_map_style.cpp`, `test_glyph_sprite.cpp`; GUI `test_map_layers.cpp` (`[compare-marks]`) |
| Costs (§2.3) | `tools/bench/chart_bench/` | `tests/chart_bench/` |

Two pieces of work wait for GH1's run on real hardware (§11.2), and start only if it calls for them:

- **C-P: decimation on the pool,** if K3's trigger fires (§4). It changes `chart_surface`: one task
  under way, the latest wins, and an old frame shows meanwhile. Its tests are `app`'s.
- **C-R: our own line renderer,** if GH1 fails (D128, §2.5): a `QQuickItem` behind `LineLayer.qml`
  and its feeder. Its tests are the pixel tests and the bench.

---

## 10. Risks

| Risk | Mitigation |
|---|---|
| The controls beside the card crowd the map in a narrow window | they hide where there is no room; `test_map_layout.cpp` at 960 × 600 |
| GH1 fails on a target | §2.5: C-R changes only `LineLayer.qml` and the feeder |
| A platform draws the lines with steps, or a Qt upgrade changes the geometry renderer | the pixel tests (thickness, places, gaps) on each CI OS; the owner's eye in GH1 |
| Many lines for gappy data | the duration join and the cap of 256 per series; 1,536 lines take less than a year of minutes (§2.3) |
| GUI-thread frame too slow on a real machine | for the drawing, K3's measured trigger and C-P; for the dashes, §5.2's rule; the cost hook makes it visible |
| Qt Quick's software renderer draws lines otherwise on macOS or Windows (seen on Linux only) | those chart tests move to the `gui` label there (K10) |
| An outage reads as a neighbor's value | the readout says "Missing" wherever the gap rule breaks the line (K21), with a test; for what that rule draws through (§5.1) it gives the neighbor's value with its time |
| The join approximation hides a real short outage | below one column's duration it shows as a vertical stroke; past the cap of 256 polylines, a gap of up to (n + 1) / 256 columns (10 at 2,560) is a slanted one; what the Missing rule takes for an interval is listed in §5.1; the readout shows the first two, and the Table view all three; Q2 |
| DST and odd offsets in ticks | `view` cases per zone shape (§8), seconds-precision offsets, fuzzed `ZoneOffsets::make` |
| Floating-point edge cases stall the GUI thread | `PlotRange` invariant, ticks by index, `checked_count`, `saturated_int64`, `fuzz_value_ticks` |
| Compare export mislabels datums | K17's grouping, `DatumConflict` in `assemble`, a read-back test |
| An export sticks (lock or toast) after a cancel | K16: a running write ends in a value, a queued one is dropped, a watcher hears both, one end (`finish`), tests at every poll |
| `QPdfWriter` paint time on the GUI thread | the picture on the pool; only the paint on the GUI thread (§6.4); Q25 |
| Packages miss `QtQuick.Shapes` | `--self-test` loads every QML module, `--self-test=render` draws a line; the smoke test runs both |
| Compare is large and touches the fetch | one `StationFetch` for the selection and for each member (§6.3) |
| A compare member queued at the request gate ends `Stalled` | an answer of the host to anyone starts its clock again (§6.3) |
| Compare colors overlap the provider and project colors | letters everywhere (Q6) |
| 6.11.3's `cancelChain` hang (QTBUG-151272) | The hang needs a stage attached to a finished head and then cancelled. `StationFetch` never keeps such a chain (GD §3.4 rule 2). Only review guards it: the `[stress]` tests do not reach that path |

---

## 11. Questions for the owner

### 11.1 Decided

The owner decided all of these on 2026-12-23: Q1 and Q26 as D123, the rest as D124, each as this
page recommended.

| # | Question | Decision |
|---|---|---|
| Q1 | Build on Qt Graphs before GH1's verdict? | Yes (D123); overtaken by D128 |
| Q2 | When does a line break, and how exact is it? | At Dry samples; across Missing samples when the step from value to value is over the station's interval there (by more than a quarter), so a wave height every 30 minutes in 10-minute rows is a line and one Missing 6-minute reading is a gap; and, where no sample lies between two values, at a step over 3 × the local step of all the samples. The interval is that of the sustained stretch (12 like steps or more) the gap lies in, else the shortest of the stretches beside it and the usual interval, the median step between values of the whole series, from 10 steps on (decided 2026-12-24, owner: the station's usual interval, with a minimum number of readings; the numbers are ours, §5.1). A local step is the larger of the 8-step medians either side, each the lower middle of an even count. The two never meet at one pair: a Missing row between two values selects the first. The 3 × break is strict, so a line breaks at three or more absent readings in a row and two consecutive absent rows draw through: 18 min of 6-minute data, 3 h of hourly data. A gap shorter than one column draws as a vertical stroke (an approximation). At most 256 polylines per series, and beyond that only the gaps strictly wider than the 256th widest are drawn, so equal gaps are drawn or joined alike |
| Q3 | Does the plain wheel zoom the panel chart? | No: Ctrl/⌘ + wheel or a pinch zoom; the plain wheel scrolls the panel. In the expanded chart the plain wheel zooms |
| Q4 | Value labels: ours, though D67 gave them to Qt Graphs? | Ours (`NumberLabel` overlay) from the start (K12): one gutter for stacked panes, `QLocale` formatting, plain text, no plot-area shift on pan, and C-R shrinks |
| Q5 | Series colors under 3:1 (light `predicted`, the amber)? | D96's rule extended to line colors: OKLab lightness moved until 3:1; the predicted series also dashed |
| Q6 | Compare slot colors overlap the provider and project hues | Accepted, with letters wherever a color shows; no separate palette |
| Q7 | Compare measures | Observed, Predicted, Residual; a member without the measure stays, dimmed, with the reason; changing the measure fetches nothing |
| Q8 | Mixed quantities and panes | Allowed, each in its own pane; a prediction shares its observed quantity's axis and a gust its wind speed's; STND series of two stations never share one; the panel shows at most 3 panes, the expanded chart all |
| Q9 | Per-member query exceptions | None in Phase 5: a member keeps the choice it had when added (the user's for the selected station, `start_choice` otherwise); range, units and zone are shared |
| Q10 | Undo after removing a member | None after one station's cross; removal is explicit and announced. "Remove all" has Undo in the emptied card, until a station is added (decided 2026-12-27, owner: D152) |
| Q11 | Is the compare set remembered? | For the run only; sessions in Phase 6 |
| Q12 | What does a data export hold? | The shown series over the fetched range in display units (netCDF in canonical units, said in the toast), with a visible-window option; IMEDS only with one series per station and one quantity |
| Q13 | Compare data export | One table per (quantity, unit, datum) key, every member with its own datum; CSV writes the tables into one file, IMEDS only one table (Q29); no union or resampling |
| Q14 | Image themes and page | PNG in the theme as shown, at least 2× pixels; PDF in light colors, landscape, Letter or A4 by locale, with a title block |
| Q15 | Series JSON from the app? | Not offered (the plan lists CSV, IMEDS, netCDF; the CLI has JSON) |
| Q16 | Cross-station statistics (peak lag, peak difference) | Phase 6, with D53's measures |
| Q17 | Table view in v5.0 | Yes, in the expanded chart; first to cut |
| Q18 | Overview brush in the panel? | Expanded chart only |
| Q19 | Show IMEDS' `rows_omitted` (Phase 2 open item 8)? | In the done toast's details, with the other writer warnings |
| Q20 | Manual y range, log axes | Not in Phase 5; y follows the visible window |
| Q21 | A shortcut for Add to compare or Export? | None beyond Shift-click and Shift+Enter in search |
| Q22 | PNG: painted from the chart's picture rather than grabbed from the screen? | Painted by the same painter as the PDF (K13): no pixel-ratio swap, no wait for a frame, identical in both formats; it is not a pixel copy of the screen |
| Q23 | Compare to station netCDF with mixed datums for one quantity | Refused, worded ("station netCDF holds one datum per quantity; export CSV, or compare stations on one datum"); one file per datum is the alternative |
| Q24 | Compare members still loading, failed or sitting out at export | Skipped and listed in the done toast; the export still runs |
| Q25 | PDF paint over 100 ms on the GUI thread | Stay on `QPdfWriter` and report the number; the alternative is QPrinter (PdfFormat, may paint off the GUI thread), which adds QtPrintSupport |
| Q26 | Qt Graphs' size and dependencies in the packages? | Accepted (D123); overtaken by D128, which removes them |
| Q27 | K3's trigger is judged on GH1 hardware: will the owner run the bench with GH1, for its `drawing` stage? | Yes; until then the dev-host numbers are the guide, and decimation stays on the GUI thread unless the dev host already exceeds 2 ms. It does (§2.3), but C-P would leave more than half of that frame on the GUI thread, so GH1 decides (§11.2) |
| Q28 | Start while G13 and G16 are open? | Overtaken by events |
| Q29 | IMEDS of a compare set: an IMEDS file has one datum and unit line, so several tables cannot share one | One table per file; a compare IMEDS export with two datum tokens is refused, worded as Q23 ("IMEDS holds one datum; export CSV, or compare stations on one datum"); one file per datum is the alternative |
| Q30 | At 960 × 600 the chart is scrolled out of Details. What gives way? | The scale bar and the map's controls: the controls have a row of their own at the bottom left, the scale bar stands beside the attribution, and the card runs down to them, 486 px, which shows the chart (§7.1; decision 163) |
| Q31 | Should time spent waiting at the request gate count toward a compare member's stall? | Only while the host is silent: the clock starts again when the host answers anyone, and stands still in a pause the server asked for (a clock that ran in the queue ended one of six buoys and four of seven gauges `Stalled` falsely; §6.3) |
| Q32 | A range that runs past now (D121): how does the chart show it? | A thin "Now" line. Observed and Residual end at the last observation; the residual is never zero or held. An empty residual pane says "No observations yet" (§7.1) |
| Q33 | Which fields does the pinned bar show in Compare mode? | Of the three, Range only, for the whole set; Parameter and Datum come back in Station mode. N3 adds the measure beside it |

### 11.2 Left to measure

Two answers wait for GH1's run on real hardware, by §2.5's list. The owner has agreed to run it
(Q27).

| What | What it settles |
|---|---|
| The GUI thread's part of a frame, the bench's `drawing` stage. On the development host it is over K3's 2 ms (§2.3) | whether C-P is needed (§4) |
| GH1's verdict | whether C-R is needed (§2.5) |

### 11.3 Raised by the drawings

The owner approved these, and the drawings (§7.0) with them, on 2026-12-23 (D125).

| # | Question | Decided |
|---|---|---|
| N1 | When do the map controls move beside the card? | Whenever the card needs the height, not below 780 px. At 1280 × 800 that means for nearly every CO-OPS station; they return when Details closes. Decision 163 replaces this: they never move |
| N2 | How does one enter and leave Compare? | A Compare button with a count in the card's header, always there. The drawing has a "Station, Compare" switch in the bar, which has no room in Station mode |
| N3 | Where does the measure go in Compare? | In the pinned bar beside Range, not in a row of its own as drawn; the chart gains 46 px |
| N4 | What does a custom Range show in the bar? | Dates only; times in the tooltip, the accessible name and the popover |
| N5 | May the readout cover part of the neighboring curve? | Yes, in the panel; the expanded chart has the values in its legend |
| N6 | May the map move after a click on a station? | Only when the card or the controls would cover that station, and by the least needed |
| N7 | Where is "Now" labeled while zoomed? | On the time axis, since the pill has the top of the pane |

Taken over from the drawings: midnight labels in semibold, the zone's name under the value labels,
axis text in `textSecondary`, the dashed Predicted swatch, legend values in place of a readout card
in the expanded chart, and panes there in the ratio 2 to 1. None was rejected; the zone's name is
`textSecondary`, not the paler tone drawn.

### 11.4 Provisional

Decided by the main session under D112 on 2026-12-23; the owner is to confirm.

| # | Question | Provisional answer |
|---|---|---|
| Q34 | Do two series of the unknown quantity (`value`, from IMEDS and v4 netCDF files) share an axis at two stations? | Decided: yes, always for two stations of one file, and else when the unit and the datum are named and equal (§5.6) |

---

## 12. Open points

What is still open, and when it is due:

| Point | Where | When |
|---|---|---|
| **One station per Details chart.** An export files the whole chart under one station, and refuses a chart with several (`app::station_snapshot`). Phase 6 lays model lines beside a gauge's, and then the station belongs in `view::ChartedSeries` | `mov/view/export.hpp`, `src/app/export_source.cpp` | Phase 6 |
| **A layer has no color of its own.** `app::ChartColor` is a series' or a compared station's | `mov/app/chart_color.hpp` | Phase 6 |
| **The time that project stations span** (PROVISIONAL, for the owner to confirm). Their data can lie years from the set's range, a storm of 2008 beside the latest 24 hours. As built (§6.3, "Span"): the set's range with a fetched member, else the hull of the files' data. A member with nothing in the range says so in its row, with its own days and a way to show them; with project stations only, the Range field is disabled with the reason | §6.3 | the owner |
| **A compared station that Details is still fetching** is asked for a second time. Joining the fetch under way would save the request | `src/app/compare_data.cpp` | when it is felt |
| **No test has a compared station whose display fails**: nothing outside `CompareData` can make one fail, so it needs a seam | `tests/app/test_compare_data.cpp` | with that seam |
| **Memory after long members leave.** glibc returns little of it. With `MALLOC_MMAP_THRESHOLD_` at 1 MiB, six members with a year of minutes peaked at 374 MB instead of 623 MB, and after they left the process kept 92 MB instead of 200 MB. `mallopt` at start-up could do the same, once its cost in speed is measured in Release | the application's start | to be measured |
| **An export makes all its tables before it writes the first:** by arithmetic, not measured, some 190 MB for six members with three series each of five years of six-minute data. One table at a time would need less | §6.4 | when minute data over years or model output comes through (Phase 6) |
| **`view::prepare_export` copies every sample once** for `io::assemble`, which takes `StationColumns` that own their columns and moves them: about 125 MB for as long as the shaping takes, with six series of a year of minutes. Columns that borrow their series would save it, at the price of a second `assemble` | `src/view/export.cpp` | with the point above |
| **The table's rows past 2.4 million** stand up to 8 px off (§7.2), from four and a half years of one-minute data on | `ChartTable.qml` | only if a source sends as much |
| **A direction's line crosses the whole axis** where it passes north, from 350° to 10°. It should break there, or be drawn as points | `view::PlotSeries` | not now |
| **`SettingsDialog`'s pages do not follow the keyboard's focus** as they scroll: they are no `FocusScroller` | `SettingsDialog.qml` | Phase 6 |

**Known, not ours.** Qt does not escape the byte 0D in a PDF's title, so a name with "č" (U+010D)
shows with another letter in a reader's title bar. The page is right.
