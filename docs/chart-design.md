# MetOceanViewer v5 — Phase 5 design: charts and export

Status: **proposed, revision 2** (2026-12-21), revised after five reviews (architecture,
types, algorithms, threads, failure modes). Nothing here is built. It was written while the
owner was away, under decision 112: every call that only the owner can make has a provisional
answer in §11 and is marked "provisional, owner to confirm" where it is used. Wherever the Qt
Graphs probe (C1) can change a call, the text says **C1 to confirm**. §2.4 lists those places.

**Reading order.** §0 (overview, then the decisions) → §3 (layers and the renderer boundary)
→ §5 (pipeline) → §6 (app objects) → §7 (UI) → §9 (work packages). §2 (facts), §4 (threads),
§8 (tests), §10 (risks) and §11 (questions) are for reference.

Inputs:
- `docs/rearchitecture-plan.md` (plan);
- `docs/gui-design.md` (GD, Phase 4's design, whose seams this page fills);
- `docs/core-design.md` §2.10 (the M4 recipe);
- `docs/providers-design.md` (PD);
- `tools/bench/chart_bench/` (the GH1 prototype);
- two mockups, neither in the repository (D79):
  - **A2**, the whole-app re-mock (`build/mockups/A2`, D49);
  - **GM**, the compare mockup (`build/mockups/out3/`, screens GM-A1 to GM-A4), which the
    owner has not reviewed. D88 settled its main questions.

| Tag | Meaning | Defined in |
|---|---|---|
| `D#` | owner decision | plan §6 |
| `K#` | this page's own decision | §0.3 |
| `Q#` | question for the owner, with its provisional answer | §11 |
| `C#`, `C-P`, `C-R` | Phase 5 work package; the conditional pool decimation; the conditional renderer swap | §9 |
| `S#`, `G#`, `GH1` | Phase 4 decisions, work packages, the chart hardware check | GD §0.2, §9 |

---

## 0. Overview and decisions

### 0.1 The pipeline in one picture

```text
                 pool                                       GUI thread
Fetched ──▶ derive_display ──▶ shared_ptr<const Displayed> ──▶ Details::install ──────┐
            ShownSeries + PlotSeries (§5.1)                    CompareChartFeed (§6.3) ┤
            ChartZone (§5.5)                                                           │
                                                   Chart::setContent(content, policy)  ▼
                                    app::Chart: content, visibility, viewport (one owner each)
                                                          │
                              ChartSurface (panel | expanded): panes, dirty flags,
                              one recompute per event-loop turn (§6.1)
              ┌──────────────────────────┬─────────────┴───────────────┬──────────────────┐
      lines + markers            time ticks, value ticks           crosshair, readout
      per pane, series           (level 1: content, viewport,      (level 2: cursor)
              ▼                   geometry)        ▼                       ▼
      ui LineLayer (Qt Graphs:   ui overlays: GridLines, TimeAxis, ValueLabels, Crosshair,
      GraphsView, hidden axes,   ReadoutCard (TextLabel / NumberLabel only)
      LineSeries pool, markers)

Export: press ─▶ snapshot of values ─▶ plan_export (GUI, metadata only) ─▶ FileDialog ─▶ app::Export
  data:  pool: prepare_export + write (station netCDF: NetcdfQueue::write) ─▶ GUI: toast, unlock
  image: pool: chart_picture ─▶ PNG: pool paints and encodes │ PDF: GUI paints QPdfWriter
         ─▶ pool: atomic write ─▶ GUI: toast, unlock
```

The data's path down the layers: `view` (Qt-free) does everything that can be a pure function
over values, such as decimation, ticks, axis groups, viewport arithmetic and export planning.
`app` (Qt Core) owns the state, the threads and the wording. `ui` draws: it has one Qt Graphs
component, overlays, dialogs and the painter.

### 0.2 Owner decisions applied here

| D | In short | Where |
|---|---|---|
| 58 | The expanded chart is an in-window expansion of the Details chart | §7.2 |
| 59, 88 | Compare up to 6 stations in slots A–F with fixed colors. One query serves the set; each station fetches, cancels and retries alone. Series share an axis only when quantity, unit and datum match; otherwise they stack on one time axis, never on dual y-axes. Overlay and Stacked views. Shift-click adds a station; a plain click shows a candidate row and keeps the set. Selection and Details stay single-station. No set-wide datum switch | §6.3, §7.3 |
| 60, 70 | Tide predictions are a series on each gauge, drawn as the predicted series; gauge-less prediction stations chart like any station | §5.6, §7.1 |
| 67 | Qt Graphs draws the lines from our M4-decimated data, refilled with `replace()`. Our overlays draw the date ticks in the display zone, the grid, the crosshair and readout, cursor-anchored zoom and pan, and the overview brush. The fallback replaces only the line renderer. D67 also gave Qt Graphs the value axis; K12 moves it to an overlay (provisional, Q4) | §3.2, §5, §7 |
| 68 | PDF export is vector, painted from the same chart model; PNG renders the chart (K13 paints it from the same picture, provisional, Q22) | §6.4 |
| 69 | GH1 verdict rule: p95 > 36.7 ms at 60/120 Hz on an integrated GPU, with outages | §2.3 |
| 112 | Provisional calls while the owner is away | §11 |
| 27, 34, 14, 15 | CSV long format; daily values; station netCDF (CF DSG); IMEDS at fixed precision: the io writers as built | §6.4 |
| 52 | No automatic datum shift; compare members keep their own datum | §6.3, §6.4 |
| 56, 96, 97 | Palette slots; contrast fixes move OKLab lightness only as far as the test needs; a control's boundary meets 3:1 | §7.5 |
| 72, 85 | QML is tested from the C++ harness; screenshot tests check targeted pixels | §8 |
| 105 | Open provider set: no per-provider switch in chart, compare or export code | §3.1, §6.3 |
| 107, 110 | Qt's FileDialog; a slow action shows a progress toast after about a second | §6.4, §7.4 |

### 0.3 This page's decisions

| # | Topic | Decision |
|---|---|---|
| K1 | Drawing index | `view::PlotSeries` holds a series' value samples packed into contiguous arrays (times, doubles), its runs and a min/max index: blocks of 16, nodes `{min, max, imin, imax}`, ties going to the earlier sample. A column's first and last points are its end samples. Phase 5 builds no `Bucket` pyramid; Phase 6's statistics use `core::summarize` on the pool (§5.1). |
| K2 | Gaps | A line breaks at a Missing or Dry sample, and at a step longer than 3 × the step around it (the larger of the medians of the 8 steps on each side). Runs are joined into polylines **before** summarizing: two runs whose gap is shorter than one column's duration become one polyline. This is an approximation: such a gap draws as a vertical stroke. A series draws at most 256 polylines; beyond that the narrowest gaps are joined. A one-sample polyline is a marker (§5.2). Provisional (Q2). |
| K3 | Decimation thread | On the GUI thread, synchronously, at most once per event-loop turn, with two invalidation levels (§6.1). Qt Graphs shows a refilled line one frame after the overlays whatever thread decimates; so the case for the GUI thread is cost and simplicity (no generation, no mailbox, no stale frame), not frame coherence. **Trigger:** the whole GUI-thread frame (the bench's `gui` stage) above 2 ms p95 on GH1 hardware, at the expanded width × DPR 2 and 6 series with the adversaries, at whichever of the two zooms of §4 costs more (zoomed out, so far), moves decimation to the pool (C-P, §4). |
| K4 | Zones in Qt-free code | `view` has no tz database. `app` builds a checked `view::ZoneOffsets` table from `QTimeZone` on the pool: offsets in seconds, transitions over the chart's span, abbreviations per period. `view::time_ticks` walks local civil time over it (§5.5). |
| K5 | Chart objects and names | `app::Chart` holds the content, the visibility and the viewport. `app::ChartSurface` is one drawing of it (`panel`, `expanded`) with its geometry, cursor and frame. A surface has **panes**: one value axis each, stacked on the shared time axis. Nothing is named `view` or `plot`; the window gadget is `window` (§6.1). |
| K6 | Line-renderer boundary | `LineLayer.qml` is the only QML that imports `QtGraphs`. It owns everything Qt Graphs does for one pane: the `GraphsView`, the hidden axes, the `LineSeries` pool fed by `GraphsLineFeeder`, and the marker layer. Its written interface is in §3.2. The overview is another instance. It is injected from `Main` down; the tests inject a stub (§3.2). |
| K7 | Axis compatibility | Series share a pane when `view::axis_key(meta, station)` matches: the axis quantity (`core::axis_quantity`: a prediction is its observed quantity, a gust its wind speed), the unit and an `AxisDatum`. STND and unset datums or units match only within one station (§5.6). |
| K8 | x extent | A chart spans the requested range joined with `[first sample, last sample + 1 ms)`, so a station that stops reporting shows the empty stretch (§5.4). |
| K9 | Files | `app::Export` makes every file, data and image alike, by an atomic write (`io::write_file_atomic`). `ui` hands it bytes or a byte producer, never a path it writes itself (§6.4). |
| K10 | Testable QML | The `qt`-label harness tests (software renderer, `tests/ui/quick_main.cpp:22`) inject a stub `LineLayer`; the `gui` tests use the Qt Graphs one (§3.2, §8). |
| K11 | Measures | In compare, the measure (Observed, Predicted, Residual) is a display choice over each member's displayed series, so changing it fetches nothing. `view::Measure` is a closed enum; Phase 6 turns it into a variant (§6.3). |
| K12 | Value labels | Our `NumberLabel` overlay draws the value labels from the start, with Qt Graphs' axis labels off. Stacked panes share one label gutter as wide as the widest label (§7.1). Provisional (Q4). |
| K13 | Images | PNG and PDF are painted by `ui::ChartPainter` from one `ChartPicture`, a pure function computed on the pool. There is no `grabToImage`, no pixel-ratio change and no wait for a render (§6.4). Provisional (Q22). |
| K14 | Column grid | Column edges sit at absolute multiples of `q = ceil(span / n)` ms, so a pan at a fixed zoom keeps every column's summary (no shimmer). `ColumnGrid::make` is total (§5.3). |
| K15 | Export types | `view::ExportRequest` is a variant of `DataExport` and `ImageExport`. `view::plan_export` checks a request against the content's metadata in a pinned order and returns an `ExportPlan`, which only it can make. `app::Export` accepts only a plan (§6.4). |
| K16 | Export threads and cancel | A snapshot of values is taken at press. Shaping and writing run as one task (pool; station netCDF on the queue). Export owns its stop flag; every task finishes with a value (a cancel is the `Cancelled` error value). The lock is released in the one continuation. Export's destructor raises the stop (§4, §6.4). |
| K17 | Compare export | Members are grouped by export column key (quantity, unit, datum token); each group is one `StationTable`, and every member keeps its own datum. CSV writes several tables into one file. IMEDS and station netCDF write one table: an IMEDS file has one datum and unit line, so IMEDS refuses mixed datums (provisional, Q29), and station netCDF refuses mixed datums for one quantity (provisional, Q23). Members not ready are skipped and listed in the done toast (provisional, Q24) (§6.4). |
| K18 | Compare fetch | One `StationFetch` per member behind a seam with an adopt sink. Results are keyed by a never-reused `MemberId` and a display generation. The set's range is resolved once. The selected station's member is seeded from Details. A fetch is never destroyed inside its own signals (§6.3). |
| K19 | One owner each | `Chart` owns the visibility; the chips and compare rows read and write it through `Chart`. `Chart::setContent(content, ViewportPolicy)` decides whether the viewport is kept, reset or restored; Details and the compare feed choose the policy (§6.1). |

### 0.4 Facts taken from the mockups

| Fact | Source |
|---|---|
| Observed line width 2, other lines 1.5; overview 64 px tall; brush band with a 2 px accent border and handles of 8 × 26 | A2, expanded chart |
| Expanded-chart layout: header (title, station, unit line, view switch, Table, Export, Close), legend column with values at the cursor, panes, overview | A2, expanded chart |
| Slot letters A–F in fixed colors, which are slots 0–5 of A2's categorical palette; the letter beside every line, legend row, readout row and map ring | GM, notes "Colors" |
| A member without the measure stays in the set, dimmed, with the reason ("sits out") | GM-A2, row D |
| At 5 and 6 members the rows become two-column chips; the candidate row says why Add is off at 6 | GM-A4 |
| Wind beside water level gets its own pane; past two panes the panel is cramped | GM-A4, notes "Panel space" |
| Residual needs no common datum, so every CO-OPS gauge shares one residual pane | GM-A2 |

---

## 1. Scope

### 1.1 Delivered in Phase 5

1. **The Details chart:**
   - lines broken at gaps, value labels, time ticks and labels in the display zone, grid;
   - a crosshair with a readout of every shown series;
   - cursor-anchored zoom (Ctrl-wheel, pinch), drag pan, keyboard control, Reset zoom;
   - residual and other axis groups as stacked panes (K7).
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
6. Qt Graphs in the three packages, with `--self-test=render` drawing a chart.
7. `tools/bench/chart_bench` on the shipped kernel, with compare and adversary scenarios; the
   K3 measurement.
8. `cli::assemble` and `cli::in_system` move to `io`, so the CLI and the app shape exports the
   same way. `io` gains a multi-table CSV writer; IMEDS stays one table per file (Q29).
9. Units for station netCDF differ between the two front ends:
   - the CLI refuses `--units english` with a netCDF output (a usage error, `docs/cli.md:289-291`):
     the user typed a contradiction;
   - the app converts to netCDF's canonical units and says so in the done toast
     (`unit_converted`): its units are a display preference, and the user asked for a valid
     file.

### 1.2 Deferred

| What | Phase |
|---|---|
| Model-vs-observed statistics (D53), pairing (D51, D71), datum shift by hand (D52) | 6 |
| HWM map classes, scatter and regression views (D54) | 6 |
| Statistics over a window, peak search (over `core::summarize` on the pool; no summary index in Phase 5) | 6 |
| Cross-station statistics (peak lag, peak difference) | 6 (Q16) |
| The compare set and the chart's viewport in `.movs` sessions (D57, D78) | 6 |
| Per-member query exceptions (another USGS parameter or datum for one member) | after parity (Q9) |
| Manual y range, log axes, printing from the app | after parity (Q20) |
| Export progress in rows or bytes (the writers have no progress hook) | after parity |
| Screen-reader passes on each OS | 6 (GD §1.2) |
| Predictions from a harmonics file on the chart | with H9 (they arrive as a predicted series; nothing here changes) |
| Project stations' series in the chart | C30, after G13; Phase 6 if G13 slips |

### 1.3 What Phase 5 leaves ready

| Seam | Phase 5 provides | Used by |
|---|---|---|
| `app::Chart` content | provider-neutral series with a role, a color and an owner `StationRef`, any number per pane | Phase 6 model series (role `model`) beside a gauge's observed |
| `view::axis_key`, `view::value_ticks`, the grid and readout overlays, `ChartPainter` | axis and tick rules, overlays and a painter that assume no time axis on x | Phase 6 scatter and regression views (value ticks on both axes) |
| `view::Viewport`, the compare members | plain values | Phase 6 session snapshot |
| `app::Export` | shaping and writing of any `core::StationTable`, and a byte-write entry | Phase 6 model and HWM exports |
| `view::Measure` | a closed enum of what a member shows | Phase 6 makes it a variant with Model and Model − observed (GM notes Q4) |

### 1.4 Prerequisites and Phase 4

Phase 5 starts before Phase 4 closes: at `cf9ff503`, G13 (Add data) and G16 (integration) are
still open (provisional, owner to confirm: Q28). Only C30 needs a Phase 4 package (G13). C31's
phase-end review runs after G16. The `phase5` branch rebases onto `v5` as Phase 4 lands. No
Phase 4 package has to land before C1.

---

## 2. Facts this page rests on

### 2.1 Qt 6.11.3 APIs (checked 2026-12-21)

Checked against the installed headers (`~/Qt/6.11.3/gcc_64/include`). No Qt documentation is
installed there, so behavior a header does not show is listed in §2.4 for C1.

| Fact | Where |
|---|---|
| `QXYSeries::replace(const QList<QPointF>&)`, `append(QList)`, `clear()` are `Q_INVOKABLE`; `pointDelegate` makes one item per point | `QtGraphs/qxyseries.h:23, 34, 39, 44` |
| `LineSeries` has `strokeStyle`, `dashPattern`, `dashOffset`, `lineStyle` and `joinStyle` (6.11), and `dataPointCoordinatesAt(x, y)`, pixel to data (6.10) | `QtGraphs/qlineseries.h:22-26, 70` |
| `QScatterSeries` exists (the marker layer's first candidate) | `QtGraphs/qscatterseries.h` |
| `DateTimeAxis` has `timeZone` (6.11), `labelFormat`, `tickInterval`, and `visualMin`/`visualMax`. D67 found that it cannot anchor ticks and ignores the zone; the chart keeps it hidden and uses it only to map x | `QtGraphs/qdatetimeaxis.h:18-32` |
| `ValueAxis` has `min`, `max`, `tickInterval`, `tickAnchor`, `labelDecimals`, `visualMin`/`visualMax`; every axis has `labelsVisible`, `gridVisible`, `labelDelegate` | `QtGraphs/qvalueaxis.h:20-34`; `qabstractaxis.h:29-56` |
| The axis renderer formats label text itself (`setLabelTextProperties(QQuickItem*, const QString&, …)`) and sizes the axis privately (`m_axisWidth`), so panes with different labels get different plot areas: one reason for K12 | `QtGraphs/6.11.3/QtGraphs/private/axisrenderer_p.h:116`; `qgraphsview_p.h:329` |
| `GraphsView` (private header only) has `plotArea` (6.9), `clipPlotArea` (6.10), four margins, `zoomStyle`/`panStyle` (6.9), `zoomAreaEnabled`, and `Q_INVOKABLE addSeries`/`removeSeries`. It is called through QML or `QMetaObject::invokeMethod`, never through the private header | `QtGraphs/6.11.3/QtGraphs/private/qgraphsview_p.h:47-94` |
| Qt Graphs' point renderer keeps a `QMap` entry and a `QQuickShapePath` per line, so idle lines cost memory and maybe time | `QtGraphs/6.11.3/QtGraphs/private/pointrenderer_p.h:56-75` |
| `GraphsTheme` takes `backgroundVisible`, `plotAreaBackgroundVisible`, `gridVisible` and the axis line colors | `QtGraphs/qgraphstheme.h:91-95, 138-178` |
| Qt Graphs builds a line's shape asynchronously, so a refilled line shows one frame later; `QQuickShape` has a `status` property | `tools/bench/chart_bench/README.md` (`first_frame_ms`); `QtQuickShapes/6.11.3/QtQuickShapes/private/qquickshape_p.h:366` |
| Linux only: `libQt6Graphs.so.6.11.3` (3.2 MB, as installed, stripped) needs Quick3D, Quick3DRuntimeRender, Quick3DUtils, ShaderTools, QuickShapes, OpenGL, QmlMeta, QmlModels, QmlWorkerScript and Concurrent; its `qmldir` depends on `QtQuick3D`. Sizes are file sizes; C1's first report gave `du` figures, which this host's compressed filesystem shrinks (1.8 MB for the same file) | `readelf -d`; `ls -l ~/Qt/6.11.3/gcc_64/lib`; `qml/QtGraphs/qmldir` |
| `QPdfWriter(QIODevice*)`, `setResolution`, `setTitle`, `setCreator`, `setPdfVersion` | `QtGui/qpdfwriter.h:26-65` |
| `QTimeZone::offsetData`, `hasTransitions`, `transitions(from, to)` returning `OffsetData{atUtc, offsetFromUtc, abbreviation, …}` | `QtCore/qtimezone.h:164-200` |
| `QAccessible::Chart` is a role (`Accessible.Chart` in QML) | `QtGui/qaccessible_base.h:213` |
| `QLocale::measurementSystem()` | `QtCore/qlocale.h:1094` |
| `PathMultiline` draws several polylines in one `ShapePath`; `Shape` has `asynchronous` and `preferredRendererType` (6.6): C-R's first candidate | `qml/QtQuick/plugins.qmltypes:11868-11871`; `qquickshape_p.h:362-365` |
| Qt's thread page (doc.qt.io `threads-modules.html`, not checked locally) lists `QImage`, `QPrinter` and `QPicture` as paint devices usable off the GUI thread; `QPdfWriter` is not listed | — |

### 2.2 The code Phase 5 starts from (cf9ff503)

| Fact | Where |
|---|---|
| The chart slot is a `Loader` of `ChartPlaceholder`, given `series`, `displayZone` and `unitSystem` from `Query` | `src/ui/qml/DetailsPanel.qml:277-287`; `ChartPlaceholder.qml:14-17` |
| Download and Expand exist, disabled | `src/ui/qml/DetailsFrame.qml:125-135` |
| GD §11 item 8: the chart's zone and units should come from the `Ready` display, not from `Query` | `docs/gui-design.md:3071-3074` |
| `SeriesListModel` keeps its own visibility (`setVisible(row)`) | `src/app/include/mov/app/series_list_model.hpp:65-70` |
| `view::ShownSeries{series, role, color, visible}` has a defaulted `operator==`; `DisplayedSeries::interval` is **the first series'** median step | `src/view/include/mov/view/series_display.hpp:75-84, 138-140` |
| `derive_display` runs on the global pool through `run_guarded` with a `QTimeZone`; Details drops a stale result by generation and re-checks its inputs on landing | `src/app/include/mov/app/displayed.hpp:240-242`; `src/app/details.cpp:156-194` |
| `Bucket` (first, min, max, last, counts, sum; 104 bytes) and `summarize`, the ordered fold that breaks ties to the first sample; `index_window` is two `lower_bound`s | `src/core/include/mov/core/series_ops.hpp:126-133, 154-235, 362` |
| `Sample` is a variant (value, Missing, Dry), so a min/max scan needs a packed array of doubles | `src/core/include/mov/core/sample.hpp:31-37` |
| The M4 recipe (column edges without overflow, segmented summarize, emit order) | `docs/core-design.md:426-442` |
| The bench draws every run as its own `LineSeries`, scans columns with `min_element`/`max_element`, and refills and ticks on the GUI thread | `tools/bench/chart_bench/m4.hpp:50-74`; `GraphsChart.qml:45-69`; `chart_data.cpp:131-216` |
| `cli::assemble` keys its schema by quantity and keeps the first series' metadata, so two members with different datums are labelled with the first one's; "a station has a quantity twice" is only an `assert` | `src/cli/series_output.cpp:150-163, 238`; `src/core/include/mov/core/station_table.hpp:110-116` |
| `AssembleError = variant<TableError, UnitConflict>`; `in_system` has an instant and a daily overload | `src/cli/include/mov/cli/series_output.hpp:85, 112-115` |
| The writers: `write_csv` (long format, datum per row from the variable's meta), `write_imeds` (exactly one column; the header line names the file's one datum and unit, and no line names the quantity), `write_station_netcdf`; `ExportFormat` (with `series_json`) and `accepts_daily` | `src/io/include/mov/io/csv_export.hpp:18-49`; `imeds.hpp:98-139`; `station_netcdf.hpp:185-188`; `export_format.hpp:17-36` |
| `target_replaced(error)`: the rename was done and only the directory sync failed | `src/io/include/mov/io/error.hpp:275-283` |
| `core::StopToken` wraps a predicate, so two flags compose in one token | `src/core/include/mov/core/stop_token.hpp:17-30` |
| `NetcdfQueue` has `detect` and `read`, no write; teardown cancels it first, and a read blocked in netCDF-C makes the join unbounded | `src/app/include/mov/app/netcdf_queue.hpp:55-85`; `app_services.hpp:60-80` |
| `run_guarded` is a plain `QtConcurrent::run` with no stop source; a continuation after a cancelled future does not run | `src/providers/include/mov/providers/guarded.hpp`; `qfuture_impl.h` |
| `SelectionFetch` reads `Query` itself, adopts USGS series through `Query::adopt`, keeps its generation from 0, and touches `this` after emitting | `src/app/include/mov/app/selection_fetch.hpp:97-102, 147-238`; `selection_fetch.cpp:149-163, 213-219` |
| `view::start_choice`, `relist`, `adopt_series`: the only sources of a station's default choice (D105) | `src/view/include/mov/view/query_state.hpp:120-145` |
| `STND` is a station's own zero, comparable only within that station; USGS gage height is STND | `src/core/include/mov/core/datum.hpp:37-42`; `src/core/include/mov/core/provider/usgs.hpp:538` |
| `app` may link only Qt Core and Concurrent; `ui` links Gui, Qml, Quick, Location, Network, Sql, not yet Graphs; Qt Graphs, Quick3D and ShaderTools are already installed (`QT_MODULES`) | `cmake/Layering.cmake:57-73`; `src/ui/CMakeLists.txt:48-55`; `tools/versions.env:24` |
| `fetch_qt_licenses.py` covers qtbase, qtdeclarative, qtlocation, qtpositioning, qtsvg | `tools/fetch_qt_licenses.py:24` |
| `ui`'s own C++ QML types are registered in `src/ui/qml_types/` (`QML_NAMED_ELEMENT`); app's with `QML_FOREIGN` | `src/ui/qml_types/map_types.hpp:24-31`; `app_types.hpp:19, 63` |
| `Main.qml` takes `required property AppState appState` | `src/ui/qml/Main.qml:19` |
| A file URL becomes a path through `toLocalFile().toStdU16String()` | `src/ui/self_test.cpp:178-182` |
| `Selection` is one `optional<StationRef>`; `MapPointer::tapAt(QPointF)` takes no modifiers | `src/app/include/mov/app/selection.hpp:56-69`; `map_pointer.hpp:50` |
| Chart tokens so far: `observed`, `predicted`, `residual`, `seriesColors`, `gridLine`, `axisLine`, `chartHeight` (160) | `src/ui/qml/design/Tokens.qml:105-117, 211, 252-254` |
| Light `predicted` (`#98a1b0`) is about 2.6:1 on white, below SC 1.4.11's 3:1; no test checks series colors yet | computed; `tests/ui/test_tokens.cpp` |

### 2.3 Measured by the reviews (dev container, Xeon E5-2696 v4, GCC 14 -O3, release)

At 5 × 525,600 one-minute samples and 2,560 columns, zoomed out:

| Kernel | Time per frame |
|---|---|
| `core::summarize` of every column | ~101 ms |
| A `Bucket` block pyramid, partial blocks of up to 2 × 63 samples per column | ~63 ms worst, ~32 ms mean |
| The bench's `m4_decimate` (`min_element`/`max_element` over doubles) | ~8 ms |
| Min/max blocks of 16 over contiguous doubles, level 0 only | ~1.0 ms |

A `Bucket` fold costs about 38 ns a sample against about 2 ns for a min/max loop. That
difference is why r1's `Bucket` pyramid (r1's K1) gave way to K1's min/max index. C15
re-measures on the shipped kernel.

C3's kernel (the `ColumnGrid`, its sample edges and one `MinMaxIndex` query per column;
`tests/view/bench_chart_kernel.cpp`), the median and p95 of 5 runs of 101 frames on the same
host while it ran other jobs:

| Kernel frame, 2,560 columns | 5 series | 6 series |
|---|---|---|
| Zoomed out (~205 samples a column) | 1.31 / 1.39 ms | 1.59 / 1.65 ms |
| Zoomed out, cold cache (64 MB streamed before each frame) | 3.30 / 3.53 ms | |
| Zoomed out, pan sweep | 1.33 / 1.40 ms | |
| 32 samples a column | 0.24 / 0.28 ms | 0.28 / 0.33 ms |

Zoomed out is the costly zoom, not 32 a column: its edge searches and nodes spread over the
whole year. Before C3's fix round (an exponential search from the previous answer, with a
64-bit division per edge), 6 series zoomed out took about 2.1 ms in the first bench and
2.8 ms median in the A/B, above K3's 2 ms for the kernel alone; cold, 5 series still take
3.3 ms. C15 starts from these numbers; K3's threshold and C-P are unchanged.

### 2.4 C1's answers

C1 probed Qt Graphs 6.11.3 before any chart code was written (§9). The tests live in
`tests/ui/test_graphs_facts.cpp` (label `gui`: Xvfb and Mesa llvmpipe on Linux, and again at
`QT_SCALE_FACTOR=2` as `mov_ui_tests_graphs_dpr2`) and `tests/ui/test_graphs_software.cpp`
(label `qt`: Qt Quick's software renderer). The timings come from llvmpipe on the dev host
(2026-12-22) and are only a guide. The eight `[graphs]` cases take about 1.8 s together in
`dev-qt` (Catch2 `--durations`, either ratio); under `coverage-qt` they are unmeasured.

| # | Question | Answer | Evidence | Pinned by | Branch taken |
|---|---|---|---|---|---|
| P1 | Idle-line cost: 2,000 `LineSeries` beside 5 active ones, frame time and memory; does K2's cap of 256 hold? | small; the cap of 256 holds, below the jump between 256 and 512 | two runs on a shared Slurm node; times to a swap are taken as the GUI thread hears of it, each next frame asked for at the swap. 2,000 idle lines (added, never filled) beside 5 refilled ones of 1,600 points: `replace()` p50 1.9 ms against 1.2 ms alone; an unchanged frame 34–36 ms against 34 ms; refill to second swap 76–79 ms against 78–80 ms; adding the 2,000 took 110–118 ms; resident memory +0.3–1.0 MB (noise at this size; heaptrack would measure it). 8,000 points over n lines, `replace()` p50 / refill to second swap p50: n = 1: 1.2 / 74–79 ms; 128: 1.8–1.9 / 89–93 ms; 256: 3.1 / 91–94 ms; 512: 8.4–8.8 / 115–123 ms. Refill to second swap is about two unchanged frames plus the sync at every n, so the bench's "one frame later" (§2.1) was its poll, not a lag | hidden benchmarks `[graphs-cost][.][benchmark]`: "Cost of idle LineSeries beside active ones", "Cost of the number of LineSeries in one GraphsView" (they only print) | none: K2 keeps 256 |
| P2 | Do lines made by `Component.createObject(graphsView)` or set to `CppOwnership` survive `gc()`? | yes | `addSeries` neither parents nor owns; `removeSeries` neither deletes nor reparents. A line from `createObject(null)` is JavaScript's: `gc()` deletes it, and `~QAbstractSeries` removes it from the view, so it silently disappears from the chart. `~QGraphsView` removes each series before its members go, so lines parented to the view are safe | "Who owns a line added to a GraphsView" | none needed: parent every line to the view; never make one unparented in JavaScript |
| P3 | With axis labels off, does every pane's `plotArea` have the same left and right edges for equal margins? | yes, with a caveat | equal for value ranges 0–1 and ±12,500, labels on or off. A visible `ValueAxis` reserves a fixed 60 px beside the margin (labels 40, ticks 15, gap 5: private constants in `qgraphsview_p.h`); one with `visible: false` reserves nothing, so the plot area is the margins | "Stacked GraphsViews share their plot area's edges" | hide both axes and set the margins to the gutter |
| P4 | Does our x mapping from the window and `plotArea` agree with `dataPointCoordinatesAt` within ±0.5 px? | yes | error 0 at the corners and the centre, given pixels relative to the plot area's top left. `dataPointCoordinatesAt` takes plot-area pixels, not the GraphsView's; given those it is off by the plot area's origin | "dataPointCoordinatesAt maps plot-area pixels as the chart will" | none |
| P5 | Is the inner `QQuickShape`'s `status` reachable, so a test can wait for shapes to be Ready? | reachable, and nothing to wait for | one `QQuickShape` child of the GraphsView draws every XY series; `asynchronous` is false; status is Ready after a frame. A `grabWindow()` right after `replace()`, which polishes, syncs and renders on its own, shows the new points. That the next frame on screen shows them too is inferred from `asynchronous: false`, not observed | "A grab right after replace() shows the refill" | tests wait for one frame after a refill, not for a status |
| P6 | Does `QScatterSeries` without a `pointDelegate` draw markers with no item per point? | no | 200 markers add exactly 200 child items | "A ScatterSeries makes one item per point" | markers are a capped `Repeater` overlay in `LineLayer` |
| P7 | Does `GraphsView` with labels off and hidden axes leave no non-plain text? | no | the axis renderer still makes `QQuickText` items in AutoText, with the axis visible or hidden: 2 shown, empty (the titles), and a pool of 21 hidden ones. With a `NumberLabel` `labelDelegate` the labels are plain text, but the empty items remain | "Qt Graphs makes text items of its own with every axis label off"; "Qt Graphs' value labels through a NumberLabel delegate" | the check skips Qt Graphs' empty `QQuickText` items in `AxisRenderer` by type, named in the test |
| P8 | Does `GraphsView` load on Qt Quick's software renderer without a QML warning? | yes, on Linux | no QML warning; renders frames and draws the line (the shape's `SoftwareRenderer`); the axis line, ticks and grid are shader effects and are not drawn, which the chart does not use. Linux's offscreen platform logs two Qt messages, not QML warnings: "QRhiGles2: Failed to create temporary context" and "QRhiGles2: Failed to create context"; the test fails on any other. macOS and Windows: first observed on their CI and the owner's machines | "A GraphsView draws its lines on the software renderer" | the `qt` tests may use Qt Graphs; K10's stub is optional |
| P9 | Do the runtime dependencies on macOS and Windows match Linux's, and how much does the package grow? | Linux answered; macOS and Windows open for C2 | Linux: §2.1's row. New to the package beside what Qt Quick already needs: Graphs 3.2 MB, ShaderTools 5.7, Quick3DRuntimeRender 4.7, Quick3D 2.0, Quick3DUtils 0.5, QuickShapes 0.4, about 16.5 MB of files; plus `qml/QtGraphs` (0.4 MB) and, if `qt_deploy_qml_imports` follows the `qmldir`, `qml/QtQuick3D` (2.1 MB). A lines-only use cannot drop Quick3D: `libQt6Graphs` links it. The design's "~9.5 MB" matches the same files compressed (the host's filesystem stores them in about 9.6 MB), not the package, which C2 measures | `readelf -d`, `ls -l`, `du` | C2 lists the differences and measures the package |
| P10 | Do `dashPattern` and width 1.5 render as set on Mesa and on the owner's GPUs? | yes, on Mesa at device pixel ratios 1 and 2; the owner's GPUs untested (GH1) | the width: the line's coverage summed down a column inside a dash is 1.58 px at ratio 1 and 1.50 at ratio 2 (the test allows 1.5 ± 0.25, so 1 or 2 px fail). `dashPattern` counts in line widths, as `QPen`'s does: [4, 3] at width 1.5 repeats every 10.5 px (10 and 11 alternating at ratio 1, 10.5 at ratio 2), and with square caps the dashes are 7–8 px against 7.5 expected (width 1 would give 5) | "A dashed line 1.5 px wide renders as set" | none |

#### Consequences for rev 3

For the design agent to fold in; this section does not change the design above.
- K10: the software-renderer stub is optional (P8), once macOS and Windows CI agree.
- §2.1's row "a refilled line shows one frame later" is contradicted (P5, P1): the shape is
  not asynchronous, and the bench's lag was its poll. Tests wait one frame after a refill.
- Mapping: hit tests pass plot-area-relative pixels to `dataPointCoordinatesAt` (P4).
- Axes: hide both `GraphsView` axes and set the margins to the gutter, or account for the
  fixed 60 px a visible `ValueAxis` takes (P3).
- Markers: no `ScatterSeries`; the capped overlay (P6).
- The plain-text check skips `AxisRenderer`'s empty `QQuickText` items by type (P7).
- Lines: parented to the GraphsView, never JavaScript-owned without a parent (P2).
- Packaging: about 16.5 MB of new libraries on Linux, plus `qml/QtQuick3D` if deployed (P9).
- K2's cap of 256 stands (P1); no change.

### 2.5 GH1: not run yet, and what a failure changes

GH1 (D69) has not been run on real hardware; the owner runs it. **Provisional, owner to
confirm (Q1): Phase 5 builds on Qt Graphs** behind K6's boundary, so a failed GH1 changes only
`LineLayer.qml` and the feeder. The design does not wait for the verdict.

The prototype is an upper bound for the app: the bench draws every run as a line (GH1's
llvmpipe hint was ~1,000 `LineSeries` a year with gaps, ~320 ms a frame) and scans without an
index. The app draws at most 256 polylines per series and as few as one per gap wider than a
column (K2), and its kernel is the min/max index (K1).

If GH1 fails, C-R (two packages, M 2.5 + M 2) replaces `LineLayer.qml`'s inside, keeping its
interface:
- first, a `Shape` with one `PathMultiline` per series, measured with the bench's
  `--parts lines`;
- else, a `QQuickItem` with its own geometry node (lines wider than 1 px are triangulated);
- markers, the overview (another instance) and the predicted series' dash (drawn as
  segments or dropped).

Unchanged by a swap: `core`, `view`, `app`, the overlays (value labels included, K12), the
painter and every test below `ui`.

---

## 3. Layering

### 3.1 What lives where

```text
core <- io <- fetch <- providers <- view <- app <- ui        cli: core, io, fetch, providers
```

| Layer | Phase 5 content |
|---|---|
| `core` | `axis_quantity(QuantityId)` beside `datum_applicable`; `comparable_across_stations(VerticalDatum)` |
| `io` | `assemble`, `in_system` (both overloads), `InstantSeries`, `StationColumns`, `AssembleError` (+ `DuplicateQuantity`, `QuantityConflict`, `DatumConflict`), `UnitConflict`, `UnitRefused`, moved from `cli`; multi-table `write_csv` (§6.4) |
| `view` | `MinMaxIndex`, `Columns`, `ColumnGrid`, `PlotSeries`, `decimate` (§5.1–5.3); `Viewport`, `Cursor` (§5.4); `ZoneOffsets`, `time_ticks`, `PlotRange`, `autoscale`, `value_ticks` (§5.5–5.6); `AxisDatum`, `axis_key`, `axis_groups`, `member_panes`, `chart_facts`, `nearest` (§5.6–5.7); `CompareSlot`, `MemberChoice`, `Measure`, `SitsOut`, `member_series` (§6.3); `ExportRequest`, `plan_export`, `prepare_export`, `file_stem` (§6.4) |
| `app` | `Chart`, `ChartSurface` and their list models and gadgets; `chart_picture`; `zone_offsets(QTimeZone, TimeRange)`; `Details::chart`; `StationFetch` (from `SelectionFetch`), `CompareSet`, `CompareFetch`, `CompareChartFeed`; `Export`; `NetcdfQueue::write`; label, readout and error wording with `QLocale` |
| `ui` | `ChartView`, `LineLayer` and `GraphsLineFeeder`, the overlays (`GridLines`, `TimeAxis`, `ValueLabels`, `Crosshair`, `ReadoutCard`), `ExpandedChart`, `OverviewBrush`, `ChartTable`; compare panel QML and map marks; `ExportDialog`; `ChartPainter` (PNG on a `QImage`, PDF on a `QPdfWriter`); `StubLineLayer` in `tests/ui/qml` |

Rules for review, beyond GD §3.1's:
- **No provider names or tokens** in chart, compare or export code (D105). A member's default
  choice comes from `view::start_choice` only; `StationFetch` inherits D105's known places and
  adds none.
- **No sentinels.** A gap is a run boundary, never a NaN in a point list (Qt Graphs draws a
  series as one path, which a NaN does not break: `tools/bench/chart_bench/chart_data.hpp:86-91`).
  A readout without a value near the cursor is `nullopt`.
- **Strong types.** Times are `core::Time` and `core::TimeRange` down to `app`, which converts
  them to milliseconds as `double` (exact below 2^53) only for Qt Graphs. Pixel counts are
  `view::Columns`, slots are `view::CompareSlot`, members are `app::MemberId`. Every
  double-to-integer conversion goes through `view::checked_count` (§5.3).

### 3.2 The line-renderer boundary (K6)

```text
app::ChartSurface ──linesChanged(pane)──▶ LineLayer.qml ─┬─ GraphsLineFeeder (C++) ─▶ LineSeries pool
     │  lines(pane, series): QList<QList<QPointF>> (copy)  ├─ marker layer (P6)
     │  markers(pane, series): QList<QPointF>               └─ GraphsView, hidden DateTimeAxis
     │                                                         and ValueAxis (labels off, K12)
     └─ frame gadgets and list models ──▶ overlays (QML, our text) ◀── plotArea (LineLayer output)
```

**`LineLayer` interface** (`src/ui/qml/chart/LineLayer.qml`; the stub in `tests/ui/qml/` has
the same):

| Member | Kind | Meaning |
|---|---|---|
| `surface: ChartSurface` | required input | the frame to draw |
| `pane: int` | required input | the pane's index; `-1` draws the surface's overview lines |
| `lineWidth`, `secondaryLineWidth`, `predictedDash`, `palette` | inputs | from `Tokens`, so the layer reads no token itself |
| `plotArea: rect` | output | the drawing rectangle in the layer's coordinates, reported to `ChartSurface::setGeometry` |
| `drawnLines: int` | output | lines filled in the last frame (tests, the bench) |

- **Feeder.** `GraphsLineFeeder` (`src/ui/chart/graphs_line_feeder.{hpp,cpp}`, registered
  with `QML_NAMED_ELEMENT` in `src/ui/qml_types/chart_types.hpp`) holds a pool of
  `QXYSeries*` per series. Each line is made by `Component.createObject(graphsView)`, set to
  `CppOwnership` (P2) and added through `GraphsView.addSeries`. On `linesChanged` it copies the
  outer list (implicitly shared, so cheap), fills polyline k into line k and clears only the
  lines the last frame used beyond k. The pool never shrinks while the layer lives and never
  holds more than K2's cap per series.
- **Interaction.** Qt Graphs' own interaction is off (`zoomStyle`/`panStyle` none,
  `zoomAreaEnabled` false); our handlers move the viewport.
- **Overlays** never read Qt Graphs: they place themselves from the frame's pixel positions,
  which `app` computes from `plotArea` and the device pixel ratio.
- **Injection.** `Main.qml` gains `required property Component lineLayer`. `ui::CompositionRoot`
  passes `LineLayer`; `Main` passes it to `Shell`, which hands it to `DetailsPanel`,
  `ExpandedChart` and the compare panel. The `qt` harness tests pass `StubLineLayer`, both when
  they load a chart component alone and when they load `Main`.

### 3.3 CMake, gates, packaging

- `mov_ui_qml` links `Qt6::Graphs` (private). `app` keeps Graphs forbidden; the
  `app_qt_includes` test already rejects `<QtGraphs/…>` there.
- New sources fall under the existing gates:
  - `qt_free_sources`, `qml_plain_text` (overlays use `TextLabel` and `NumberLabel`),
    `no_blocking_calls`, `all_qmllint`, clang-tidy;
  - coverage: 90 % on `src/core` and `src/view`, 80 % on `src/app`.
- **Packaging (C2, right after C1)** puts the following in all three packages:
  - QML modules: `QtGraphs`, `QtQuick3D` (its `qmldir` dependency) and `QtQuick.Shapes`;
  - libraries: Qt6Graphs, Quick3D, Quick3DRuntimeRender, Quick3DUtils, ShaderTools,
    QuickShapes, OpenGL, QmlMeta, QmlModels, QmlWorkerScript.

  `--self-test=render` gains a bare `GraphsView` with one `LineSeries`, so the smoke test fails
  on a missing module. `tools/fetch_qt_licenses.py`'s `MODULES` gains `qtgraphs`, `qtquick3d`
  and `qtshadertools`. `packaging/licenses` gains ShaderTools' third-party notices (glslang,
  SPIRV-Cross). The cost: about 9.5 MB more on Linux (P9 for the other two). Provisional,
  owner to confirm: Q26.

---

## 4. Threads

| Thread | Runs (new in Phase 5) |
|---|---|
| GUI thread | `Chart`, `ChartSurface`: at most one recompute per turn (decimation of the visible window, ticks, conversion to `QPointF`); cursor-only updates; `GraphsLineFeeder`; PDF painting on `QPdfWriter` up to `end()`; every view-model |
| global pool | display derivation (now also `PlotSeries` and `ZoneOffsets`); compare members' derivations; `chart_picture`; PNG painting and encoding; data shaping and writing as one task; the Table view's merged times |
| netCDF queue (S4: one `SerialQueue` runs netCDF work, one task at a time) | station netCDF export: shaping on the pool, then `NetcdfQueue::write` |
| Network's thread | every member's fetch head (GD §3.4 rule 2) |
| C-P's thread (conditional) | decimation, if K3's trigger fires: a dedicated one-thread `QThreadPool` |

- **Decimation on the GUI thread (K3).** A recompute is O(columns × (16 + log n)) per shown
  series for every input, adversaries included (§5.3). C15 measures:
  - on the dev host: the bench's `stages_ms.refill` and `gui` (the whole GUI-thread frame:
    decimation, conversion, `replace`, overlays and bindings), in Release;
  - at the expanded width × DPR 2, at two zooms, judged by the worse: zoomed out (the whole
    series in view), where the edge searches and the index's nodes spread over the whole
    series, and at about 32 samples a column, where the scans at the ends are longest but
    the frame touches little memory. Zoomed out is the costly one: about 5 times the
    32-a-column frame in C3's kernel bench (§2.3);
  - warm and cold (a buffer larger than the last-level cache streamed before each timed
    frame), and in a pan sweep (the window moved by a fraction of a column a frame);
  - at 6 series, with the adversaries (alternating Missing, a cadence change) and a
    crosshair sweep;
  - as the median and p95 of a run on an otherwise idle node.

  The judged run is the owner's, on GH1 hardware (Q27). **2 ms** is a quarter of a 120 Hz
  frame (8.3 ms); the rest is left for Qt Graphs' shapes, the render and the shell.
- **C-P, pool decimation, only if the trigger fires.** It runs one frame task at a time, with
  one pending request in a latest-only mailbox. Its inputs are values: the shown series'
  `shared_ptr<const PlotSeries>`, the viewport and the geometry. It runs on a dedicated
  one-thread pool, so the global pool is not flooded by doomed tasks (60 a second while
  panning). The surface draws the last frame that landed, and the crosshair and ticks follow
  that frame's window, not the pointer's.
- **No chain is cancelled through a pool stage** (S3: a kept future ends in a GUI stage and
  `cancelChain` never crosses a pool stage). Pool results are dropped by generation:
  - `Details`' display generation already does so (`details.cpp:159-176`);
  - `CompareFetch` keys results by `MemberId` and its display generation (§6.3);
  - the Table view by its open count.
- **Exports never use `future.cancel()` or `TaskStop` for a user cancel** (K16). Export's stop
  flag is read by the writers between chunks and before the rename, so a cancel leaves the
  target as it was. The task then finishes with `Cancelled`, and its continuation runs and
  releases the lock. The station netCDF writer polls only between variables, so one variable
  of 6 × 525,600 values cannot be cancelled until it ends.
- **Teardown.** Export's destructor raises its stop flag. Tasks capture values and the flag's
  `shared_ptr`, never `this`. GD §3.4's teardown list gains, as step 0, "Export raises its
  stop". A write blocked on a hung network mount is accepted, as the queue's read is (step 3).
- **No wait anywhere.** The file chooser is the asynchronous `FileDialog` (D107), a progress
  toast's Cancel raises the flag, and no test sleeps.
- **Values cross by move.** Shared immutable data crosses as `shared_ptr<const T>`:
  `Displayed` (now with its plot series), compare members' displays, an export's snapshot and
  tables, a `ChartPicture`.

---

## 5. The chart pipeline (core and view)

### 5.1 `view::PlotSeries` and the drawing index (K1)

```cpp
// mov/view/plot_series.hpp
class PlotSeries {
 public:
  /// O(n log 8); run on the pool. A series with fewer than two value samples has no step.
  [[nodiscard]] static PlotSeries make(const core::TimeSeries& s);
  [[nodiscard]] std::span<const core::Time> times() const& noexcept;   // value samples only
  [[nodiscard]] std::span<const double> values() const& noexcept;      // finite, same length
  [[nodiscard]] const Runs& runs() const& noexcept;
  [[nodiscard]] std::optional<core::Time::duration> step() const noexcept;  // median step
  [[nodiscard]] const MinMaxIndex& index() const& noexcept;
  friend bool operator==(const PlotSeries&, const PlotSeries&) = default;
};
```

- **Packing.** Missing and Dry samples break runs anyway, so only value samples are kept, as
  two arrays. That costs 16 bytes a sample plus the index's ~3, about 10 MB for a year of
  1-minute data.
- **`MinMaxIndex`.** Level 0 holds one node per block of 16 values,
  `{double min, max; uint32 imin, imax}` (24 bytes). Each level above joins neighbouring nodes
  in pairs. The join takes the smaller value, the earlier index on a tie, and the same for the
  maximum: lexicographic on (value, index), so it is associative and commutative and needs no
  left and right accumulators.
  - `query(lo, hi)` scans the partial blocks at both ends with `ranges::min_element` and
    `ranges::max_element` (both return the first extreme), then joins at most two nodes per
    level.
  - Below 32 values it scans linearly.
  - `minmax_element` is never used: it returns the last maximum, against `Bucket`'s
    first-on-tie rule (`series_ops.hpp:126-133`).
- **`Runs`** is a type with private invariants: maximal index ranges `[lo, hi)` in the packed
  arrays, sorted, disjoint and non-empty, held as CSR ends. It also holds the gaps between
  consecutive runs, `gap[j] = times[lo(j+1)] − times[hi(j) − 1]`, with a max tree over them,
  so "the next gap of at least d after run j" is O(log r) (§5.3).
- **Gap rule (K2).** `PlotSeries::make` breaks the line between samples i and i + 1:
  - when either is not a value;
  - or when the step exceeds 3 × the local step: the larger of the medians of the 8 steps
    before and the 8 after (fewer near the ends; the other side alone when one side has none;
    no break by step with fewer than two value samples).

  Taking the larger median keeps a 60 → 15 minute cadence change, as USGS sites make inside
  one request, from breaking the line at the change. Each series has its own steps; nothing
  uses another series' step. Provisional, owner to confirm: Q2.
- **Where it lives.** `view::ShownSeries` gains `PlotSeries plot` beside its `TimeSeries`
  (C12). `display_series` builds it on the pool, and `Displayed` owns it once. A
  re-derivation for the zone only (same values) reuses the previous `PlotSeries`; a unit
  change rebuilds it.
- **Tests.** `MinMaxIndex::query` against brute force on seeded random data, with ties
  (first occurrence), and at sizes 0, 1, 15, 16, 17, 31, 32, 33. `make` against hand-made
  series:
  - Missing and Dry runs, alternating Missing;
  - a 60 → 15 → 60 minute cadence change (no break), and a 3 h outage in hourly data (a
    break);
  - one sample; equal times cannot reach a PlotSeries (`TimeSeries` refuses them).

### 5.2 Polylines: joins, cap, markers (K2)

For the grid's column duration `q` (§5.3), a frame forms each series' polylines before
summarizing:
1. The runs that overlap the window, found by binary search over the runs' ends.
2. **Join.** Starting at a run, the polyline extends to the run before the next gap of at
   least `q` (the gap tree's query). Every gap shorter than a column is joined, and every gap
   of a column or more is drawn. A joined gap draws as a vertical stroke at its column: this
   is an approximation, not a pixel-identical one.
3. **Cap.** If more than 256 polylines remain (a gappy series at a wide zoom), the narrowest
   gaps among them are joined until 256 remain (`nth_element` over their widths). Every gap at
   least as wide as the 256th widest is drawn. Provisional (Q2).
4. **Markers.** A polyline of one sample goes to the marker layer (`Tokens.chartPointSize`).
   After the cap there are at most 256 per series.

Bound: a gap of at least `q` cannot lie inside one column, so each column's samples belong to
one polyline. That gives at most n + 1 polylines before the cap and at most 256 after.

### 5.3 Column grid and M4 decimation

- **Columns.** `view::Columns` is a strong count, 1 to 65,536.
  `view::checked_count(double) -> std::optional<std::size_t>` is the one conversion from a
  floating width, rejecting NaN, infinities and out-of-range values. `ChartSurface` makes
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
- **`view::decimate(const PlotSeries&, const ColumnGrid&) -> Decimated`**: per polyline of
  §5.2, per column it meets, `first` (the range's first sample), `min`, `max` (the index) and
  `last`, with the distinct indices emitted in index order. A polyline cut by the window's
  edge also gets the sample just outside, so the line reaches the edge.

  ```cpp
  struct PlotPoint { core::Time t; double v; };
  struct Decimated {
    std::vector<PlotPoint> points;
    std::vector<std::size_t> ends;              // polyline k ends at ends[k]
    std::vector<PlotPoint> markers;             // one-sample polylines, at most 256
  };
  [[nodiscard]] std::optional<core::ValueRange> visible_range(const PlotSeries&, core::TimeRange);
  ```

  `visible_range` is one index query over the window (neighbours excluded). It feeds
  autoscale, which is a function of the window, not of the columns (§5.6).
- **Bounds**, for every input: at most 4 × (n + 1) + 2 points per series and at most 256
  polylines. The cost is O((n + 1) × (16 + log N) + p × log r) for N samples, r runs and p
  polylines.
- **Oracle.** Over `ColumnGrid`'s own edges, for each column ∩ polyline, `core::index_window`
  and `core::summarize` on the original `TimeSeries` give a `Bucket`. Its `first`, `min`,
  `max` and `last` (first occurrence on ties) must equal ours. C15 ports the bench to
  `ColumnGrid`, so the bench's own decimation is no longer an oracle: its floor and its
  closed last column differ (`m4.cpp:27-30, 61-64`).

### 5.4 Viewport and cursor

`view::Viewport` is a value: the data span (K8), the shown window, and the minimum span. The
minimum span is the larger of 10 × the smallest step among the shown series and 10 minutes,
and never more than the span: `min(minimum, span)`, so a one-sample chart is total. Every
operation keeps the window inside the span:
- `zoomed(Time anchor, double factor)`: the anchor keeps its place on screen. The factor is
  clamped to [1e-6, 1e6], and one that is not finite or not positive changes nothing. The new
  width is computed in `double` and clamped to [minimum, span] before it becomes a duration.
- `panned(Time::duration by)`: keeps the width and stops at the ends.
- `reset()` gives the whole span; `at_full_span()` asks whether the window is the span.
- `clamped_into(TimeRange span)`: keeps a narrower window, clamped into a grown span, and
  follows the span when at full span. A landing compare member uses it (§6.3).

The wheel factor is `1.0015^(−angleDelta.y)`, as in the bench; a pinch gives its scale; a drag
pans by its x translation as a share of the pane width. The tests use factors of 1e±300, NaN
and 0, and a zero-width span. They are runtime tests: `floor`, `ceil` and `llround` are not
`constexpr` in MSVC's STL or libc++ (P0533).

`view::Cursor = std::variant<NoCursor, PointerAt{Time}, KeyedAt{std::size_t sample}>`. A
keyed cursor steps the primary series' samples (§5.7). `hovering` and the crosshair's x exist
only at the QML edge.

### 5.5 Zones and time ticks (K4)

- **`view::ZoneOffsets`.**
  - Construction: `make(std::chrono::seconds initial, span<const Transition> transitions)
    -> expected<ZoneOffsets, ZoneError>` with `Transition{Time at; seconds offset;
    std::string abbreviation}`. `ZoneError` is `unsorted`, `offset_out_of_range` (beyond
    ±26 h) or `too_many` (over 100,000). The fuzzer builds it from bytes.
  - Offsets are in seconds: Africa/Monrovia was −0:44:30 until 1972, Europe/Amsterdam
    +0:19:32 until 1937, and Chicago's LMT is −5:50:36.
  - `local(Time)` adds the offset. `instants(LocalTime) -> LocalInstants =
    variant<Unique{Time}, Nonexistent{Time next_valid}, Ambiguous{Time earlier, later}>`.
  - `merge(const ZoneOffsets&) -> expected<ZoneOffsets, ZoneError>` joins two tables of one
    zone over different spans, for compare members.
- **`app::zone_offsets(QTimeZone, TimeRange)`** runs on the pool with the derivation. It takes
  the offset at the start from `offsetData` and the `transitions(from, to)` over the span ± 1
  day. When `hasTransitions()` is false, it builds one entry. Each period's abbreviation comes
  from Qt; when Qt gives none, or a numeric one, it is `UTC−05:00`, since Windows may not give
  "CDT". `app::ChartZone{QTimeZone zone; view::ZoneOffsets offsets}` is built for the chart's
  K8 span.
- **`view::time_ticks(TimeRange window, TickSpace space, const ZoneOffsets&) -> TimeTicks`**,
  with `TickSpace{double extent_px; double min_spacing_px}`. Each tick is
  `TimeTick{Time at; double x; TickLabel label; std::optional<seconds> offset}`.
  - **Steps:** 1, 5, 15, 30 minutes; 1, 3, 6, 12 hours; 1, 2, 7, 14 days; 1, 3, 6 months; 1,
    2, 5, 10, 20, 50, 100 years (a USGS daily record runs 146 years).
  - **Choosing a step:** take the smallest step whose shortest real instance is at least
    `min_spacing_px` wide. The shortest instance is the step minus the window's largest offset
    change for minutes and hours (a 3 h step across spring forward is 2 h), 23 h for a day,
    28 days for a month, 365 days for a year. `ui` measures `min_spacing_px` from a sample
    label's width plus `space4`.
  - **Anchoring** is absolute, never on the window's start:
    - minutes and hours on the local time of day (every step divides 24 h);
    - multi-day steps on the civil day number since 1970-01-01, mod k;
    - months on `year × 12 + month`, mod k; years on the year, mod k.
  - **The walk is in local civil time** (`std::chrono::year_month_day`, `hh_mm_ss`; no tz
    database). Each tick maps back through `instants`:
    - a `Nonexistent` time-of-day tick is skipped;
    - both instants of an `Ambiguous` one are drawn, each with its `offset` set, so `app`
      labels them "01:00 CDT" and "01:00 CST";
    - a day, month or year tick is at the day's first instant, which is local midnight or the
      first existing time after it (America/Santiago);
    - a day with no instant at all gets no tick (Pacific/Apia, 2011-12-30), and does not take
      the next day's.
  - **Labels.** `TickLabel` is `time`, `day`, `month` or `year`: within an hourly step a tick
    on a day boundary is a `day`, so every day change is named.
  - **Spacing.** After the walk, a tick closer than `min_spacing_px` to the last one kept is
    dropped, unless it outranks it (year > month > day > time), in which case the other one
    goes.
  - **Bounds.** At most `checked_count(extent / min_spacing) + 2` ticks, and the walk stops
    after a fixed number of steps whatever the input.
- **Wording.** `app` words each label with `QLocale` by kind (`HH:mm`, `MMM d`, `MMM yyyy`,
  `yyyy`). The zone's abbreviation for the window's right end is precomputed in
  `ZoneOffsets` ("CDT"; "CST/CDT" when the window crosses a transition), so no `QTimeZone`
  call runs per frame.

### 5.6 Axis keys, panes, autoscale, value ticks

- **`core::axis_quantity(QuantityId) -> QuantityId`**: `water_level_prediction` gives
  `water_level` and `wind_gust` gives `wind_speed`; every other quantity is itself. The switch
  names every quantity, so a new one does not compile until its axis is chosen, and a
  static_assert checks that a quantity and its axis have one canonical unit and one datum rule.
  The residual does not use it: its rule is narrower (observed minus predicted, in that order,
  and no wind speed minus gust), so `core::residual` is unchanged.
- **`view::axis_key(const SeriesMeta&, const StationRef& owner) -> AxisKey`**, a class with
  `quantity()`, `unit()`, `datum()` and a defaulted `==`, which is where D88's rule lives. Only
  `axis_key` makes one, so it never holds a prediction, nor STND as a `CommonDatum`:

  ```cpp
  struct NoDatum {};                                  // the quantity has none (wind, residual)
  struct CommonDatum { core::VerticalDatum datum; };  // compares from station to station
  struct StationDatum { StationRef station; };        // STND: one station's own zero
  struct UnsetDatum { StationRef station; };          // applicable, but the series names none
  using AxisDatum = std::variant<NoDatum, CommonDatum, StationDatum, UnsetDatum>;
  using AxisUnit = std::variant<core::Unit, UnsetUnit /* {StationRef station} */>;
  ```

  `core::comparable_across_stations(VerticalDatum)`, an exhaustive switch, tells `CommonDatum`
  from `StationDatum`. So a gauge's observed and predicted series share a pane, and so do wind
  speed and gust. The residual (`difference`, no datum) gets its own pane, as does direction.
  Two USGS gage heights (STND) at two sites never share one. Provisional, owner to confirm: Q8.
  - **Generic quantities.** `datum_applicable` is true of every generic quantity, so one without
    a datum has `UnsetDatum`, and two stations never share its axis. That holds for turbidity
    and every other USGS parameter outside the registry: safe, but Compare gives each site its
    own pane.
  - **Against the export.** The key is at least as strict as `io::assemble`: what a table
    refuses (`QuantityConflict`, `DatumConflict`, `UnitConflict`) never shares an axis, and a
    test checks it over every pair of the key table. A table is looser: its columns are
    labelled per station, so STND, an unset datum or an unset unit may repeat in it, and it
    converts units.
- **`view::axis_groups(span<const AxisKey>) -> vector<AxisGroup{AxisKey key; vector<size_t>
  series}>`** is a stable group-by in the order of first appearance: one pane per group, all
  on one time axis (D88: no dual y-axes). `view::member_panes(span<const MemberSeries>)`, with
  `MemberSeries{StationRef member; AxisKey key}`, is the same within each member, for Stacked
  (§6.3): a pane per member, or one per axis for a member whose series need several, since a
  pane has one value axis. The panel shows at most 3 panes, with a line naming the rest; the
  expanded chart shows all (Q8).
- **`view::PlotRange`** is finite, with `min < max` and `max − min > 64 × ulp(max(|min|,
  |max|))`. Only `autoscale` makes one. The width alone does not keep ticks apart (64 ulps
  over up to 1,000 intervals is a step below an ulp), so `value_ticks` also takes a step of
  at least 4 ulps of `max(|min|, |max|)`; with both, every tick is distinct.
  `fraction_of(value)` is exactly 0 at `min` and 1 at `max`; a difference that would pass the
  largest double is taken halved, so it is infinite only where the fraction itself is.
- **`view::autoscale(std::optional<core::ValueRange> visible) -> std::optional<PlotRange>`**
  is stateless. It is the join of the pane's shown series over the window
  (`visible_range`), padded 5 % on each side:
  - padding is clamped so the result stays finite (±1e308 data);
  - a flat or near-flat range (padded width at most 64 ulps) widens to ± one power of ten at
    the order of magnitude of its centre (`std::midpoint`, which keeps a subnormal centre),
    ±1 at 0, and at least 128 subnormal steps. The 64-ulp threshold stays: labels no longer
    depend on it, because the notation below keeps them apart at any width;
  - `nullopt` when nothing is visible. The surface keeps the last range
    (`value_or(previous)`), and its first frame with nothing visible uses [0, 1].
- **`view::value_ticks(PlotRange, TickSpace) -> ValueTicks`**, a class with `step()`,
  `first()`, `count()`, `notation()` and `values()`:
  - the step is the smallest of 1, 2, 2.5, 5 × 10^k of at least 4 ulps with
    `(ceil(max/s) − floor(min/s)) × min_spacing ≤ extent`, found by multiplying powers of ten
    (no `log10`) and searched linearly: the rule is not monotone in the step. Where the rule
    is met, adjacent ticks are at least `min_spacing` apart on screen, less the rounding of
    each tick to a double: two ulps of the range's magnitude, which is 8 % of a gap only for
    steps of a dozen ulps (a near-flat range at −1e308). `tick_intervals` is the exact
    floor of extent / spacing, computed in integers: the rounded quotient can count an
    interval that does not fit, by one at ordinary lengths and by hundreds at subnormal ones;
  - no step meets it in a pane too short for two labels: then the first step past the
    range's magnitude, at most one tick (three at ±1e308). When the rule's step has no
    multiple in the range but there is room for one label (`tick_intervals ≥ 1`), the step is
    the widest candidate with a multiple in it: [0.23, 2.23] with one interval shows "2";
  - tick i is `m × step` for `m` in `views::iota(first, first + count)`, so there is no
    `+= step` loop to stall. `first` and `count` come from a saturating conversion local to
    `view` (`detail::saturated_int64`, ±2^60, shared with the viewport's millisecond
    conversion); C3's `checked_count` is unsigned and returns `nullopt`, so it needs a signed
    sibling before the two can merge. The indices stay below 2^51 (asserted), and `count` is
    clamped to `max(tick_intervals + 1, 3)` inside `value_ticks`;
  - **`notation`** is a `LabelNotation = variant<FixedNotation{int decimals},
    ScientificNotation{int exponent; int significant}>`, chosen so no two adjacent labels
    read the same. Fixed takes the step's decimals (`max(0, −exponent)`, plus one for 2.5);
    labels are scientific when that is over 10 (a step below 1e-10, such as a residual of
    1e-13) or when |tick| reaches 1e15 (fixed labels at 1e308 are 309 digits of a computed
    step's rounding). Scientific labels carry each their own exponent and `significant`
    digits, from the largest tick's exponent to the step's last digit. Where two adjacent
    labels would still match, one digit more, then 17 significant digits, which tell any two
    doubles apart;
  - `view::reference_label(double, LabelNotation)` is the reference wording: `std::format`,
    so the "C" locale. `value_ticks` checks labels with it (into a buffer, no allocation), as
    do the tests and the fuzzer; `ui`'s localized `NumberLabel` writes the same digits;
  - the value labels, the grid and the painter draw the same ticks;
  - a `difference` pane also draws its zero line in `Tokens.axisLine`;
  - `fuzz_value_ticks` drives autoscale and value_ticks from bytes, including 5e15 ± 1 and
    1e-300; an aiming block makes near-flat ranges and mid-range interval counts common. It
    checks the properties, not the formula: the ladder form of the step, the count bound,
    ticks increasing, inside the range and in [0, 1] on it, every multiple present, the
    on-screen spacing where the rule is met, and all labels distinct. The unit tests also
    compare the step with a brute-force search at ordinary magnitudes.

### 5.7 Readout and facts

- `view::nearest(span<const core::Time> times, Time at, Time::duration tolerance) ->
  optional<size_t>` breaks ties to the earlier sample. It takes the shown `TimeSeries`'
  times, so a Missing or Dry sample there reads as such. The tolerance is per series: the
  larger of half a column and half that series' step. No sample within it is `nullopt`.
- The pointer drives the crosshair. From the keyboard it steps the samples of the primary
  series: the first shown series with a value in the window, else the first shown series.
  The window pans by half its width when the crosshair leaves it.
- `view::value_notation(const ValueTicks&) -> LabelNotation` is the ticks' notation with one
  digit more: at most 10 fixed decimals (as many as a tick label can have, so the readout never
  shows fewer than its axis) or 17 significant digits. `app` words values in it with `QLocale`
  and the unit symbol.
- `KeyedAt{sample}` is a bare index into the primary series. A content change or
  `clamped_into` can leave it past that series' end, and the type cannot prevent it, so `app`
  re-anchors it by time on every content change (C13).
- `view::chart_facts(const FactInputs&) -> vector<ChartFact>`, with `FactInputs{vector<bool>
  visible; TimeRange window; vector<optional<ValueRange>> panes}` and `ChartFact =
  variant<SeriesShown{size_t}, SeriesHidden{size_t}, WindowFact{TimeRange}, PaneRange{size_t
  pane, core::ValueRange}, PaneEmpty{size_t pane}>`, in reading order: shown series, hidden
  ones, the window, the panes. A pane's range is that of its data (what `autoscale` is given),
  not its `PlotRange`, which is padded and outlives the data it was made from. `app` words the
  facts for `Chart::description` (§7.5).

---

## 6. Application objects

### 6.1 `Chart` and `ChartSurface` (K5, K19)

**`app::Chart`** (QObject, GUI thread):
- **Content:** `ChartContent{vector<ChartSeries>; ChartZone zone; TimeRange requested}`, with
  `ChartSeries{shared_ptr<const view::ShownSeries> series; StationRef owner;
  variant<view::SeriesColor, view::CompareSlot> color; QString label}`. The series pointer
  aliases into its owner's `Displayed`, so nothing is copied.
  `setContent(ChartContent, ViewportPolicy)` takes a `ViewportPolicy = variant<Keep, Reset,
  Restore{view::Viewport}>`. `Keep` applies `clamped_into` the new span.
- **Visibility:** one `vector<bool>`, the only copy. `setVisible(i, bool)` and
  `visibilityChanged`. `SeriesListModel` drops its own `visible_` and reads and writes through
  `Chart`; so do compare rows.
- **Viewport:** one `view::Viewport`, shared by the surfaces. `Q_INVOKABLE`
  `zoomAt(fraction, factor)`, `panBy(fraction)`, `resetZoom()`. `atFullSpan` and `description`
  are properties. The description is updated when the viewport has been still for 500 ms
  (`TimerSource`), or at once on a keyboard move, never on every pan frame.
- **Surfaces:** `panel` and `expanded`, `CONSTANT` `ChartSurface*` members.

**`app::ChartSurface`** (QObject), one drawing:
- **Inputs:**
  - `active`; `setGeometry(SurfaceGeometry{widthPx, devicePixelRatio, minTickSpacingPx,
    paneHeightsPx})`, with the width taken from `LineLayer.plotArea`;
  - `setHover(double fraction)`, `clearHover()`, `stepCursor(int)`, `stepCursorByTick(int)`,
    `clearCursor()`.
- **Two levels of invalidation:**
  - level 1, for content, visibility, viewport, geometry or zone: lines, markers, autoscale,
    value ticks, time ticks, then level 2;
  - level 2, for the cursor: crosshair and readout only. A hover never refills a line.
- **Coalescing.** An input sets a dirty level and, if none is pending, arms a zero-delay
  `TimerSource` timer. The timer recomputes once per turn, while `active`, and notifies once.
  An input that arrives during a recompute (a `plotArea` change from a signal, say) only
  marks the next turn dirty.
- **Frame** (read-only, notified):
  - `window` (gadget: start and end in ms, `atFullSpan`);
  - `cursor` (gadget: kind, x, time);
  - `ticks` (`TimeTickListModel`: x, label; rows change in place, so delegates stay);
  - `panes` (`PaneListModel`: per pane its value ticks (y, text), its title line and its
    series rows);
  - `readout` (`ReadoutListModel`: label, letter, color index, value text, state);
  - `linesChanged(pane)`, with `lines(pane, series)` and `markers(pane, series)` returning by
    value (§3.2);
  - for `expanded`, `overviewLines(series)`, decimated over the whole span at the overview's
    width, recomputed on content and width only.
- **Costs** are recorded per stage (refill, ticks, readout) behind a test hook, as
  `ChartData::take_costs` does, so C15 and the tests can read them without timing in tests.

**`app::chart_picture(PictureInputs) -> ChartPicture`** is a pure function, run on the pool.
`PictureInputs` holds the content snapshot, the viewport, the page or image geometry in
device units, the DPI and the locale. `ChartPicture` is plain Qt Core values: panes with
rectangles, polylines and markers in page coordinates (decimated at the page's resolution),
tick and value labels with positions, legend rows and the title block. Colors are roles and
slots, never colors: `ui`'s painter maps them (§6.4).

Registration: `Chart`, `ChartSurface`, the list models and gadgets get `QML_FOREIGN` entries
in `src/ui/qml_types/chart_types.hpp`, beside `app_types.hpp`'s.

### 6.2 Details

- C12 makes `view::display_series` build `PlotSeries`, and `DisplayedSeries` keeps the
  residual's `core::ResidualErrc` instead of dropping it. C14 makes `derive_display` add the
  `ChartZone` for its inputs' zone (pool).
- `Details` gains `chart` (`CONSTANT Chart*`). `install(Ready)` sets its content from the
  `Ready`'s `Displayed` and its inputs' zone and units, which closes GD §11 item 8. The
  policies:
  - `Reset` for a new station or request;
  - `Keep` for a re-display in other units or another zone.
- `Details` keeps the viewport beside the last `Ready` it installed. A state other than
  `Ready` clears the content. `Cancelled`, which shows the last `Ready` again (GD §4.3),
  installs it with `Restore{viewport}`.

### 6.3 Compare (D59, D88; K18)

**Set.** `app::CompareSet` (`QAbstractListModel`) holds
`std::array<std::optional<Member>, 6>`, indexed by `view::CompareSlot`, with
`Member{MemberId id; view::MemberChoice choice}`.
- `view::MemberChoice` is `StationChoice`'s alternatives without `NoStation`
  (`view::as_member(StationChoice) -> optional<MemberChoice>`). The member's `StationRef` is
  derived from its choice, so there is no second copy to disagree.
- `MemberId` is a per-set counter that is never reused.
- `view::CompareSlot` is a strong 0–5 with `letter()` A–F. A member keeps its slot until it
  leaves, so a color follows its station, never its rank.
- `add(StationRef) -> expected<CompareSlot, AddRefused>`, with `AddRefused{full,
  already_member}`. It takes the lowest free slot. The choice is the `Query`'s current choice
  when the member is the selected station (the user's product and datum), else
  `view::start_choice(ref, coops)`. It is called from Details' "Add to compare", Shift-click
  and Shift+Enter in search.
- `remove(slot)` and `toggle(ref)`. A refused add changes nothing and is announced
  ("Compare holds 6 stations"). No undo (provisional, owner to confirm: Q10).
- `adopt(MemberId, SiteSeries)` applies `view::adopt_series`. A new CO-OPS catalog applies
  `view::relist` to every member.
- No set-wide datum switch, and no per-member edits in Phase 5 (provisional, owner to
  confirm: Q9). The set lives for the run (Q11).
- **Candidate.** While the panel is in Compare mode, a selected station that is not a member
  shows as the candidate row (Add, Details), and the set stays. `Selection` and `Details` are
  unchanged.

**Fetch seam (C11).** `app::StationFetch` is one station, one request and one `KeptChain`, with
the stall timer, the generation, the USGS two stages and the outcome signals.
`start(EditedRequest, core::Time now)` takes its request by value. An adopt sink
`(StationId, SiteSeries, core::Time now) -> EditedRequest` is called synchronously in the USGS
series stage. StationFetch reads the clock once for it and passes `now` in, so the request the
sink returns is resolved at the instant recorded with it (`sent().now`). With two arguments the
sink would read a clock of its own, and a Latest range could resolve at two instants. Then
`SelectionFetch` would see an edit where there is none and fetch again. The sink adopts (it never
returns `SeriesFirst`) and does not throw.
- `SelectionFetch` becomes the `Selection`/`Query` adapter over one `StationFetch`; its sink
  calls `Query::adopt`. Its tests and `[stress]` cases pass unchanged.
- `CompareFetch`'s sink calls `CompareSet::adopt`.
- **A fetch is never destroyed inside its own signals or sink.** Removal stops it at once
  and hands it to `deleteLater`.

**`app::CompareFetch`** holds one `StationFetch` per member:
- **Range.** The set's range is resolved once to a concrete `TimeRange`, with the `Clock`'s
  now, when the first member is added and on a range edit or a refresh. Members restart only
  when it changes; a member's Retry reuses it. Units and zone (`displayChanged`) bump the
  display generation and re-derive only.
- **Seed.** When the member is the selected station and Details holds a `Ready` for it, the
  set takes Details' resolved range. The member then adopts Details' `shared_ptr<const
  Displayed>` instead of fetching.
- **Results** are keyed by `(MemberId, display generation)`. A derivation that lands checks
  that its member still exists with that id, that the generation is current and that the
  member's own display inputs match (as `details.cpp:170-174`). Otherwise it is dropped.
- **Per-member state.** A member's failure, stall or cancel is its own row's state, with its
  own Retry. States are `CompareMemberState` (`Loading`, `Ready`, `Failed`, `Stalled`,
  `Cancelled`, `NotOffered`, `Unlisted`), the projection Details uses.

**Measure (K11).** `view::Measure{observed, predicted, residual}` is a closed enum
(provisional, owner to confirm: Q7).

```cpp
struct NoObservations {}; struct NoPredictions {};
struct ResidualUndefined { core::ResidualErrc why; };
using SitsOut = std::variant<NoObservations, NoPredictions, ResidualUndefined>;
[[nodiscard]] std::expected<std::size_t, SitsOut>
member_series(Measure, const DisplayedSeries&);
```

- Observed is the member's first observed series, else its first other series: a gauge-less
  prediction station shows its prediction.
- Predicted and Residual need the pair.
- A member that sits out stays in the set, dimmed, with its reason worded.
- Mixed quantities are allowed and fall into their own panes (Q8).

**`app::CompareChartFeed`** owns a `Chart` and sets its content from the ready members'
measure series, colored by slot:
- the content's zone is the merge of the members' `ZoneOffsets`;
- Overlay makes one pane per axis group, and Stacked one pane per member (`member_panes`);
- a member that lands or leaves uses `Keep`, so a zoomed window stays, clamped;
- the readout names each value's letter and datum.

The compare panel shows this chart. Expand in Compare mode opens the same chart in
`ExpandedChart`.

### 6.4 Export (K9, K13, K15–K17)

**Types** (`mov/view/export.hpp`):

```cpp
enum class DataFormat : std::uint8_t { csv, imeds, station_netcdf };
enum class ImageFormat : std::uint8_t { png, pdf };
[[nodiscard]] constexpr io::ExportFormat to_io(DataFormat) noexcept;  // exhaustive switch
enum class SeriesChoice : std::uint8_t { shown, all };
enum class RangeChoice : std::uint8_t { fetched, window };
struct StationScope {}; struct CompareScope {};
using ExportScope = std::variant<StationScope, CompareScope>;
struct DataExport { DataFormat format; SeriesChoice series; RangeChoice range; ExportScope scope; };
struct ImageExport { ImageFormat format; ExportScope scope; };
using ExportRequest = std::variant<DataExport, ImageExport>;
```

`io::ExportFormat::series_json` has no `DataFormat` (Q15).

**The summary and the plan.** At press, `app` takes an `ExportSnapshot`, all values:
- per station, the `core::FileStation` (id, name, position, provider token from the catalog)
  and the `shared_ptr<const DisplayedSeries>` (aliasing into `Displayed`);
- the visibility bits, the window and `now` from the `Clock`;
- the compare members that are not ready, with their state.

A change of selection or compare set during the export does not touch the snapshot.

`view::plan_export(const ExportRequest&, const ExportSummary&) -> expected<ExportPlan,
ExportProblem>` runs on the GUI thread over metadata only (`ExportSummary` is the snapshot's
metas, roles, daily flags and station refs; O(series)). The export dialog calls it to disable
a format and word why, and Export calls it again on the snapshot at press. `ExportPlan` has a
private constructor, so `app::Export` cannot be handed an unchecked request. The checks run in
this order:
1. `nothing_to_export`: no ready station has a series under `series`;
2. `daily_not_accepted`: daily values to a format without a daily writer (`accepts_daily`);
3. `duplicate_quantity{station, quantity}`: one station would put a quantity in two columns;
4. `imeds_one_series_per_station`: IMEDS with a station contributing more than one series;
5. `imeds_one_quantity`: IMEDS whose series are not all one quantity (an IMEDS block names
   datum and unit, not the quantity);
6. `imeds_mixed_datums`: IMEDS whose series are in two datum tokens (an IMEDS file names
   one datum and one unit, on its header line; provisional, Q29);
7. `netcdf_mixed_datums{quantity}`: station netCDF with one quantity in two datum tokens
   (provisional, Q23);
8. `netcdf_unit_conflict{quantity}`: station netCDF with one quantity in units that do not
   convert.

The plan says, per table, which `(station, series)` pairs go into it:
- **Station scope** makes one table, the CLI's shape, so the CLI goldens hold.
- **Compare scope** makes one table per export column key, in the members' order (K17). The
  key is `ExportColumnKey{QuantityId; optional<Unit>; optional<VerticalDatum>}`. It compares
  datum tokens, not `AxisDatum`: STND rows at two stations are each labelled truthfully in a
  file, though they cannot share a pane.
- **IMEDS and station netCDF** always make one table, so they refuse at checks 6 and 7.
  IMEDS's one table takes the first station's unit; `io::assemble` converts the others or
  refuses with `UnitConflict` (provisional, Q29).
- Skipped members are in the plan, with their state.

**Shaping and writing** run as one task, from the snapshot:
- `view::prepare_export(ExportPlan, ExportSnapshot) -> expected<PreparedExport,
  io::AssembleError>` makes, per table, `io::StationColumns` from the chosen series (display
  units, as the user sees them), then runs `io::assemble`. `RangeChoice::window` slices with
  `core::slice`.
- `io::assemble` gains `DuplicateQuantity{station, quantity}` in place of the `assert`,
  `QuantityConflict{station, token, first_station}` (two generic quantities with one token),
  and `DatumConflict{station, quantity, found, first_station, expected}` (one quantity in two
  datum tokens across a table); `UnitConflict` carries the two units and the first station the
  same way. The CLI words them all (`docs/cli.md`). `core::TableError` stays reachable:
  `DuplicateStationId` when one station id is in two members, so `plan_export` checks it and
  the app words it as the user's input, not as an internal error.
- CSV and IMEDS run on the pool (`run_guarded`): shape, then
  `io::write_csv(path, span<const StationTable>, stop)` or `io::write_imeds(path, table, …)`.
  CSV writes one header, then each table's rows, and each row carries its own datum; its
  precondition is that no station id is in two tables with one quantity token, unit and datum,
  which the export column key guarantees. IMEDS writes its one table: the header line names
  the file's one datum and unit, so a per-block datum cannot be written (provisional, Q29).
- Station netCDF shapes on the pool, then posts the `shared_ptr<const StationTable>` to
  `NetcdfQueue::write(table, path, now, stop)`, new, which runs `write_station_netcdf` on the
  queue. It converts to canonical units itself and reports `unit_converted`.
- The stop token reads both Export's flag and, on the queue, the task's own stop. Every task
  returns `expected<vector<io::Warning>, ExportError>`.

**Images (K13).**
1. At press, `ui` snapshots the chart's `PictureInputs` (§6.1) and its palette. The palette
   comes from `Tokens.palette(dark, highContrast)`, a function that takes an explicit theme,
   read through the engine; no palette is copied into C++.
2. Export runs `chart_picture` on the pool.
3. **PNG:** a ui-supplied producer, `move_only_function<expected<QByteArray,
   ImageExportError>(const ChartPicture&, core::StopToken)>`, runs on the pool. It paints
   with `ChartPainter` on a `QImage` (thread-safe per §2.1) at the chart's size × max(DPR, 2),
   in the theme as shown, and encodes PNG into a `QBuffer`.
4. **PDF:** the picture's continuation on the GUI thread paints with `ChartPainter` on a
   `QPdfWriter` over a `QBuffer`, through `end()`:
   - landscape, Letter where `QLocale::measurementSystem()` is imperial, else A4, at 300 dpi;
   - a title block: station or set, provider, range in the zone, datum, units, the app's name
     and version, the time made;
   - lines as paths and text as text, with Inter embedded;
   - always the light palette.

   C23 measures it through `end()`. Above 100 ms, QPrinter (PdfFormat, which may paint off
   the GUI thread) is an owner question, since it adds QtPrintSupport (provisional: stay on
   QPdfWriter, Q25).
5. The bytes are written on the pool by the same atomic write.

`app` never sees `QImage` or `QPdfWriter`: it runs the producer and receives bytes.
`ImageExportError` is `paint_begin_failed` or `encode_failed`.

**Lifecycle.** Export goes through these steps:
- **One at a time.** While an export runs, Export is disabled.
- **Progress.** After about 1 s a toast shows "Exporting…" with Cancel (D110's pattern,
  `TimerSource`). Cancel raises the flag.
- **The one continuation** releases the lock and turns the toast into the result:
  - done: the file name, with the writer's warnings worded in its details (`rows_omitted`,
    `value_reads_as_missing`, `unit_converted`; Phase 2 open item 8, provisional: Q19) and the
    skipped members ("D Shell Beach: still loading; not exported", Q24);
  - cancelled: "Export cancelled", with the target as it was;
  - failed: an error toast.
- **Wording.** `app::to_message` words every error: `io::Error`, `ImageExportError`,
  `io::AssembleError` (`TableError`, `UnitConflict`, `DatumConflict`, `DuplicateQuantity`) and
  `ExportProblem`. Two cases get their own sentence:
  - `io::target_replaced(error)`: "Saved <file>; the system could not confirm it reached the
    disk";
  - a rename refused on Windows because the target is open (a sharing violation, which C21
    checks under the xwin cross-check): "<file> is open in another program; close it and
    export again".
- **Paths.** The chooser's `QUrl` becomes a path through `toLocalFile().toStdU16String()`.
- **File names.** `view::file_stem(const StationRef&)` is one total function for file names
  and the PDF title (a project station, which has no provider, gives `project-<name>`).
  `export_file_name` proposes `<stem>-<YYYYMMDD>-<YYYYMMDD>.<ext>` (compare:
  `compare-<n>-stations-…`), with characters unsafe in a file name replaced.

---

## 7. User interface

### 7.1 The Details chart

`src/ui/qml/chart/ChartView.qml` replaces `ChartPlaceholder` in `DetailsPanel.qml`'s slot. It
takes `chart: Chart`, `surface: ChartSurface` and `lineLayer: Component` (K6), all required.
- **Layout.** One pane per group in a column, sharing x. The first pane is `Tokens.chartHeight`
  (160) tall, each further one `Tokens.chartPaneHeight` (96). Each pane is a `LineLayer`
  instance with the overlays over its `plotArea`.
- **Value labels (K12, provisional: Q4).**
  - `ValueLabels` is a `Repeater` of `NumberLabel`s at the pane's value ticks, in a gutter
    left of the panes.
  - The gutter is as wide as the widest label of every pane, so stacked panes line up.
  - Within one content the width only grows, so a pan never shifts the plot area; it is
    measured again on `Reset`.
  - No cycle: value ticks depend on the pane heights and the window, not on the width.
- **Overlays:**
  - `GridLines` in opaque `Tokens.gridLine` (Qt Graphs mis-blends translucent grid colors,
    D67);
  - the crosshair (`Tokens.crosshairWidth`, with dots at each series' value);
  - under the last pane, `TimeAxis` (ticks, labels, the zone's abbreviation).
- **Lines:**
  - observed `chartLineWidth` (2), others `chartSecondaryLineWidth` (1.5);
  - the predicted series dashed (`Tokens.predictedDash`, [4, 3]), so it is told from observed
    without color (P10; provisional: Q5);
  - a dimmed line is an opaque tint toward the surface.
- **`ReadoutCard`** is a small `RaisedSurface` beside the crosshair that flips sides at the
  pane's edge: the time in the zone, then a row per shown series (swatch or letter, label,
  value).
- **Pointer:**
  - hover moves the crosshair (level 2 only) and a drag pans;
  - Ctrl (⌘ on macOS) with the wheel, or a pinch, zooms about the pointer;
  - the plain wheel keeps scrolling the Details panel (provisional, owner to confirm: Q3);
  - a "Reset zoom" `IconButton` shows while zoomed.
- **Header.** Expand and Download are enabled once `Ready` (`DetailsFrame.qml:125-135`).

### 7.2 The expanded chart (D58)

`ExpandedChart.qml` sits in a `ModalHost` over the window, inside `space6` margins. It shows
the same `Chart` on its `expanded` surface: the panel's surface goes inactive while it is
open, and the viewport carries both ways. The layout comes from A2 (§0.4):
- **Header:** the chart's title, the station or set, the unit line; Overlay | Stacked
  (`SegmentedControl`, compare only); Table (a checkable `IconButton`); Export (opens the
  export dialog on this chart); Close.
- **Legend column:** each series or member with its swatch or letter, label and the value at
  the cursor; the chips toggle visibility through `Chart`.
- **Panes** share the height, each at least 120.
- **`OverviewBrush`** (`Tokens.overviewHeight`, 64) is a `LineLayer` instance with
  `pane: -1`.
  - The window shows as a band with an accent border of 2 and handles of 8 × 26.
  - Dragging the band pans, dragging a handle resizes, and a click outside the band centres
    the window there.
  - The brush is pointer-only; the pane's keys do the same (§7.5).
  - It is only in the expanded chart (provisional: Q18).
- **Table view** (C20): the visible window's samples, one row per time of the merged times (a
  k-way `set_union`, on the pool, latest open wins) and a column per shown series, with cells
  found by `lower_bound`, not a dense table.
  - A virtualized `ListView` of `NumberLabel` rows; one tab stop; ↑ ↓ move a row and announce
    it.
  - First to cut if Phase 5 runs late (provisional: Q17).
- **Escape** first clears a keyboard crosshair, then closes; focus returns to Expand
  (`ModalHost`).

### 7.3 Compare panel and map

- **Panel.**
  - With one member or more, `DetailsFrame`'s header gains `Station | Compare n`
    (`SegmentedControl`).
  - Compare mode shows the measure (`SegmentedControl`: Observed, Predicted, Residual), the
    member list, the candidate row, and `ChartView` on `CompareChartFeed`'s chart (Overlay,
    at most 3 panes).
  - At 5 and 6 members the rows become two-column chips (GM-A4).
- **Rows.**
  - Each row has a letter badge, the name, provider · datum · interval, the peak value and
    time, a state (loading, failure with Retry, "sits out: no predictions"), show/hide and
    remove.
  - The list is one tab stop: ↑ ↓ move, Space shows or hides, Delete removes, Enter
    highlights the line and the marker, Ctrl+Enter opens the member's Details.
  - A row is named like "B, Shell Beach LA, NOAA CO-OPS, MLLW, peak 1.06 m at Sep 11 19:00,
    shown".
- **Candidate row.** Dashed, with the hollow letter it would take and Add and Details buttons.
  At 6 members Add is disabled with the reason, announced.
- **Map.**
  - `MapPointer::tapAt` gains the modifiers: Shift toggles membership, a plain tap selects as
    now.
  - `MapMarks` adds a compare source, one feature per member with its slot.
  - Each feature draws a ring in the slot color and a letter sprite (made by `GlyphSprite`
    per theme and pixel ratio, as G7a's map layers make the catalog's), above the catalog
    markers; the highlighted member's ring is filled.
- **Search.** Shift+Enter adds the current row (`StationSearch::addToCompare(row)`).
- **Announcements:** "Pilots Station East added to compare as E"; "Compare holds 6
  stations"; each member's fetch ending, as GD §4.6.

### 7.4 Export dialog

`ExportDialog.qml` (`DialogFrame`) opens from Download, from the expanded chart's Export and
from the brand menu's Export (enabled in Phase 5). It offers:
- scope (this station, or the compare set when Compare is shown);
- format (CSV, IMEDS, station netCDF, PNG, PDF), with a refused format disabled and worded
  through `plan_export`;
- for data formats, series (shown or all) and range (fetched or visible window).

Export opens `FileDialog` in save mode with `export_file_name`, and its `accepted` starts the
export. The dialog closes at once and the toast takes over (§6.4).

### 7.5 Keyboard, accessibility, tokens

**Keys.** A pane column is one tab stop, with the focus ring on its frame:
- ← → move the crosshair one sample of the primary series; Shift ← → one tick step;
- + and = zoom in about the crosshair, else the centre; − zooms out; 0 resets;
- Page Up and Page Down pan by half the window; Home and End go to the span's ends;
- Enter in the panel opens the expanded chart; Escape clears the crosshair.

**Accessibility.**
- The pane column is `Accessible.Chart`, named "<title> chart, <station or set>".
- It is described by `Chart::description`: the series (and the hidden ones), the window in
  the zone, and each pane's range ("Observed from −0.12 m to 1.25 m"). These are
  `chart_facts` worded in `app`.
- Each keyboard move of the crosshair announces the readout politely ("Sep 11 19:00 CDT:
  Observed 1.25 m, Predicted 0.98 m"). Hover does not announce.
- Every text is a `TextLabel` or `NumberLabel` (S10: house text components only, plain text,
  gated), value labels included. The harness's plain-text check walks the chart (P7).
- The Table view is the readable alternative to the lines.

**Tokens** (`Tokens.qml`; values from A2, §0.4):

| Token | Light / dark | High contrast |
|---|---|---|
| `chartLineWidth`, `chartSecondaryLineWidth` | 2, 1.5 | 3, 2.5 |
| `crosshairWidth` | 1 (`textTertiary`) | 2 |
| `predictedDash` | [4, 3] | [4, 3] |
| `chartPointSize` | 4 | 5 |
| `chartPaneHeight`, `overviewHeight` | 96, 64 | |
| `brushHandleWidth`, `brushHandleHeight` | 8, 26 | |
| `compareSlots` | `projectPalette` slots 0–5 (GM's hues) | |
| `gridLine` | as now | `axisLine` |

`Tokens.palette(dark, highContrast)` returns the chart colors for an explicit theme. The
painter uses it, so PDF's light colors come from the same source as the screen's.

The contrast test (`tests/ui/test_tokens.cpp`) gains every line color at 3:1 against
`surfaceSolid` (SC 1.4.11), in both themes and in high contrast. A series color that fails
has its OKLab lightness moved until it passes, by D96's rule (provisional, owner to confirm:
Q5); the light `predicted` and the light amber of `seriesColors` are the known cases. The
compare slots keep D56's palette, and identity rests on the letter beside every line (legend,
readout, line end), as GM proposed (provisional: Q6).

---

## 8. Testing

| Tier | What | Label |
|---|---|---|
| `core` | `axis_quantity` and `comparable_across_stations` tables; residual unchanged | every preset; 90 % gate |
| `view`: kernel | `MinMaxIndex` against brute force (ties, block edges); `ColumnGrid` absolute edges, pan stability (same edges after a pan by whole columns), negative times, extreme spans, `Columns` bounds (`STATIC_REQUIRE`); `PlotSeries` packing, runs, the local gap rule across a cadence change, alternating Missing; `decimate` against the `core::summarize` oracle over the grid's edges; join property (every drawn gap ≥ `q`, every joined one < `q`); cap property (the 256 widest gaps drawn); point and polyline bounds on the adversaries; markers | every preset; 90 % gate |
| `view`: axes, ticks | `Viewport` anchor under zoom, clamps, `min(minimum, span)`, factors 1e±300, NaN, 0, zero-width span, `clamped_into`; `ZoneOffsets::make` errors; `time_ticks` over hand-made tables for UTC, America/Chicago (both transitions), America/Santiago (midnight skipped), Australia/Lord_Howe (30-minute DST), Asia/Kathmandu (+05:45), Africa/Monrovia (−0:44:30), Pacific/Apia 2011 (a skipped day), a zone with no transitions, a 146-year window, every step, absolute anchoring under a pan, no two ticks closer than `min_spacing`, the tick bound; `value_ticks` steps, 5e15 ± 1, 1e-300, ±1e308, the decimals cap; `autoscale` all-Missing and flat; `nearest` ties; `axis_key` table (STND at two stations, unset units), and against `io::assemble`'s conflicts; `axis_groups`, `member_panes`; `chart_facts` | every preset; 90 % gate |
| `view`: compare, export | `as_member`; `member_series` per `SitsOut`; `plan_export` for each problem in the pinned order (a request with two problems reports the first); compare plans grouped by column key; `prepare_export` of a mixed-datum compare set, written by io and read back with each member's datum; `to_io` exhaustive; `file_stem` for every `StationRef` kind | every preset; 90 % gate |
| `io` | `assemble` and `in_system` moved with their tests; `DuplicateQuantity`, `QuantityConflict`, `DatumConflict`, `UnitConflict`; multi-table CSV goldens; CLI goldens byte-identical | every preset |
| Fuzz | `fuzz_decimate` (bytes → times, Missing patterns, window, columns: bounds held); `fuzz_time_ticks` (bytes → `ZoneOffsets::make`, window, width); `fuzz_value_ticks` (bytes → autoscale, value_ticks): no crash, no UB, bounds held | `fuzz` preset |
| `app` | `zone_offsets` against `QTimeZone` for the zones above, with the abbreviation fallback; `ChartSurface`: `setHover` leaves the `linesChanged` count alone, n inputs in one turn give one recompute, a re-entrant geometry change is deferred, an inactive surface does nothing; `ViewportPolicy` cases; visibility through `Chart` only; `Details::chart` per state, `Cancelled` restore; `StationFetch` (the moved tests, unchanged); `CompareSet` slots, cap, refusals, adopt and relist; `CompareFetch` with `FakeTransport` and `ManualTime`: members independent, a failure isolated, the range resolved once, units refetch nothing, removal cancels (`live_jobs() == 0`), remove and re-add into the same slot mid-derivation (no stale landing), seed from Details (no request sent), seven multi-unit CO-OPS jobs at `max_in_flight` 2 with no spurious Stalled at 120 s, `[stress]` with members added and removed at random, a member removed from its outcome slot; `Export`: every format into scratch directories, each `plan_export` refusal, cancel before and during the write (target unchanged, lock released, toast "cancelled"), Export destroyed mid-write (target unchanged, no temp file left), a read-only target, skipped members listed, warnings and `target_replaced` worded, the 1 s toast | `qt`, every CI OS; 80 % gate |
| QML | `QuickHarness` with `StubLineLayer` (K10): keys of §7.5, focus ring, tab order, the accessibility tree (role Chart, name, description), announcements; gutter width shared across panes and stable under pan; expanded chart open, Escape twice, focus return; brush drag; compare list keys and names; candidate row; export dialog and its disabled formats; plain text over each | `qt` |
| GUI | Xvfb and Mesa with Qt Graphs: a line's color at a sample; the background at a gap wider than a column; a stroke through one narrower; markers; the crosshair pixel; dark theme; high-contrast width; residual pane stacked; Overlay and Stacked; compare rings and letters on the map; PNG export decoded (size, a line pixel); PDF export: the plot is paths (no image object in the file), page size by locale, the title's text present; the plain-text check over Qt Graphs' items; screenshots saved for review (D85) | `gui` |
| Bench | `tools/bench/chart_bench` on `PlotSeries` and `view::decimate`; refill and `gui` p50/p95; the adversaries; 6 × 87,600 (a 6-minute year) in overlay and 6 stacked panes; 2,000 idle + 5 active lines (P1); reported, not judged | run by hand, Release |

No test asserts a duration. Qt tests turn the loop only through `drive_until`. A test that
waits for Qt Graphs' asynchronous shape waits inside `drive_until` for the inner shape's
`status` (P5), else for the second `frameSwapped`; it never sleeps.

---

## 9. Work packages

Each package is one agent's work. It ends with the quick gate green and is reviewed by its
listed reviewers before merge.

**Sizes** use GD's notation: S ≤ 1.5 days, M 2–3.5, L 4 or more. They count elapsed agent
days with review and fix rounds, calibrated on Phase 4: G packages took 2.5 to 4.5 days
(GD §9). No package is L; those that would have been are split.

**Reviewers** follow CLAUDE.md's roster: conor-hoekstra and neckbeard-nate for decimation and
export (performance claims measured); ben-deane for types; bryce-lelbach for threads;
architecture-clarity-reviewer (lead) for app and QML; uncle-bob-martin for readability.

| WP | r1 | What | Files | Tests | Reviewers | Depends | Size |
|---|---|---|---|---|---|---|---|
| C1 | C1 | Qt Graphs probe: §2.4's P1–P10; `mov_ui_qml` links Graphs; records the answers in §2.4 | `tests/ui/test_graphs_facts.cpp`, its QML; `src/ui/CMakeLists.txt` | the probe itself (`gui`, `qt`) | neckbeard-nate (lead), architecture-clarity-reviewer | — | S (1.5) |
| C2 | (C12) | Qt Graphs in the packages (§3.3): modules, libraries, licenses, `--self-test=render` bare chart | `packaging/`, `tools/fetch_qt_licenses.py`, `src/ui/self_test.cpp` | package smoke on Linux (macOS and Windows in CI) | neckbeard-nate (lead), jason-turner | C1 | S (1.5) |
| C3 | (C2, C3) | `MinMaxIndex`, `Columns`, `checked_count`, `ColumnGrid` (§5.1, §5.3) | `mov/view/min_max_index.hpp`, `column_grid.hpp` | brute force, `STATIC_REQUIRE` grid | conor-hoekstra (lead), neckbeard-nate, ben-deane | — | S (1.5) |
| C4 | (C3, C5) | `PlotSeries::make`: packing, steps, the local gap rule, `Runs` with its gap tree; `nearest` (§5.1, §5.7) | `mov/view/plot_series.hpp` | §8 kernel rows for `PlotSeries` | conor-hoekstra (lead), ben-deane, neckbeard-nate | — | M (2) |
| C5 | (C3) | `decimate`: joins, cap, markers, `visible_range`; oracle, bounds, adversaries; `fuzz_decimate` (§5.2–5.3) | `mov/view/decimate.hpp` | oracle, properties, fuzz | conor-hoekstra (lead), neckbeard-nate | C3, C4 | M (2) |
| C6 | (C4) | `ZoneOffsets` (make, instants, merge), `time_ticks`; `fuzz_time_ticks` (§5.5) | `mov/view/zone_offsets.hpp`, `time_ticks.hpp` | §8 tick rows | ben-deane (lead), conor-hoekstra, neckbeard-nate | — | M (2.5) |
| C7 | (C4, C5) | `PlotRange`, `autoscale`, `value_ticks`, `value_decimals`, `TickSpace`; `Viewport`, `Cursor`; `fuzz_value_ticks` (§5.4, §5.6) | `mov/view/value_axis.hpp`, `viewport.hpp` | §8 axis rows | ben-deane (lead), neckbeard-nate, jason-turner | — | M (2) |
| C8 | (C5, C7) | `core::axis_quantity`, `core::comparable_across_stations`; `AxisDatum`, `AxisKey`, `axis_key`, `axis_groups`, `member_panes`; `chart_facts` (§5.6–5.7) | `mov/core/quantity.hpp`, `datum.hpp`, `mov/view/axis_key.hpp`, `chart_facts.hpp` | tables | ben-deane (lead), conor-hoekstra | — | S (1.5) |
| C9 | C6 | `io::assemble` and the moved types (§3.1), `DuplicateQuantity`, `QuantityConflict`, `DatumConflict` and `UnitConflict` with what their messages name; multi-table `write_csv` (IMEDS stays one table, provisional Q29); the CLI calls them; `docs/cli.md` wording | `mov/io/series_table.hpp`, `src/io/…`, `src/cli/series_output.*` | moved tests, goldens identical, new goldens | neckbeard-nate (lead), uncle-bob-martin, sean-parent | — | M (2.5) |
| C10 | C7 | `CompareSlot`, `MemberChoice`, `Measure`, `SitsOut`, `member_series`; export types, `plan_export` (pinned order, with `imeds_mixed_datums` and a duplicate station id), `prepare_export`, `file_stem`, `export_file_name` (§6.3–6.4) | `mov/view/compare.hpp`, `export.hpp` | §8 compare and export rows | ben-deane (lead), architecture-clarity-reviewer, neckbeard-nate | C8, C9 | M (2.5) |
| C11 | C8 | `StationFetch` seam: request and now at `start`, adopt sink `(id, SiteSeries, now)`, deferred destruction, one outcome per generation (`cancel()` with nothing loading does nothing); `SelectionFetch` over it (§6.3) | `mov/app/station_fetch.hpp`, `selection_fetch.*` | moved tests unchanged; the stale drop from a stop inside `keep()`, the `stage_` guard, the stall across the USGS stage switch, one request twice; `[stress]` (jobs, gate-paced, cache hits; `MOV_STRESS_SEED`) `--repeat until-fail:200`; it does not reach QTBUG-151272's path | bryce-lelbach (lead), ben-deane, neckbeard-nate | — | M (2.5) |
| C12 | (C10) | `ShownSeries` carries `PlotSeries`; `display_series` builds it; `DisplayedSeries` keeps the residual error; zone-only reuse (§5.1, §6.2). `Runs` and `step()` depend only on the times and on which samples are values, not on the values, so a unit change can reuse them and repack the values alone | `mov/view/series_display.hpp`, `src/app/displayed.cpp` | view and app rows for the change | ben-deane (lead), bryce-lelbach | C4 | S (1) |
| C13 | C9 | `Chart`, `ChartSurface` (two levels, coalescing, panes, frame, cost hook), list models, gadgets, `chart_picture`, `zone_offsets`, wording; `chart_types.hpp`; `SeriesListModel` reads visibility through `Chart`; the keyboard cursor holds a bare sample index (`KeyedAt`) that a content change can leave out of range, so C13 re-anchors it by time (§5.7) | `mov/app/chart.hpp`, `chart_surface.hpp`, `chart_picture.hpp`; `src/ui/qml_types/chart_types.hpp` | §8 `app` rows for the chart, over hand-built content | architecture-clarity-reviewer (lead), bryce-lelbach, uncle-bob-martin | C5, C6, C7, C8, C12 | M (3) |
| C14 | C10 | Details feeds the chart: `Details::chart`, `ChartZone` in `derive_display`, policies, `Cancelled` restore; GD §11 item 8 | `mov/app/details.hpp`, `details.cpp` | §8 `app` rows for Details | architecture-clarity-reviewer (lead), bryce-lelbach | C13 | S (1.5) |
| C15 | C11 | Bench on the shipped kernel: port to `ColumnGrid`, adversary and compare scenarios, idle lines; dev-host K3 numbers recorded here; the GH1 scenario for the owner | `tools/bench/chart_bench/` | bench runs (by hand) | neckbeard-nate (lead), conor-hoekstra | C5 | S (1.5) |
| C16 | (C12) | `LineLayer`, `GraphsLineFeeder`, `StubLineLayer`, the injection from `Main` (§3.2) | `src/ui/qml/chart/LineLayer.qml`, `src/ui/chart/graphs_line_feeder.*`, `tests/ui/qml/StubLineLayer.qml`, `Main.qml`, `Shell.qml` | harness (stub), GUI (a line, a gap, markers) | architecture-clarity-reviewer (lead), neckbeard-nate, bryce-lelbach | C1, C13 | M (2.5) |
| C17 | (C12) | `ChartView` in Details: panes, `ValueLabels` gutter, `GridLines`, `TimeAxis`; chart tokens and contrast cases; `Tokens.palette` | `src/ui/qml/chart/*.qml`, `DetailsPanel.qml`, `Tokens.qml`, `tests/ui/test_tokens.cpp` | harness (structure, a11y tree, gutter), GUI pixels (dark, high contrast) | architecture-clarity-reviewer (lead), uncle-bob-martin, neckbeard-nate | C14, C16 | M (2.5) |
| C18 | C13 | Interaction: crosshair, `ReadoutCard`, hover, drag, Ctrl-wheel, pinch, keys and announcements (§7.5), Reset zoom, settled description | `src/ui/qml/chart/*.qml` | harness keys and announcements, GUI crosshair | architecture-clarity-reviewer (lead), uncle-bob-martin, bryce-lelbach | C17 | M (3) |
| C19 | C14 | `ExpandedChart`, `OverviewBrush` (a second `LineLayer`), legend at the cursor, Expand enabled, the panel surface inactive while open, focus return | `src/ui/qml/chart/ExpandedChart.qml`, `OverviewBrush.qml` | harness, GUI | architecture-clarity-reviewer (lead), uncle-bob-martin | C18 | M (3) |
| C20 | C15 | Table view: merged times on the pool, the lazy row model, `ChartTable.qml`. First to cut | `mov/app/chart_table_model.hpp`, `ChartTable.qml` | app (merge, stale drop), harness keys | architecture-clarity-reviewer (lead), bryce-lelbach, conor-hoekstra | C19 | M (2) |
| C21 | C16 | `app::Export`: snapshot, plan proof, one task per export, stop flag, the one continuation, `NetcdfQueue::write`, toasts, wording, teardown step 0 | `mov/app/export.hpp`, `export.cpp`, `netcdf_queue.hpp`, `to_message.*`, `app_services.hpp` | §8 `app` rows for Export | bryce-lelbach (lead), architecture-clarity-reviewer, neckbeard-nate | C10, C14 | M (3) |
| C22 | C17 | `ExportDialog`, `FileDialog` save, Download and the brand menu's Export enabled | `src/ui/qml/ExportDialog.qml`, `DetailsFrame.qml` | harness: formats disabled and worded, focus | architecture-clarity-reviewer (lead), uncle-bob-martin | C21 | M (2) |
| C23 | C18 | Images: `ChartPainter` (QImage and QPdfWriter), the PNG producer, PDF on the GUI thread through `end()` (measured), the byte-write entry | `src/ui/chart/chart_painter.*`, `mov/app/export.hpp` | GUI: PNG decoded, PDF paths, page size, title | neckbeard-nate (lead), architecture-clarity-reviewer, bryce-lelbach | C13, C17, C22 | M (3) |
| C24 | C19 | `CompareSet`: slots, `MemberId`, add and refusals, adopt, relist, candidate, the panel's mode state. No network | `mov/app/compare_set.hpp` | §8 `app` rows for the set | ben-deane (lead), architecture-clarity-reviewer, uncle-bob-martin | C10 | M (2) |
| C25 | C20 | `CompareFetch` over `StationFetch`: range once, seed, member ids and generations, states, deferred destruction, `[stress]` | `mov/app/compare_fetch.hpp` | §8 `app` rows for the fetch; measure the stall clock against the gate. Six NDBC members with yearly files of about 24 s each must not end `Stalled`: the stall clock runs from the request, and a member queued behind its siblings at NDBC's one in flight reports no progress. If they do, exclude gate wait from the stall (the job reports its admission), an owner question | bryce-lelbach (lead), ben-deane, neckbeard-nate | C11, C12, C24 | M (3) |
| C26 | C21 | `CompareChartFeed`: measure, Overlay and Stacked panes, zone merge, `Keep` on landing, letters in the readout | `mov/app/compare_chart_feed.hpp` | app over hand-built members | architecture-clarity-reviewer (lead), conor-hoekstra, uncle-bob-martin | C13, C25 | M (2) |
| C27 | C22 | Compare panel (§7.3): mode switch, rows, chips, candidate row, Add to compare, Shift-click (`tapAt` modifiers), Shift+Enter, announcements | `src/ui/qml/ComparePanel.qml`, `map_pointer.*`, `station_search.*` | harness keys, names, announcements | architecture-clarity-reviewer (lead), uncle-bob-martin, bryce-lelbach | C17, C26 | M (3) |
| C28 | C23 | Compare marks: the compare source, rings and letter sprites, highlight | `src/app/map_marks.*`, `src/ui/qml/StationMapStyle.qml` | GUI pixels of a ring and a letter | architecture-clarity-reviewer (lead), bryce-lelbach, neckbeard-nate | C24 | M (2) |
| C29 | C24 | Compare in the expanded chart (Overlay \| Stacked) and compare-scope export (grouped tables, skipped members) | `ExpandedChart.qml`, `ExportDialog.qml`, `export.cpp` | harness, app (mixed-datum compare export read back) | architecture-clarity-reviewer (lead), neckbeard-nate | C19, C22, C26 | M (2) |
| C30 | C25 | Project stations in the chart: a project station's series (from memory, no fetch) become `Details`' display; a project station can join the set | `src/app/details.cpp`, `compare_set.cpp` | app | architecture-clarity-reviewer (lead), ben-deane | C14, G13 | S (1) |
| C31 | C26 | Phase integration: screenshots, C15's and C23's numbers recorded, an accessibility sweep, the §12 check, then the phase-end reviews (architecture-clarity-reviewer on the whole diff, documentation-reviewer and prose-editor on `docs/` and public headers) | — | the full gate | (as listed) | all | M (2) |
| C-P | new | Pool decimation, only if K3's trigger fires (§4) | `chart_surface.*` | app: one task in flight, latest wins, stale frame shown | bryce-lelbach (lead), neckbeard-nate | C18 and the trigger | M (2) |
| C-R | C-R | Own line renderer, only if GH1 fails (§2.5), in two packages | `LineLayer.qml`'s inside, a `QQuickItem` if `Shape` fails | GUI pixels, bench | neckbeard-nate (lead), bryce-lelbach (render thread), architecture-clarity-reviewer | C16, C19 and the verdict | M (2.5) + M (2) |

**Schedule** (earliest start and finish in days, unlimited agents):

| WP | Start–finish | WP | Start–finish | WP | Start–finish |
|---|---|---|---|---|---|
| C1 | 0–1.5 | C12 | 2–3 | C23 | 13.5–16.5 |
| C2 | 1.5–3 | C13 | 4–7 | C24 | 5–7 |
| C3 | 0–1.5 | C14 | 7–8.5 | C25 | 7–10 |
| C4 | 0–2 | C15 | 4–5.5 | C26 | 10–12 |
| C5 | 2–4 | C16 | 7–9.5 | C27 | 12–15 |
| C6 | 0–2.5 | C17 | 9.5–12 | C28 | 7–9 |
| C7 | 0–2 | C18 | 12–15 | C29 | 18–20 |
| C8 | 0–1.5 | C19 | 15–18 | C30 | after G13 |
| C9 | 0–2.5 | C20 | 18–20 | C31 | 20–22 |
| C10 | 2.5–5 | C21 | 8.5–11.5 | | |
| C11 | 0–2.5 | C22 | 11.5–13.5 | | |

About 67 agent-days, without C-P and C-R.

**Main critical path**, 22 days:
`C4 → C5 → C13 → C16 → C17 → C18 → C19 → C29 → C31` (2 + 2 + 3 + 2.5 + 2.5 + 3 + 3 + 2 + 2).

**Compare path**, 15 days to the panel:
`C9 → C10 → C24 → C25 → C26 → C27` (2.5 + 2.5 + 2 + 3 + 2 + 3). It finishes at day 15, against
C31's start at 20: 5 days of slack (C29 needs only C26, done at 12). Compare no longer waits
for Details (C25 needs C12's derived type, not C14), so it is no longer co-critical. It
becomes critical if C25 to C27 run 5 days over together, or if fewer than three agents run at
once: 67 days over three agents is about the main path's 22.

**Export path:** `C21 → C22 → C23` finishes at 16.5, 3.5 days before C31; C29 needs only C22 (13.5).

C-P, if triggered, runs beside C19 (from day 15) and is off the path. C-R starts on the
verdict; it delays C31 by up to 4.5 days if the verdict comes late.

**Cut order** if the phase runs late: C20 (Table view), then C30 (to Phase 6), then C28
(members are told apart by the panel only).

---

## 10. Risks

| Risk | Mitigation |
|---|---|
| GH1 fails on a target | §2.5: C-R swaps `LineLayer`'s inside only; the bench is an upper bound for the app |
| Qt Graphs' internals differ from §2.4's assumptions | C1 first; each P row names its fallback; the stub layer for `qt` tests (K10) |
| Many `LineSeries` for gappy data | the duration join, the cap of 256 per series, clearing only last frame's lines; C1 measures idle lines (P1), C15 a gappy year |
| GUI-thread frame too slow on a real machine | K3's measured trigger and C-P; the cost hook makes it visible |
| Qt Graphs shows a refilled line a frame late | accepted for any thread (K3); tests wait for shape status or the second frame |
| The join approximation hides a real short outage | only below one column's duration, and it shows as a vertical stroke; the Table view and the readout show the gap; Q2 |
| DST and odd offsets in ticks | `view` cases per zone shape (§8), seconds-precision offsets, fuzzed `ZoneOffsets::make` |
| Floating-point edge cases stall the GUI thread | `PlotRange` invariant, ticks by index, `checked_count`, `fuzz_value_ticks` |
| Compare export mislabels datums | K17's grouping, `DatumConflict` in `assemble`, a read-back test |
| An export sticks (lock or toast) after a cancel | K16: no future cancel, one continuation, tests for each path |
| `QPdfWriter` paint time on the GUI thread | the picture on the pool; only the paint on the GUI thread, measured through `end()` in C23; Q25 |
| Packages miss a Qt Graphs dependency | C2 right after C1, with the self-test chart and smoke test |
| Compare is large and touches the fetch | `StationFetch` extracted first with unchanged tests (C11); its own path with slack |
| Compare colors overlap the provider and project colors | letters everywhere (Q6) |
| 6.11.3's `cancelChain` hang (QTBUG-151272) | `StationFetch` keeps GD §3.4 rule 2 (a kept chain is the provider head plus one GUI stage); `[stress]` in C11 and C25 |

---

## 11. Questions for the owner

Each has the provisional answer Phase 5 builds on (D112). An answer that differs changes the
named package only.

| # | Question | Provisional answer | Changes |
|---|---|---|---|
| Q1 | Build the chart on Qt Graphs before GH1's verdict? | Yes, behind `LineLayer` (K6); C-R only if GH1 fails (§2.5) | C-R |
| Q2 | When does a line break, and how exact is it? | At Missing and Dry samples, and at a step over 3 × the local step (the larger of the 8-step medians either side, each the lower middle of an even count). The break is strict, so two consecutive absent rows draw through: 18 min of 6-minute data, 3 h of hourly data; three break. A gap shorter than one column draws as a vertical stroke (an approximation). At most 256 polylines per series, with the narrowest gaps joined beyond that | C4, C5 |
| Q3 | Does the plain wheel zoom the panel chart? | No: Ctrl/⌘ + wheel or a pinch zoom; the plain wheel scrolls the panel. In the expanded chart the plain wheel zooms | C18 |
| Q4 | Value labels: ours, though D67 gave them to Qt Graphs? | Ours (`NumberLabel` overlay) from the start (K12): one gutter for stacked panes, `QLocale` formatting, plain text, no plot-area shift on pan, and C-R shrinks | C17 |
| Q5 | Series colors under 3:1 (light `predicted`, the amber)? | D96's rule extended to line colors: OKLab lightness moved until 3:1; the predicted series also dashed | C17 |
| Q6 | Compare slot colors overlap the provider and project hues | Accepted, with letters wherever a color shows; no separate palette | C17, C28 |
| Q7 | Compare measures | Observed, Predicted, Residual; a member without the measure stays, dimmed, with the reason; changing the measure fetches nothing | C10, C26 |
| Q8 | Mixed quantities and panes | Allowed, each in its own pane; a prediction shares its observed quantity's axis and a gust its wind speed's; STND series of two stations never share one; the panel shows at most 3 panes, the expanded chart all | C8, C26 |
| Q9 | Per-member query exceptions | None in Phase 5: a member keeps the choice it had when added (the user's for the selected station, `start_choice` otherwise); range, units and zone are shared | C24 |
| Q10 | Undo after removing a member | None; removal is explicit and announced | C24 |
| Q11 | Is the compare set remembered? | For the run only; sessions in Phase 6 | C24 |
| Q12 | What does a data export hold? | The shown series over the fetched range in display units (netCDF in canonical units, said in the toast), with a visible-window option; IMEDS only with one series per station and one quantity | C21 |
| Q13 | Compare data export | One table per (quantity, unit, datum) key, every member with its own datum; CSV writes the tables into one file, IMEDS only one table (Q29); no union or resampling | C29 |
| Q14 | Image themes and page | PNG in the theme as shown, at least 2× pixels; PDF in light colors, landscape, Letter or A4 by locale, with a title block | C23 |
| Q15 | Series JSON from the app? | Not offered (the plan lists CSV, IMEDS, netCDF; the CLI has JSON) | C21 |
| Q16 | Cross-station statistics (peak lag, peak difference) | Phase 6, with D53's measures | — |
| Q17 | Table view in v5.0 | Yes, in the expanded chart; first to cut | C20 |
| Q18 | Overview brush in the panel? | Expanded chart only | C19 |
| Q19 | Show IMEDS' `rows_omitted` (Phase 2 open item 8)? | In the done toast's details, with the other writer warnings | C21 |
| Q20 | Manual y range, log axes | Not in Phase 5; y follows the visible window | — |
| Q21 | A shortcut for Add to compare or Export? | None beyond Shift-click and Shift+Enter in search | C27 |
| Q22 | PNG: painted from the chart's picture rather than grabbed from the screen? | Painted by the same painter as the PDF (K13): no pixel-ratio swap, no wait for a frame, identical in both formats; it is not a pixel copy of the screen | C23 |
| Q23 | Compare to station netCDF with mixed datums for one quantity | Refused, worded ("station netCDF holds one datum per quantity; export CSV, or compare stations on one datum"); one file per datum is the alternative | C10, C29 |
| Q24 | Compare members still loading, failed or sitting out at export | Skipped and listed in the done toast; the export still runs | C21, C29 |
| Q25 | PDF paint over 100 ms on the GUI thread | Stay on `QPdfWriter` and report the number; the alternative is QPrinter (PdfFormat, may paint off the GUI thread), which adds QtPrintSupport | C23 |
| Q26 | Qt Graphs' dependencies in the packages (Quick3D, Quick3DRuntimeRender, Quick3DUtils, ShaderTools, OpenGL; ~9.5 MB on Linux; ShaderTools' third-party notices) | Accepted: the cost of D67 | C2 |
| Q27 | K3's trigger is judged on GH1 hardware: will the owner run the bench's `gui` scenario with GH1? | Yes; until then the dev-host numbers decide provisionally, and decimation stays on the GUI thread unless the dev host already exceeds 2 ms | C15, C-P |
| Q28 | Start Phase 5 while G13 and G16 are open? | Yes; only C30 waits for G13 (§1.4) | C30, C31 |
| Q29 | IMEDS of a compare set: an IMEDS file has one datum and unit line, so several tables cannot share one | One table per file; a compare IMEDS export with two datum tokens is refused, worded as Q23 ("IMEDS holds one datum; export CSV, or compare stations on one datum"); one file per datum is the alternative | C10, C29 |

---

## 12. Sync items for other documents

The package named applies each item when it lands; C31 checks that every item has been
applied.

| Document | Change | WP |
|---|---|---|
| `docs/core-design.md` §2.10 | The recipe is built as `view`'s min/max index and `decimate`; there is no `Bucket` pyramid; step 4's "a column with `has_gap()` ends the polyline" became runs, duration joins and the cap; step 5 is `visible_range` | C5 |
| `docs/gui-design.md` §1.3, §11 item 8 | The chart slot is `ChartView`; the chart's zone and units come from `Ready` | C14, C17 |
| `docs/gui-design.md` §3.4 | The teardown list's step 0: Export raises its stop | C21 |
| `docs/gui-design.md` §4.3 | `SelectionFetch` over `StationFetch` (as built) | C11 |
| `docs/gui-design.md` §6.1 | Chart tokens, `Tokens.palette`, the line-color contrast cases | C17 |
| `docs/cli.md`, `src/cli/include/mov/cli/series_output.hpp` | `assemble` and `in_system` are io's; `DatumConflict` and `DuplicateQuantity` worded | C9 |
| `docs/rearchitecture-plan.md` §2.5 | M4 over a min/max index; value labels ours; PDF and PNG painted from one picture (D68); Qt Graphs linked by `ui` only | C17, C23 |
| `docs/packaging.md` | Qt Graphs and its dependencies in the packages, their licenses, the self-test chart | C2 |
| `tools/bench/chart_bench/README.md` | The shipped kernel, `ColumnGrid`, the new scenarios | C15 |
| `CLAUDE.md` Build | The stub layer for `qt`, Qt Graphs for `gui`; `fuzz_decimate`, `fuzz_time_ticks`, `fuzz_value_ticks` | C5, C6, C7, C16 |
