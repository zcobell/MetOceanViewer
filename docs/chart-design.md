# MetOceanViewer v5 — Phase 5 design: charts and export

Status: **proposed, revision 1** (2026-12-21). Nothing here is built. Written while the owner
was away, under decision 112: every call only the owner can make carries a provisional answer
in §11 and is marked "provisional, owner to confirm" where it is used.

Inputs: `docs/rearchitecture-plan.md` (plan), `docs/gui-design.md` (GD, Phase 4's design,
whose seams this page fills), `docs/core-design.md` §2.10 (the M4 recipe),
`docs/providers-design.md` (PD), `tools/bench/chart_bench/` (the GH1 prototype), and the
compare mockups GM (`build/mockups/out3/`, not in the repository, D79; the owner has not
reviewed them, D88 settled their main questions).

| Tag | Meaning | Defined in |
|---|---|---|
| `D#` | owner decision | plan §6 |
| `K#` | this page's own decision | §0.2 |
| `Q#` | question for the owner, with its provisional answer | §11 |
| `C#`, `C-R` | Phase 5 work package; the conditional renderer swap | §9 |
| `S#`, `G#`, `GH1`, `GM` | Phase 4 decisions and work packages | GD §0.2, §9 |

---

## 0. Decisions

### 0.1 Owner decisions applied here

| D | In short | Where |
|---|---|---|
| 58 | The expanded chart is an in-window expansion of the Details chart | §7.2 |
| 59, 88 | Compare up to 6 stations, slots A–F with fixed colors; one query for the set, each station fetches, cancels and retries alone; a shared axis only when quantity, unit and datum match, else stacked on one time axis, never dual y-axes; Overlay and Stacked views; Shift-click adds, a plain click shows a candidate row and keeps the set; Selection and Details stay single-station; no set-wide datum switch | §6.3, §7.3 |
| 60, 70 | Tide predictions are a series on each gauge (drawn as the predicted series); gauge-less prediction stations chart like any station | §5.6, §7.1 |
| 67 | Qt Graphs draws the lines and the value axis from our M4-decimated data, refilled with `replace()`; our overlays draw the date ticks in the display zone, the grid, the crosshair and readout, cursor-anchored zoom and pan, and the overview brush; the fallback replaces only the line renderer | §3.2, §5, §7 |
| 68 | PDF export is vector, painted from the same chart model; PNG renders the chart | §6.4, §7.4 |
| 69 | GH1 verdict rule (p95 > 36.7 ms at 60/120 Hz on an integrated GPU, with outages) | §2.3 |
| 112 | Provisional calls while the owner is away | §11 |
| 27, 34, 14, 15 | CSV long format; daily values; station netCDF (CF DSG); IMEDS fixed precision: the io writers as built | §6.4 |
| 52 | No automatic datum shift; compare members keep their own datum | §6.3 |
| 56, 96, 97 | Palette slots; contrast fixes move OKLab lightness only as far as the test needs; a control's boundary meets 3:1 | §7.5 |
| 72, 85 | QML tested from the C++ harness; screenshot tests check targeted pixels | §8 |
| 105 | Open provider set: no per-provider switch in chart, compare or export code | §3.1 |
| 107, 110 | Qt's FileDialog; a slow action shows a progress toast after about a second | §6.4, §7.4 |

### 0.2 This page's decisions

| # | Topic | Decision |
|---|---|---|
| K1 | Summary index | `core::IndexedSeries` owns a series and a block pyramid of `Bucket`s over it: any window summarizes in O(64 + log n). It replaces `TimeSeries` in `view::ShownSeries`, built once on the pool (§5.1). |
| K2 | Gaps | A line breaks at a Missing or Dry sample and at a step longer than the gap rule's limit; the runs are computed once per series. Two runs whose gap falls inside one pixel column are drawn as one polyline: the pixels are identical, and the number of lines per frame is bounded by the columns (§5.2). |
| K3 | Decimation thread | Synchronous on the GUI thread, per view change: K1 bounds the cost by the columns, not the samples. C11 measures it; above 2 ms p95 at the D69 workload on the dev host it moves to the pool, latest wins (§4). |
| K4 | Zones in Qt-free code | `view` has no tz database. `app` builds a `view::ZoneOffsets` table (offsets and transitions over the data's span) from `QTimeZone` on the pool; `view::time_ticks` walks local civil time over it (§5.5). Labels are worded in `app` with `QLocale`. |
| K5 | Chart objects | `app::Chart` holds the content and the shared viewport; `app::ChartPlot` is one drawing of it (geometry, hover, its frame). Each chart owns two plots, `panel` and `expanded`; an inactive plot does no work (§6.1). |
| K6 | Line-renderer boundary | `ChartPlot` publishes each series' runs as `QList<QList<QPointF>>` (Qt Core). Only `ui`'s `LineLayer` (QML) and `GraphsLineFeeder` (C++) touch Qt Graphs series. A swap replaces those two (§3.2). |
| K7 | Axis compatibility | Series share a plot when `view::axis_key` (axis quantity, unit, datum) matches. The axis quantity maps `water_level_prediction` to `water_level` and `wind_gust` to `wind_speed`; every other quantity is itself (§5.6). |
| K8 | x extent | A chart spans the requested range joined with the samples' extent, so a station that stops reporting shows the empty stretch (§5.4). |
| K9 | Files | Every export is an atomic write (`io::write_file_atomic`); images are encoded in memory and written the same way. |
| K10 | Testable QML | `ChartView` takes its line layer as a `Component`; the `qt`-label harness tests (software renderer, `tests/ui/quick_main.cpp:22`) load a stub layer, the `gui` tests the Qt Graphs one (§8). |
| K11 | Measures | In compare, the measure (Observed, Predicted, Residual) is a display choice over each member's displayed series: changing it fetches nothing (§6.3). |

---

## 1. Scope

### 1.1 Delivered in Phase 5

1. The Details chart: lines broken at gaps, value axis, time ticks and labels in the display
   zone, grid, crosshair with a readout of every shown series, cursor-anchored zoom (wheel,
   pinch) and drag pan, keyboard control, Reset zoom; residual and other axis groups stacked
   on one time axis (K7).
2. The expanded chart (D58) in a `ModalHost`: legend with values at the cursor, the overview
   brush, Export, and a Table view of the visible window.
3. Compare (D88): the compare set, its panel and candidate row, per-member fetches, the
   measure, axis groups, Overlay and Stacked views, slot rings and letters on the map,
   Shift-click and Shift+Enter.
4. Export: CSV, IMEDS and station netCDF of the selected station or the compare set; PNG of
   the chart as drawn; vector PDF painted from the chart model.
5. Chart tokens and their contrast cases in both themes and high contrast.
6. `tools/bench/chart_bench` on the shipped decimation, with compare and stacked scenarios
   (not judged); the K3 measurement.
7. `cli::assemble` and `cli::in_system` move to `io`, so the CLI and the app shape exports the
   same way.

### 1.2 Deferred

| What | Phase |
|---|---|
| Model-vs-observed statistics (D53), pairing (D51, D71), datum shift by hand (D52) | 6 |
| HWM map classes, scatter and regression views (D54) | 6 |
| Cross-station statistics (peak lag, peak difference) | 6 (Q16) |
| The compare set and the chart's viewport in `.movs` sessions (D57, D78) | 6 |
| Per-member query exceptions (another USGS parameter or datum for one member) | after parity (Q9) |
| Manual y range, log axes, printing from the app | after parity (Q20) |
| Screen-reader passes on each OS | 6 (GD §1.2) |
| Predictions from a harmonics file on the chart | with H9 (they arrive as a predicted series; nothing here changes) |
| Project stations' series in the chart | C25, after G13; Phase 6 if G13 slips |

### 1.3 What Phase 5 leaves ready

| Seam | Phase 5 provides | Used by |
|---|---|---|
| `core::IndexedSeries` | summaries of any window in O(log n): visible-window stats, peak search | Phase 6 statistics, HWM peaks |
| `app::Chart` content | provider-neutral series with a role, a color and an owner `StationRef`; any number per axis group | Phase 6 model series (role `model`) beside a gauge's observed |
| `view::axis_key`, `view::value_ticks`, grid and readout overlays, `ChartPainter` | axis and tick rules, overlays and the PDF painter that do not assume a time axis on y | Phase 6 scatter/regression view (value ticks on both axes) |
| `view::Viewport`, the compare members | plain values | Phase 6 session snapshot |
| `app::Export` | shaping and writing of any `core::StationTable` | Phase 6 model and HWM exports |
| `view::Measure` | an open enum of what a member shows | Phase 6 adds Model and Model − observed (GM Q4) |

---

## 2. Facts this page rests on

### 2.1 Qt 6.11.3 APIs (checked 2026-12-21)

Against the installed headers (`~/Qt/6.11.3/gcc_64/include`); no Qt documentation is installed
there, so behavior not visible in a header is marked "to verify" and C1 checks it.

| Fact | Where |
|---|---|
| `QXYSeries::replace(const QList<QPointF>&)`, `append(QList)`, `clear()` are `Q_INVOKABLE` | `QtGraphs/qxyseries.h:34, 39, 44` |
| `LineSeries` has `strokeStyle`, `dashPattern`, `dashOffset`, `lineStyle` and `joinStyle` (6.11), and `dataPointCoordinatesAt(x, y)`, pixel to data (6.10) | `QtGraphs/qlineseries.h:22-26, 70` |
| `DateTimeAxis` has a `timeZone` property (6.11), `labelFormat`, `tickInterval`, `zoom`/`pan`/`visualMin`/`visualMax` (6.11). D67 found that it cannot anchor ticks and ignores the zone; the chart keeps it hidden and uses it only to map x | `QtGraphs/qdatetimeaxis.h:18-32` |
| `ValueAxis` has `min`, `max`, `tickInterval`, `tickAnchor`, `labelDecimals`, `subTickCount`, `visualMin`/`visualMax` | `QtGraphs/qvalueaxis.h:20-34` |
| Every axis has `labelDelegate` (a `QQmlComponent`), `gridVisible`, `labelsVisible`, `color` (6.11) | `QtGraphs/qabstractaxis.h:29-56` |
| The axis renderer makes its labels and title as `QQuickText` items; a `labelDelegate` item gets its text through `setLabelTextProperties`. Whether a `NumberLabel` delegate leaves no non-plain text for `mov::test::non_plain_text_items` is to verify (C1) | `QtGraphs/6.11.3/QtGraphs/private/axisrenderer_p.h:23, 75-76, 116-120` |
| `GraphsView` (private header only) has `plotArea` (6.9), `clipPlotArea` (6.10), the four margins, `zoomStyle`/`panStyle` (6.9), `zoomAreaEnabled`, and `Q_INVOKABLE addSeries`/`removeSeries`. Called through QML or `QMetaObject::invokeMethod`, never by including the private header | `QtGraphs/6.11.3/QtGraphs/private/qgraphsview_p.h:47-94` |
| `GraphsTheme` takes `backgroundVisible`, `plotAreaBackgroundVisible`, `gridVisible`, label colors and fonts, and `QGraphsLine` `grid`, `axisX`, `axisY` (`mainColor`, `labelTextColor`) | `QtGraphs/qgraphstheme.h:91-95, 138-178` |
| Qt Graphs builds a line's shape asynchronously, so a refilled line shows one frame later | `tools/bench/chart_bench/README.md` (`first_frame_ms`) |
| `QQuickItem::grabToImage(QSize)` returns a `QQuickItemGrabResult` (`image()`, `ready`), or takes a JS callback: asynchronous, no wait | `QtQuick/qquickitem.h:309-310`; `qquickitemgrabresult.h:31-41` |
| `QPdfWriter(QIODevice*)`, `setResolution`, `setTitle`, `setCreator`, `setPdfVersion`, `setColorModel` | `QtGui/qpdfwriter.h:26-65` |
| `QTimeZone::offsetData`, `nextTransition`, `transitions(from, to)` returning `OffsetData{atUtc, offsetFromUtc, …}` | `QtCore/qtimezone.h:164-200` |
| `QAccessible::Chart` is a role (`Accessible.Chart` in QML) | `QtGui/qaccessible_base.h:213` |
| `QLocale::measurementSystem()` | `QtCore/qlocale.h:1094` |
| `PathMultiline` (QtQuick, 2.14+) draws several polylines in one `ShapePath`; `Shape` has `asynchronous` and `preferredRendererType` (6.6): the first fallback to try in C-R | `qml/QtQuick/plugins.qmltypes:11868-11871`; `QtQuickShapes/…/qquickshape_p.h:362-365` |
| Not verified, assumed false until C1 shows otherwise: `GraphsView` loads without a QML warning on Qt Quick's software renderer (its grid is a shader effect) | `QtGraphs/…/private/axisgrid_p.h` |

### 2.2 The code Phase 5 starts from (cf9ff503)

| Fact | Where |
|---|---|
| The chart slot is a `Loader` of `ChartPlaceholder`, given `series`, `displayZone` and `unitSystem` from `Query` | `src/ui/qml/DetailsPanel.qml:277-287`; `ChartPlaceholder.qml:14-17` |
| Download and Expand exist, disabled | `src/ui/qml/DetailsFrame.qml:125-135` |
| GD §11 item 8: the chart's zone and units should come from the `Ready` display, not from `Query` | `docs/gui-design.md:3071-3074` |
| `SeriesListModel::series()` hands the shown series; `setVisible(row)` | `src/app/include/mov/app/series_list_model.hpp:65-70` |
| `view::ShownSeries{series, role, color, visible}`, 7 series colors, the median step `interval` | `src/view/include/mov/view/series_display.hpp:41-47, 75-84, 140` |
| `derive_display` runs on the global pool through `run_guarded`, with a `QTimeZone` | `src/app/include/mov/app/displayed.hpp:240-242`; `src/app/details.cpp:156-194` |
| `Bucket` is the monoid (first, min, max, last, counts); `summarize` the ordered fold; `index_window` two `lower_bound`s | `src/core/include/mov/core/series_ops.hpp:154-235, 362` |
| The M4 recipe (column edges without overflow, segmented summarize, emit order) | `docs/core-design.md:426-442` |
| The bench's stand-in decimation draws every run as its own `LineSeries`; ticks use `QTimeZone`; refill and ticks run on the GUI thread per view change | `tools/bench/chart_bench/m4.hpp:50-74`; `GraphsChart.qml:45-69`; `chart_data.cpp:131-216`; `chart_data.hpp:116-119` |
| `cli::assemble` and `cli::in_system` shape a fetch into a `StationTable` | `src/cli/include/mov/cli/series_output.hpp:87-115` |
| The writers: `write_csv`, `write_imeds` (exactly one column), `write_station_netcdf`; `ExportFormat` and `accepts_daily` | `src/io/include/mov/io/csv_export.hpp:47-49`; `imeds.hpp:110-111, 137-139`; `station_netcdf.hpp:185-188`; `export_format.hpp:17-36` |
| `app` may not link Graphs or Gui; `ui` links Gui, Qml, Quick, Location, Network, Sql, not Graphs yet | `cmake/Layering.cmake:57-69`; `src/ui/CMakeLists.txt:48-55` |
| `Selection` is one `optional<StationRef>`; `MapPointer::tapAt(QPointF)` takes no modifiers | `src/app/include/mov/app/selection.hpp:56-69`; `map_pointer.hpp:50`; `src/ui/qml/MapPointerArea.qml:20` |
| `SelectionFetch` owns one `KeptChain`, the stall timer and the generation | `src/app/include/mov/app/selection_fetch.hpp:147-238` |
| Chart tokens so far: `observed`, `predicted`, `residual`, `seriesColors`, `gridLine`, `axisLine`, `chartHeight` (160) | `src/ui/qml/design/Tokens.qml:105-117, 211, 252-254` |
| Light `predicted` (`#98a1b0`) is about 2.6:1 on white, below SC 1.4.11's 3:1; no test checks series colors yet | computed; `tests/ui/test_tokens.cpp` |

### 2.3 GH1: not run yet, and what a failure changes

GH1 (D69) has not been run on real hardware; the owner runs it. **Provisional, owner to
confirm (Q1): Phase 5 builds on Qt Graphs**, behind the boundary of §3.2, so that a failed
GH1 changes only `ui`'s line layer. The design does not wait for the verdict.

The prototype's numbers are an upper bound for the app: the bench draws every run as a line
and decimates without an index; the app draws at most one line per visible gap (K2) and
decimates in O(log n) per column (K1).

If GH1 fails, C-R (3–4 days) replaces:
- `ui/qml/chart/LineLayer.qml` and `ui::GraphsLineFeeder` with an own item: first a `Shape`
  with one `PathMultiline` per series (measured with the bench's `--parts lines`), else a
  `QQuickItem` with its own geometry node. Lines wider than 1 px must be triangulated
  (portable line widths in `QSGGeometry` are to verify).
- The value-axis labels, which Qt Graphs draws (D67), become an overlay: a `Repeater` of
  `NumberLabel`s at the same `view::value_ticks` the grid already uses.
- The overview's `GraphsView` with the same item.
- The predicted series' dash, which the own item may draw as segments or drop.

Unchanged by a swap: `core`, `view`, `app` (decimation, ticks, viewport, axis groups,
readout, `Chart`, `ChartPlot`, export), the overlays, the PDF painter, the tests below `ui`.

---

## 3. Layering

### 3.1 What lives where

```text
core <- io <- fetch <- providers <- view <- app <- ui        cli: core, io, fetch, providers
```

| Layer | Phase 5 content |
|---|---|
| `core` | `IndexedSeries` and its block pyramid (§5.1) |
| `io` | `assemble` and `in_system`, moved from `cli` with their tests (§6.4); no other change: the writers exist |
| `view` | `line_runs` and `GapRule`; `ColumnGrid` and `decimate` (§5.2–5.3); `Viewport` (§5.4); `ZoneOffsets`, `time_ticks`, `value_ticks` (§5.5–5.6); `axis_key`, `axis_groups`, `autoscale`; `nearest`, `value_decimals` (§5.7); `CompareSlot`, `assign_slot`, `Measure`, `member_series` (§6.3); `export_problem`, `export_stations`, `export_file_name`, `chart_facts` (§6.4) |
| `app` | `Chart`, `ChartPlot` and their list models; `Details::chart`; `StationFetch` (from `SelectionFetch`), `CompareSet`, `CompareFetch`, `CompareChart`; `Export`; `zone_offsets(QTimeZone, TimeRange)`; label and readout wording with `QLocale` |
| `ui` | `ChartView`, `LineLayer` and `GraphsLineFeeder`, overlays (`GridLines`, `TimeAxis`, `Crosshair`, `ReadoutCard`), `ExpandedChart`, `OverviewBrush`, `ChartTable`; compare panel QML and map marks; `ExportDialog`; `ImageExport` (grab, `ChartPainter` on `QPdfWriter`) |

Rules for review, beyond GD §3.1's:
- No provider names or tokens in chart, compare or export code (D105). A member's provider
  comes from its `StationRef`; the measure resolves over displayed series, not providers.
- No sentinels: a gap is a run boundary, never a NaN in a point list (Qt Graphs draws a
  series as one path, which a NaN does not break: `chart_data.hpp:86-91`). A readout without
  a value near the cursor is `nullopt`.
- Strong types: times are `core::Time` and `core::TimeRange` down to `app`, which converts to
  milliseconds as `double` (exact below 2^53) only for Qt Graphs; pixel counts are
  `view::Columns`, a strong integer; slots are `view::CompareSlot`, not an `int`.

### 3.2 The line-renderer boundary (K6)

```text
app::ChartPlot ──linesChanged()──▶ ui::GraphsLineFeeder ──replace(points)──▶ LineSeries pool
     │ lines(group, series): const QList<QList<QPointF>>&       (in LineLayer.qml's GraphsView)
     └─ frame: view gadget, ticks, groups (value axis, grid), readout ──▶ overlays (QML)
```

- `GraphsLineFeeder` (C++, `QML_ELEMENT` in `mov_ui_qml`) holds, per series, a pool of
  `QXYSeries*` (`QPointer`) made from `LineLayer`'s `Component` and added through
  `GraphsView.addSeries`; it fills run k into line k, clears the rest, never destroys a line
  while the plot lives (as the bench, `chart_data.hpp:161-164`).
- The overlays never read Qt Graphs. They place themselves with the frame's pixel positions,
  computed in `app` from the plot geometry `ui` reports (`plotArea`, device pixel ratio). The
  one exception is `GraphsView.plotArea`, which `ui` reads and passes to `setGeometry`.
- Qt Graphs' own interaction is off (`zoomStyle`/`panStyle` none, `zoomAreaEnabled` false);
  our handlers move the viewport.

### 3.3 CMake, gates, packaging

- `mov_ui_qml` links `Qt6::Graphs` (private). `app` keeps Graphs forbidden; the
  `app_qt_includes` test already rejects `<QtGraphs/…>` there.
- New sources fall under the existing gates: `qt_free_sources`, `qml_plain_text` (overlays use
  `TextLabel`/`NumberLabel`; the value-axis `labelDelegate` is a `NumberLabel`),
  `no_blocking_calls`, `all_qmllint`, clang-tidy, the 90 % gate on `src/core` and `src/view`,
  80 % on `src/app`.
- Packaging (C12): the three packages must carry the Qt Graphs QML module and libraries and
  their dependencies; `--self-test=render` gains a chart in its scene, so the smoke test
  fails on a missing module. `tools/fetch_qt_licenses.py` is rerun for the added module.

---

## 4. Threads

| Thread | Runs (new in Phase 5) |
|---|---|
| GUI thread | `Chart`, `ChartPlot`: viewport changes, decimation of the visible window (K3), tick walk, readout, conversion to `QPointF`; `GraphsLineFeeder::replace`; the PDF painting into a `QBuffer` (measured in C18); every view-model |
| global pool | display derivation (now also `IndexedSeries`, runs and `ZoneOffsets`); compare members' derivations; the Table view's merged times; CSV and IMEDS writes; PNG encoding; writing PDF bytes |
| netCDF queue (`SerialQueue`, S4) | station netCDF export (netCDF-C is not thread-safe) |
| render thread | `grabToImage` |
| Network's thread | every member's fetch head (GD §3.4 rule 2) |

- **Decimation stays on the GUI thread (K3).** A frame decimates each shown series over the
  visible window: O(columns × (64 + log n)) with K1, independent of the zoom. Synchronous
  work keeps the lines, the ticks and the crosshair of one frame from one viewport, with no
  generation to drop. C11 measures the refill (decimation plus `QPointF` conversion) at the
  D69 workload and at 6 series in Release on the dev host. **Trigger:** p95 above 2 ms moves
  decimation to the pool: one task per viewport change, the latest generation wins, the
  previous frame stays until it lands; the overlays then follow the installed frame, not the
  pointer.
- **No chain is cancelled through a pool stage** (S3). Pool tasks are dropped by generation:
  `Details`' display generation already does so (`details.cpp:159-176`); `CompareFetch` keeps
  one per member, the Table view one per open.
- **Exports** are cancelled through their `StopToken` (pool) or `TaskStop` (queue); the writers
  check it between chunks and before the rename, so a cancel leaves the target as it was.
- **No wait anywhere.** `grabToImage` answers through `ready`; the file chooser is the
  asynchronous `FileDialog` (D107); a progress toast's Cancel stops the task.
- **Values cross by move;** shared immutable data as `shared_ptr<const T>`: `Displayed`
  (now holding the indexed series), compare members' displays, an export's table.
- `QPdfWriter` on a worker thread is not documented as supported: Qt's threading page
  (doc.qt.io `threads-modules.html`; no documentation is installed here) lists `QImage`,
  `QPrinter` and `QPicture` as the devices a thread may paint on. C18 paints on the GUI thread, measures
  it at 6 series on Letter at 300 dpi, and moves only the byte write to the pool. Above 100 ms
  the package reports the number and the painting is reconsidered.

---

## 5. The chart pipeline (core and view)

### 5.1 `core::IndexedSeries` (K1)

```cpp
// mov/core/indexed_series.hpp
class IndexedSeries {
 public:
  static constexpr std::size_t block = 64;
  [[nodiscard]] static IndexedSeries make(TimeSeries s);  // O(n); run it on the pool
  [[nodiscard]] const TimeSeries& series() const& noexcept;
  /// summarize(times[w], samples[w]) in every field but the sum, whose grouping differs
  /// (Bucket's sum is associative only up to rounding).
  [[nodiscard]] Bucket summarize(Window w) const;
};
```

- Level 0 is the `Bucket` of each block of 64 samples (the last block may be short); level
  k + 1 joins level k's neighbours in pairs, an odd one carried. A query scans the partial
  blocks at both ends (at most 2 × 63 samples) and joins at most two nodes per level with a
  left and a right accumulator, so the time order of the non-commutative `+` is kept.
- Memory: about 2n/64 buckets of 104 bytes, 3.3 bytes a sample (1.7 MB for a year of
  1-minute data).
- `view::ShownSeries::series` becomes an `IndexedSeries`; `view::display_series` makes them,
  so the index is built where the conversion already runs (pool) and owned once, by
  `Displayed`.
- Tests: `summarize` against `core::summarize` on seeded random series and windows (counts,
  extremes, first, last exact; sum within rounding, exact on dyadic data), empty, one sample,
  window at either end, 63, 64 and 65 samples, all Missing.

### 5.2 Runs and gaps (K2)

- `view::GapRule{Time::duration max_step}`; `gap_rule(nominal_step)` is 3 × the median step
  (`DisplayedSeries::interval`); with fewer than two times, no step joins samples.
  Provisional, owner to confirm (Q2).
- `view::line_runs(const TimeSeries&, GapRule) -> std::vector<core::Window>`: the maximal
  windows of consecutive value samples whose steps are all within the rule. Missing and Dry
  samples are in no run. Computed once on the pool with the index and kept in `ShownSeries`.
- A run of one sample draws as a point marker (`Tokens.chartPointSize`), not as an empty line.
- **Sub-column gaps.** When the gap between two runs starts and ends inside one column of the
  current grid, the two runs are drawn as one polyline. M4 draws that column from its first
  through its extremes to its last value anyway, so no pixel changes; the number of
  polylines in a frame is at most the number of columns plus one. A gap that crosses a
  column edge is drawn.

### 5.3 M4 decimation

- `view::Columns` is a strong count, 1 to 65,536. `view::ColumnGrid::make(TimeRange window,
  Columns n) -> expected<ColumnGrid, GridError>` gives the recipe's edges
  (`core-design.md:431-433`): edge k is `t0 + q·k + (r·k)/n` with `q = span / n`,
  `r = span % n`; `r·k < n² ≤ 2^32`, so nothing overflows for any representable window.
  `constexpr`.
- `view::decimate(const IndexedSeries&, std::span<const core::Window> runs, const ColumnGrid&)
  -> Decimated`:
  - the runs that overlap the window, found by binary search;
  - per run, the sample just before the window and the one just after, so the line reaches
    the plot's edges;
  - per column a run touches: all its samples when the run has at most four per column
    touched, else `first`, `min`, `max`, `last` of `summarize(window of the column)`, ordered
    by time, each once;
  - runs joined by §5.2's sub-column rule.

  ```cpp
  struct PlotPoint { core::Time t; double v; };
  struct Decimated {
    std::vector<PlotPoint> points;
    std::vector<std::size_t> ends;              // polyline k ends at ends[k]
    std::optional<core::ValueRange> visible;    // the window's extremes, neighbours excluded
  };
  ```

  At most 4 × columns + 2 × polylines points. `visible` feeds autoscale with no second pass
  (recipe step 5).
- The bench's `m4_decimate` becomes a test oracle in C3: on its inputs, every column's
  first, min, max and last agree.

### 5.4 Viewport

`view::Viewport` is a value: the data span (K8: the request's range joined with the samples'
extent), the shown window, and the minimum span (the larger of 10 nominal steps and 10
minutes). Every operation is total and `constexpr`, and keeps the window inside the span:
- `zoomed(Time anchor, double factor)`: the anchor keeps its place on screen (cursor
  anchored); a factor that is not finite or not positive changes nothing; clamped to the
  span and the minimum.
- `panned(Time::duration by)`: keeps the width, stops at the ends.
- `reset()`: the whole span. `zoomed()` reports whether the window is the span.

The wheel factor is `1.0015^(−angleDelta.y)` as in the bench; a pinch gives its scale; a drag
pans by its x translation as a share of the plot width.

### 5.5 Time ticks in the display zone (K4)

- `view::ZoneOffsets` is a sorted table of `{Time from; std::chrono::minutes offset}`, the
  first entry covering everything before it. `app::zone_offsets(QTimeZone, TimeRange)` builds
  it from `offsetData` at the start and `transitions(from, to)` over the span ± 1 day, on the
  pool with the derivation. It answers `local(Time)` and `instants(local) -> 0, 1 or 2 Times`.
- `view::time_ticks(TimeRange window, double width_px, double min_spacing_px,
  const ZoneOffsets&) -> TimeTicks{TickStep step; std::vector<TimeTick> ticks}` with
  `TimeTick{Time at; double x; TickLabel label}`:
  - steps: 1, 5, 15, 30 minutes; 1, 3, 6, 12 hours; 1, 2, 7, 14 days; 1, 3, 6, 12 months (the
    bench's table, `chart_data.cpp:100-117`); the smallest whose ticks are at least
    `min_spacing_px` apart, which `ui` measures from a sample label's width plus `space4`;
  - the walk is in local civil time (`std::chrono::year_month_day`, `hh_mm_ss`; no tz
    database), each local tick mapped back through `instants`;
  - a time-of-day tick that does not exist (spring forward) is skipped; one that exists twice
    (fall back) is drawn twice, the second labelled with its offset;
  - a day, month or year tick is at the day's first instant: midnight, or the first local time
    that exists where midnight is skipped (`America/Santiago`);
  - `TickLabel` is `time`, `day`, `month` or `year`: within an hourly step a tick on a day
    boundary is a `day`, so every day change is named;
  - at most `width / min_spacing + 2` ticks, and the walk ends at a fixed bound whatever the
    input.
- `app` words each label with `QLocale` by kind (`HH:mm`, `MMM d`, `MMM yyyy`, `yyyy`) and the
  zone's abbreviation at the window's right end ("CDT"; "CST/CDT" when the window crosses a
  transition).

### 5.6 Value axis, axis groups, autoscale

- `view::axis_key(const SeriesMeta&) -> AxisKey{AxisQuantity, optional<Unit>,
  optional<VerticalDatum>}`. K7's axis quantity: `water_level_prediction` is `water_level`,
  `wind_gust` is `wind_speed`, the rest themselves (provisional, owner to confirm: Q8). So a
  gauge's observed and predicted share a plot; the residual (`difference`, no datum) gets its
  own; wind speed and gust share one, direction another.
- `view::axis_groups(span<const AxisKey>) -> vector<AxisGroup{AxisKey key; vector<size_t>
  members}>`, in the order of first appearance. Groups are stacked plots on one time axis (D88:
  no dual y-axes). The panel shows at most 3 groups, with a line naming the others and the
  expanded chart showing all (provisional, owner to confirm: Q8).
- `view::autoscale(optional<ValueRange> visible)`: the join of the group's shown series over
  the window, 5 % padding each side; a flat range becomes ±1 step around the value at the
  value's order of magnitude (±1 at 0); none gives the last range shown.
- `view::value_ticks(ValueRange, double height_px, double min_spacing_px) -> ValueTicks{min,
  max, step, decimals}`: a step of 1, 2, 2.5 or 5 × 10^k, the range widened to multiples of it;
  `decimals` from the step. Qt Graphs gets `min`, `max`, `tickInterval = step`,
  `tickAnchor = min`, `labelDecimals`; the grid overlay and the PDF painter draw the same
  ticks. A `difference` group also draws its zero line in `Tokens.axisLine`.

### 5.7 Readout

- `view::nearest(const IndexedSeries&, Time at, Time::duration tolerance) ->
  optional<size_t>`; the tolerance is the larger of half a column and half the nominal step.
  A sample there that is Missing or Dry reads as such; no sample within it is `nullopt`.
- The crosshair follows the pointer. From the keyboard it steps the samples of the first shown
  series (the primary), and the window pans by half its width when the crosshair leaves it.
- `view::value_decimals(ValueTicks)` is the tick decimals plus one, at most 4; `app` words
  values with `QLocale` and the unit symbol.

---

## 6. Application objects

### 6.1 `Chart` and `ChartPlot` (K5)

`app::Chart` (QObject, GUI thread):
- **Content:** `ChartContent{vector<ChartSeries>; ZoneOffsets; QTimeZone zone; TimeRange
  requested}`, where `ChartSeries{shared_ptr<const Displayed> owner; size_t shown;
  SeriesColor or CompareSlot color; QString label; bool visible}` refers into its owner's
  `ShownSeries` (no copy). Set by `Details` or `CompareChart`; `setVisible(i, bool)`.
- **Viewport:** one `view::Viewport`, shared by its plots. `Q_INVOKABLE` `zoomAt(fraction,
  factor)`, `panBy(fraction)`, `resetZoom()`; `zoomed` and `description` (the accessible
  description, §7.5) as properties. A new station or request resets it; a re-display in other
  units or another zone keeps it.
- **Plots:** `panelPlot` and `expandedPlot`, `CONSTANT` `ChartPlot*` members.

`app::ChartPlot` (QObject):
- **Inputs:** `active`; `setGeometry(widthPx, devicePixelRatio, minTickSpacingPx,
  groupHeightsPx)`; `setHover(bool, fraction)`; `stepCursor(int samples)`;
  `stepCursorByTick(int)`; `clearCursor()`. Columns are `ceil(width × dpr)`, as in the bench.
- **Frame:** on any change of content, viewport or input, while `active`, it recomputes
  synchronously (K3) and notifies once:
  - `view` (gadget): window start and end in ms, `crosshairX`, `hovering`, `zoomed`;
  - `ticks` (`TimeTickListModel`: x, label; rows change in place, so delegates stay);
  - `groups` (`PlotGroupListModel`: per group its `valueAxis` gadget (min, max, step,
    decimals), grid rows' y, title line, its series rows);
  - `readout` (`ReadoutListModel`: label, letter, color index, value text, state);
  - `linesChanged()` and the C++ accessor `lines(group, series)` (§3.2).
- `picture(QSizeF plotPx, double dpi) -> ChartPicture` (Qt Core values: groups, lines in
  pixel coordinates, tick and value labels, legend rows, title block) computes a frame at
  another geometry for the PDF painter, without touching the plots.
- Costs are recorded (refill, ticks) behind a test hook, as `ChartData::take_costs` does, so
  C11 and the tests can read them without timing in tests.

### 6.2 Details

- `view::display_series` builds `IndexedSeries` and runs (C10); `derive_display` adds
  `ZoneOffsets` for the zone of the inputs (pool).
- `Details` gains `chart` (`CONSTANT Chart*`). `install(Ready)` sets its content from the
  `Ready`'s `Displayed` and the zone of the `Ready`'s inputs: the chart's zone and units are
  those its series were made in, which closes GD §11 item 8. The panel's chips call
  `SeriesListModel::setVisible`, which forwards to `Chart::setVisible`.
- A state other than `Ready` clears the content; `Cancelled` showing the last `Ready` again
  (GD §4.3) restores it with its visibility and viewport.

### 6.3 Compare (D59, D88)

**Set.** `app::CompareSet` (`QAbstractListModel`): members `{StationRef, CompareSlot,
StationChoice}`, at most 6.
- `view::CompareSlot` is a strong 0–5 with `letter()` A–F; `view::assign_slot(span<const
  CompareSlot>)` gives the lowest free slot or `nullopt`. A member keeps its slot until it
  leaves; a color follows its station, never its rank.
- `add(ref)` (from Details' "Add to compare", Shift-click, Shift+Enter in search),
  `remove(row)`, `toggle(ref)`; `full` and `fullReason` ("Compare holds 6 stations"); a
  refused add changes nothing and is announced. No undo (provisional, owner to confirm: Q10).
- **The member's choice** is its `view::StationChoice` when added: the `Query`'s choice when
  the member is the selected station (the user's product and datum), else its defaults
  (`coops::default_query`, `usgs::default_query`, the NDBC default column). One query serves
  the set (D88): `Query`'s range, units and zone. No set-wide datum switch, and no per-member
  edits in Phase 5 (provisional, owner to confirm: Q9).
- **Candidate.** While the panel is in Compare mode, a selection that is not a member is the
  candidate row (Add, Details); the set stays. `Selection` and `Details` are unchanged.
- The set lives for the run; Phase 6 puts it in sessions (provisional, owner to confirm: Q11).

**Fetch.** C8 extracts `app::StationFetch` from `SelectionFetch`: one station, one request, one
`KeptChain`, the stall timer, the generation, the USGS two stages, the outcome signals.
`SelectionFetch` becomes the `Selection`/`Query` adapter over one `StationFetch`, with no
change of behavior (its tests and `[stress]` cases pass unchanged). `app::CompareFetch` holds
one `StationFetch` per slot:
- a range edit (`Query::requestEdited` from the range) restarts every member; units and zone
  (`displayChanged`) re-derive only;
- removing a member stops its fetch; a member's failure, stall or cancel is its own row's
  state, with its own Retry;
- each `Fetched` is derived on the pool (`derive_display`), dropped by the member's
  generation, into `CompareMemberState` (`Loading`, `Ready`, `Failed`, `Stalled`,
  `Cancelled`, `NotOffered`, `Unlisted`), the same projection Details uses.

**Measure (K11).** `view::Measure{observed, predicted, residual}` (provisional, owner to
confirm: Q7); `view::member_series(Measure, const DisplayedSeries&) -> expected<size_t,
SitsOut>`: observed is the member's first observed or other series; predicted and residual
need the pair, else `SitsOut::no_predictions`, shown dimmed on the row with the reason and
kept in the set. Mixed quantities are allowed and fall into their own axis groups (Q8).

**Chart.** `app::CompareChart` sets a `Chart`'s content from the ready members' measure
series, colored by slot. Overlay: one plot per axis group. Stacked: one plot per member. The
time axis, the viewport and the crosshair are shared; the readout names each value's letter
and datum.

### 6.4 Export

**Data (C16).** `app::Export`:
- `ExportRequest{io::ExportFormat format; ExportScope scope (station, compare); SeriesChoice
  series (shown, all); RangeChoice range (fetched, window)}`.
  `view::export_problem(request, content) -> optional<ExportProblem>` runs before the file
  chooser: IMEDS needs one series per station (`write_imeds` takes one column,
  `imeds.hpp:110-111`); nothing to export; daily values to IMEDS (`accepts_daily`). The
  dialog words the problem and disables the format.
- Shaping: `view::export_stations` makes `io::StationColumns` from the shown series (display
  units, as the user sees them) and each station's `core::FileStation` (id, name, position,
  provider token from the catalog); `io::assemble` (moved from `cli`) makes the
  `StationTable`; `RangeChoice::window` slices with `core::slice`. Station netCDF converts to
  canonical units itself and reports `unit_converted`.
- Defaults (provisional, owner to confirm: Q12, Q13): the shown series over the fetched range;
  a compare export holds one station per member in the long CSV format (D27), so there is no
  union or resampling; IMEDS of a compare set writes one block per member (one measure); series
  JSON is not offered (Q15).
- Writing: CSV and IMEDS on the pool (`run_guarded`, `StopToken`); station netCDF on the
  `NetcdfQueue` (`TaskStop`), `now` from the `Clock`. After about 1 s a toast shows
  "Exporting…" with Cancel (D110's pattern, `TimerSource`); it becomes the done toast: the file
  name and, in its details, the writer's warnings worded (`rows_omitted`,
  `value_reads_as_missing`, `unit_converted`; Phase 2 open item 8, provisional: Q19). Failures
  are an error toast from `to_message(io::Error)`. One export at a time: Export is disabled
  while one runs.
- `view::export_file_name` proposes `<provider>-<id>-<YYYYMMDD>-<YYYYMMDD>.<ext>` (compare:
  `compare-<n>-stations-…`), with characters unsafe in a file name replaced.

**Images (C18).** `ui::ImageExport`:
- **PNG**: `grabToImage` of the chart item at its size × max(device pixel ratio, 2); the plot's
  pixel ratio is raised for the grab so the decimation matches the image's columns, then
  restored. The theme as shown (provisional: Q14). Encoded (`QImage::save` to a `QBuffer`) and
  written on the pool.
- **PDF (D68)**: `ui::ChartPainter` paints a `ChartPicture` (§6.1) with `QPainter` on a
  `QPdfWriter` over a `QBuffer`: landscape, Letter where `QLocale::measurementSystem()` is
  imperial, else A4; 300 dpi; a title block (station or set, provider, range in the zone,
  datum, units, the app's name and version, the time made); lines as paths, text as text
  (Inter embedded); always the light theme's colors (provisional: Q14). Bytes written on the
  pool.

---

## 7. User interface

### 7.1 The Details chart

`src/ui/qml/chart/ChartView.qml` replaces `ChartPlaceholder` in `DetailsPanel.qml`'s slot. It
takes `chart: Chart`, `plot: ChartPlot` and `lineLayer: Component` (K10), all required.
- One plot per group in a column, sharing x; the first group `Tokens.chartHeight` (160) tall,
  each further one `Tokens.chartGroupHeight` (96). Each plot is a `GraphsView` (transparent
  theme, Qt Graphs grid off, hidden `DateTimeAxis` for the x mapping, `ValueAxis` from the
  group's gadget with a `NumberLabel` `labelDelegate`; provisional, owner to confirm: Q4) and
  its `LineLayer`.
- Overlays over each plot area: `GridLines` (opaque `Tokens.gridLine`; Qt Graphs mis-blends
  translucent grid colors, D67), the crosshair (`Tokens.crosshairWidth`, dots at each series'
  value), and under the last plot `TimeAxis` (ticks, labels, zone abbreviation).
- Lines: observed `chartLineWidth` (2), others `chartSecondaryLineWidth` (1.5), the predicted
  series dashed (`Tokens.predictedDash`, [4, 3]) so it is told from observed without color
  (provisional: Q5). A dimmed line is an opaque tint toward the surface.
- `ReadoutCard`: a small `RaisedSurface` beside the crosshair, flipping sides at the plot's
  edge: the time in the zone, then a row per shown series (swatch or letter, label, value).
- Pointer: hover moves the crosshair; a drag pans; Ctrl (⌘ on macOS) with the wheel, or a
  pinch, zooms about the pointer. The plain wheel keeps scrolling the Details panel
  (provisional, owner to confirm: Q3). A "Reset zoom" `IconButton` shows while zoomed.
- Header: Expand and Download are enabled once `Ready` (`DetailsFrame.qml:125-135`).

### 7.2 The expanded chart (D58)

`ExpandedChart.qml` in a `ModalHost` over the window, inside `space6` margins, on the same
`Chart` with its `expandedPlot` (the panel's plot goes inactive while it is open; the viewport
carries both ways). Layout from A2's expanded chart:
- header: the chart's title, the station or set, the unit line; Overlay | Stacked
  (`SegmentedControl`, compare only); Table (a checkable `IconButton`); Export (opens the
  export dialog on this chart); Close;
- legend column: each series or member with its swatch or letter, label and the value at the
  cursor; the chips' visibility toggles;
- the plots, sharing the height (each at least 120);
- `OverviewBrush` (`Tokens.overviewHeight`, 64): a `LineLayer` of the whole span decimated once
  per content and width, the window as a band (accent border 2, handles 8 × 26); dragging the
  band pans, dragging a handle resizes, a click outside centres the window there. The brush is
  pointer-only; the plot's keys do the same (§7.5). Only in the expanded chart (provisional:
  Q18).
- Table view (C15): the visible window's samples, one row per time of the merged times (built
  on the pool, latest open wins), a column per shown series; a virtualized `ListView` of
  `NumberLabel` rows, one tab stop, ↑ ↓ move a row and announce it. Cut first if Phase 5
  runs late (provisional: Q17).
- Escape first clears a keyboard crosshair, then closes; focus returns to Expand (`ModalHost`).

### 7.3 Compare panel and map

- **Panel.** With one member or more, `DetailsFrame`'s header gains `Station | Compare n`
  (`SegmentedControl`). Compare mode shows the measure (`SegmentedControl`: Observed,
  Predicted, Residual), the member list, the candidate row, and the compare chart (`ChartView`
  on `CompareChart`'s plot). At 5 and 6 members the rows become two-column chips, as GM's A4.
- **Rows.** Letter badge, name, provider · datum · interval, peak value and time, state
  (loading count, failure with Retry, "sits out: no predictions"), show/hide, remove. The
  list is one tab stop: ↑ ↓ move, Space shows or hides, Delete removes, Enter highlights the
  line and the marker, Ctrl+Enter opens the member's Details. Named "B, Shell Beach LA, NOAA
  CO-OPS, MLLW, peak 1.06 m at Sep 11 19:00, shown".
- **Candidate row.** Dashed, with the hollow letter it would take and Add and Details buttons;
  at 6 members Add is disabled with the reason, announced.
- **Map.** `MapPointer::tapAt` takes the modifiers: Shift toggles membership, a plain tap
  selects as now. `MapMarks` adds a compare source (one feature per member with its slot):
  a ring in the slot color and a letter sprite (made by `GlyphSprite`, per theme and pixel
  ratio, as G7a's), drawn above the catalog markers; the highlighted member's ring filled.
- **Search.** Shift+Enter adds the current row (`StationSearch::addToCompare(row)`).
- Announcements: "Pilots Station East added to compare as E"; "Compare holds 6 stations";
  each member's fetch ending, as GD §4.6.

### 7.4 Export dialog

`ExportDialog.qml` (`DialogFrame`), opened by Download, the expanded chart's Export and the
brand menu's Export (enabled in Phase 5):
- scope (this station, or the compare set when Compare is shown), format (CSV, IMEDS, station
  netCDF, PNG, PDF; a refused format disabled with `export_problem`'s words), series (shown or
  all) and range (fetched or visible window) for data formats;
- Export opens `FileDialog` in save mode with `export_file_name`; its `accepted` starts the
  export; the dialog closes at once and the toast takes over (§6.4).

### 7.5 Keyboard, accessibility, tokens

**Keys.** A plot is one tab stop with the focus ring on its frame:
- ← → move the crosshair one sample of the primary series; Shift ← → one tick step;
- + and = zoom in about the crosshair, else the centre; − zooms out; 0 resets;
- Page Up and Page Down pan by half the window; Home and End go to the span's ends;
- Enter in the panel opens the expanded chart; Escape clears the crosshair.

**Accessibility.**
- The plot is `Accessible.Chart`, named "<title> chart, <station or set>", described by
  `Chart::description`: the series (and the hidden ones), the window in the zone, each
  group's range ("Observed from −0.12 m to 1.25 m"); the facts from `view::chart_facts`,
  worded in `app`.
- Each keyboard move of the crosshair announces the readout politely ("Sep 11 19:00 CDT:
  Observed 1.25 m, Predicted 0.98 m"). Hover does not announce.
- Every text is a `TextLabel` or `NumberLabel` (S10), the value-axis delegate included; the
  harness's plain-text check walks the chart, Qt Graphs' items included (§2.1, C1).
- The Table view is the readable alternative to the lines.

**Tokens** (`Tokens.qml`, values from A2 where it has them):

| Token | Light / dark | High contrast |
|---|---|---|
| `chartLineWidth`, `chartSecondaryLineWidth` | 2, 1.5 | 3, 2.5 |
| `crosshairWidth` | 1 (`textTertiary`) | 2 |
| `predictedDash` | [4, 3] | [4, 3] |
| `chartPointSize` | 4 | 5 |
| `chartGroupHeight`, `overviewHeight` | 96, 64 | |
| `brushHandleWidth`, `brushHandleHeight` | 8, 26 | |
| `compareSlots` | `projectPalette` slots 0–5 (GM's hues) | |
| `gridLine` | as now | `axisLine` |

The contrast test (`tests/ui/test_tokens.cpp`) gains every line color at 3:1 against
`surfaceSolid` (SC 1.4.11), in both themes and in high contrast. A series color that fails has
its OKLab lightness moved until it passes, D96's rule (provisional, owner to confirm: Q5): the
light `predicted` and the light amber of `seriesColors` are the known cases. The compare
slots keep D56's palette; identity rests on the letter beside every line (legend, readout,
line end), as GM proposed (provisional: Q6).

---

## 8. Testing

| Tier | What | Label |
|---|---|---|
| `core` | `IndexedSeries` against `summarize` on seeded random data (§5.1); block boundaries; sizes 0, 1, 63–65 | every preset; 90 % gate |
| `view` | `ColumnGrid` edges at extreme spans, `Columns` bounds (`STATIC_REQUIRE`); `decimate` per column against brute force and the bench's oracle; the sub-column rule pixel-equivalence (rasterized at 1 px in the test); runs with Missing, Dry, long steps, one sample; the point bound; `Viewport` anchor fixed under zoom, clamps, min span, bad factors (`STATIC_REQUIRE`); `time_ticks` over hand-made `ZoneOffsets` for UTC, America/Chicago (both transitions), America/Santiago (midnight skipped), Australia/Lord_Howe (30-minute DST), Asia/Kathmandu (+05:45), every step, the tick bound; `value_ticks` nice steps (`STATIC_REQUIRE`); `axis_key` and `axis_groups` tables; `nearest`; `assign_slot`; `member_series`; `export_problem` table; `export_file_name` | every preset; 90 % gate |
| `io` | `assemble` and `in_system` moved with their tests; CLI goldens unchanged | every preset |
| Fuzz | `fuzz_decimate` (bytes → times, samples, window, columns); `fuzz_time_ticks` (bytes → offsets table, window, width): no crash, no UB, bounds held | `fuzz` preset |
| `app` | `zone_offsets` from `QTimeZone` for the zones above; `ChartPlot` frames (lines per run, ticks, readout words) under `QCoreApplication`; inactive plot does nothing; viewport kept across re-display, reset on a new request; `Details::chart` per state, Cancel restore; `StationFetch` (the moved tests); `CompareSet` slots, cap, refusal; `CompareFetch` with `FakeTransport` and `ManualTime`: members independent, a failure isolated, range refetches all, units refetch none, removal cancels (`live_jobs() == 0`), stale drops 0; `[stress]` with members added and removed at random; `Export` per format into scratch directories, IMEDS refusal, cancel before and during the write (target unchanged), a read-only target, warnings worded, the 1 s toast | `qt`, every CI OS; 80 % gate |
| QML | `QuickHarness` with the stub line layer (K10): keys of §7.5, focus ring, tab order, the accessibility tree (role Chart, name, description), announcements; expanded chart open, Escape twice, focus return; brush drag; compare list keys and names; candidate row; export dialog and its disabled formats; plain text over each | `qt` |
| GUI | Xvfb and Mesa with Qt Graphs: the line's color at a sample, the background at a gap wider than a column and a line through one narrower, the crosshair pixel, dark theme, high contrast width, residual group stacked, Overlay and Stacked, compare rings and letters on the map; PNG export file's pixels; PDF export: the plot is paths (no image object in the file), page size by locale, the title's text present; the plain-text check over Qt Graphs' items; screenshots saved for review (D85) | `gui` |
| Bench | `tools/bench/chart_bench` on `view::decimate`; refill p50/p95 direct vs indexed; new scenarios 6 × 87,600 (6-minute year) overlay and 6 stacked views, reported, not judged | run by hand, Release |

No test asserts a duration. Qt tests turn the loop only through `drive_until`; a test waiting
for Qt Graphs' asynchronous shape waits for the second frame (`frameSwapped` count), never a
sleep.

---

## 9. Work packages

Each is one agent's work, a day or less, ends with the quick gate green and is reviewed by the
listed reviewers before merge. Phase 5's roster row: conor-hoekstra, neckbeard-nate; ben-deane
for types, bryce-lelbach for threads, architecture-clarity-reviewer (lead) for app and QML,
uncle-bob-martin for the CLI and readability.

**C1 — Qt Graphs probe.** 0.5. `mov_ui_qml` links `Qt6::Graphs`; a probe test settles the
"to verify" rows of §2.1: a `NumberLabel` `labelDelegate` and the plain-text check; a hidden
`DateTimeAxis` makes no text; lines added through `addSeries` from a `Component` and filled by
`replace` from C++; the second-frame rule; `grabToImage` of a `GraphsView` under Xvfb; whether
`GraphsView` warns on the software renderer. Files: `tests/ui/test_graphs_facts.cpp`, its QML.
Records the answers in §2.1. Reviewers: neckbeard-nate (lead), architecture-clarity-reviewer.

**C2 — `core::IndexedSeries`.** 1. `mov/core/indexed_series.hpp`, `src/core/indexed_series.cpp`;
tests `tests/core/test_indexed_series.cpp`; a hidden benchmark against `summarize`. Reviewers:
ben-deane (lead), conor-hoekstra, neckbeard-nate.

**C3 — runs and M4.** 1. `view::GapRule`, `line_runs`, `Columns`, `ColumnGrid`, `decimate`
(§5.2–5.3) in `mov/view/decimate.hpp`; tests (with `STATIC_REQUIRE` for the grid) and
`fuzz_decimate`. Reviewers: conor-hoekstra (lead), neckbeard-nate, ben-deane.

**C4 — ticks.** 1. `ZoneOffsets`, `time_ticks`, `value_ticks` in `mov/view/chart_ticks.hpp`;
tests and `fuzz_time_ticks`. Reviewers: ben-deane (lead), conor-hoekstra, neckbeard-nate.

**C5 — viewport, axes, readout.** 0.75. `Viewport`, `axis_key`, `axis_groups`, `autoscale`,
`nearest`, `value_decimals` in `mov/view/chart_viewport.hpp`, `chart_axes.hpp`. Reviewers:
ben-deane (lead), conor-hoekstra.

**C6 — `io::assemble`.** 0.5. `assemble`, `in_system`, `StationColumns`, `UnitConflict`,
`UnitRefused` move from `src/cli/series_output.*` to `mov/io/series_table.hpp`; the CLI calls
them; tests move; goldens byte-identical. Reviewers: neckbeard-nate (lead), uncle-bob-martin.

**C7 — compare and export rules.** 0.75. `CompareSlot`, `assign_slot`, `Measure`,
`member_series`, `SitsOut`; `export_problem`, `export_stations`, `export_file_name`;
`chart_facts`. Reviewers: ben-deane (lead), architecture-clarity-reviewer, conor-hoekstra.

**C8 — `StationFetch`.** 1. Extracted from `SelectionFetch` (§6.3), no change of behavior; its
tests and `[stress]` (`ctest --repeat until-fail:200`). Reviewers: bryce-lelbach (lead),
ben-deane, neckbeard-nate.

**C9 — `Chart` and `ChartPlot`.** 1. §6.1 with its list models and gadgets, `zone_offsets`,
label and readout wording, `picture`, cost hook; app tests over hand-built content.
Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach, uncle-bob-martin.

**C10 — Details feeds the chart.** 0.75. `display_series` builds `IndexedSeries` and runs;
`derive_display` adds `ZoneOffsets`; `Details::chart`; visibility forwarded; GD §11 item 8.
Tests: §8 `app` rows for Details. Reviewers: architecture-clarity-reviewer (lead),
bryce-lelbach.

**C11 — bench on the real decimation.** 0.75. `chart_bench` uses `IndexedSeries` and
`view::decimate` (the stand-in stays as the test oracle of C3); the two compare scenarios;
measures refill direct and indexed, Release, dev host; records the numbers here and applies
K3's trigger. The D69 judged scenario is unchanged. Reviewers: neckbeard-nate (lead),
conor-hoekstra.

**C12 — the chart drawn.** 1. `ChartView`, `LineLayer`, `GraphsLineFeeder`, `GridLines`,
`TimeAxis`, value axis; tokens and contrast cases; `DetailsPanel` uses it; the stub layer for
the harness; packaging carries Qt Graphs, `--self-test=render` draws a chart, Qt licenses
refreshed. Tests: harness (structure, a11y tree), GUI pixels (line, gap, dark, high
contrast), package smoke. Reviewers: architecture-clarity-reviewer (lead), neckbeard-nate,
uncle-bob-martin.

**C13 — interaction.** 1. Crosshair, `ReadoutCard`, hover, drag, Ctrl-wheel and pinch, the keys
and announcements of §7.5, Reset zoom. Reviewers: architecture-clarity-reviewer (lead),
uncle-bob-martin, bryce-lelbach.

**C14 — expanded chart.** 1. `ExpandedChart`, `OverviewBrush`, legend at the cursor, Expand
enabled, the panel plot inactive while open, focus return. Reviewers:
architecture-clarity-reviewer (lead), uncle-bob-martin.

**C15 — Table view.** 0.75. Merged times on the pool, the lazy row model, `ChartTable.qml`.
Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach. First to cut.

**C16 — data export.** 1. `app::Export` (§6.4), writers on the pool and the queue, toasts.
Reviewers: architecture-clarity-reviewer (lead), bryce-lelbach, neckbeard-nate.

**C17 — export dialog.** 0.75. `ExportDialog`, `FileDialog` save, Download and the brand menu's
Export enabled. Reviewers: architecture-clarity-reviewer (lead), uncle-bob-martin.

**C18 — PNG and PDF.** 1. `ImageExport`, `ChartPainter`; the paint measured (§4). Tests: GUI
PNG pixels, PDF structure. Reviewers: neckbeard-nate (lead), architecture-clarity-reviewer,
bryce-lelbach.

**C19 — compare set.** 0.75. `CompareSet`, member choices, candidate, the panel mode state.
No network. Reviewers: ben-deane (lead), architecture-clarity-reviewer, uncle-bob-martin.

**C20 — compare fetch.** 1. `CompareFetch` over `StationFetch`, member derivations and states;
`[stress]`. Reviewers: bryce-lelbach (lead), ben-deane, neckbeard-nate.

**C21 — compare chart.** 0.75. `CompareChart`: measure, axis groups, Overlay and Stacked
layouts, letters in readout and at line ends. Reviewers: architecture-clarity-reviewer
(lead), conor-hoekstra, uncle-bob-martin.

**C22 — compare panel.** 1. §7.3's panel, rows, candidate row, Add to compare, Shift-click
(`tapAt` modifiers), Shift+Enter in search, announcements. Reviewers:
architecture-clarity-reviewer (lead), uncle-bob-martin, bryce-lelbach.

**C23 — compare marks.** 0.75. The compare source, rings and letter sprites, highlight.
Tests: GUI pixels of a ring and a letter. Reviewers: architecture-clarity-reviewer (lead),
bryce-lelbach, neckbeard-nate.

**C24 — compare in the expanded chart and export.** 0.75. Overlay | Stacked in
`ExpandedChart`; compare scope in the export dialog and `Export`. Reviewers:
architecture-clarity-reviewer (lead), neckbeard-nate.

**C25 — project stations in the chart.** 0.5, after G13. A project station's series (from
memory, no fetch) become `Details`' display and so the chart; a project station can join the
compare set. Reviewers: architecture-clarity-reviewer (lead), ben-deane.

**C26 — phase integration.** 1. Screenshot set, the C11 and C18 numbers recorded, an
accessibility sweep, §12's sync items, then the phase-end reviews: architecture-clarity-reviewer
on the whole diff, documentation-reviewer and prose-editor on `docs/` and public headers.

**C-R — own line renderer, only if GH1 fails.** 3–4, split into two packages when scheduled
(§2.3). Reviewers: neckbeard-nate (lead), bryce-lelbach (render thread),
architecture-clarity-reviewer.

| WP | Depends on | Size | Wave |
|---|---|---|---|
| C1 | — | 0.5 | 1 |
| C2 | — | 1 | 1 |
| C4 | — | 1 | 1 |
| C5 | — | 0.75 | 1 |
| C6 | — | 0.5 | 1 |
| C8 | — | 1 | 1 |
| C3 | C2 | 1 | 2 |
| C7 | C5, C6 | 0.75 | 2 |
| C9 | C3, C4, C5 | 1 | 3 |
| C11 | C3 | 0.75 | 3 |
| C19 | C7 | 0.75 | 3 |
| C10 | C9 | 0.75 | 4 |
| C23 | C19 | 0.75 | 4 |
| C12 | C1, C10 | 1 | 5 |
| C16 | C6, C7, C10 | 1 | 5 |
| C20 | C8, C10, C19 | 1 | 5 |
| C13 | C12 | 1 | 6 |
| C17 | C16 | 0.75 | 6 |
| C21 | C9, C20 | 0.75 | 6 |
| C14 | C13 | 1 | 7 |
| C18 | C12, C17 | 1 | 7 |
| C22 | C13, C21 | 1 | 7 |
| C15 | C14 | 0.75 | 8 |
| C24 | C14, C18, C22 | 0.75 | 8 |
| C25 | C10, G13 | 0.5 | after G13 |
| C26 | all | 1 | 9 |

Every package in a wave can run in parallel with the others in it. About 22 days of work; the
critical path is about 8.5:

`C2 → C3 → C9 → C10 → C12 → C13 → C14 → C24 → C26` (1 + 1 + 1 + 0.75 + 1 + 1 + 1 + 0.75 + 1)

The export path (`C10 → C16 → C17 → C18`) and the compare path (`C5 → C7 → C19`, then
`C20 → C21 → C22`) both finish before C14 does, so they have slack.

Cut order if the phase runs late: C15, then C25 (to Phase 6), then C23 (members are told apart
by the panel only).

---

## 10. Risks

| Risk | Mitigation |
|---|---|
| GH1 fails on a target | §2.3: C-R swaps the line layer only; the bench is an upper bound for the app |
| Qt Graphs' label items are not plain text, or its `GraphsView` warns on the software renderer | C1 first; value labels as an overlay (the C-R path) if the delegate fails; the stub layer for `qt` tests (K10) |
| Many `LineSeries` for gappy data | K2 bounds lines by visible gaps; the pool never shrinks during a plot's life; C11 measures a gappy year |
| GUI-thread decimation too slow on a real machine | K3's trigger and its pool design; the cost hook makes it visible |
| Qt Graphs' asynchronous shape shows a refilled line one frame late | Accepted (the bench's `first_frame_ms`); tests wait for the second frame |
| DST and odd offsets in ticks | `view` cases per zone shape (§8); `app` cases against `QTimeZone` |
| `QPdfWriter` paint time on the GUI thread | Measured in C18, bounded by decimation at page resolution |
| Packages miss the Qt Graphs module or its dependencies | C12's self-test chart and smoke test |
| Compare is the largest part and touches the fetch | `StationFetch` extracted with unchanged tests first (C8); compare packages last in the cut order after C15 and C25 |
| Compare colors overlap the provider and project colors | Letters everywhere (Q6) |
| 6.11.3's `cancelChain` hang (QTBUG-151272) | `StationFetch` keeps GD §3.4 rule 2; `[stress]` in C8 and C20 |

---

## 11. Questions for the owner

Each has the provisional answer Phase 5 builds on (D112). An answer that differs changes the
named package only.

| # | Question | Provisional answer | Changes |
|---|---|---|---|
| Q1 | Build the chart on Qt Graphs before GH1's verdict? | Yes, behind the line-renderer boundary; C-R only if GH1 fails (§2.3) | C-R |
| Q2 | When does a line break besides Missing and Dry samples? | At a step over 3 × the series' median step; a gap inside one pixel column is not drawn (pixel-identical) | C3 |
| Q3 | Does the plain wheel zoom the panel chart? | No: Ctrl/⌘ + wheel or a pinch zoom in the panel, the plain wheel scrolls the panel; in the expanded chart the plain wheel zooms | C13 |
| Q4 | Qt Graphs' value labels or ours? | Qt Graphs' with a `NumberLabel` delegate (D67); ours only if C1 finds the delegate leaves non-plain text | C1, C12 |
| Q5 | Series colors under 3:1 (light `predicted`, the amber)? | D96's rule extended to line colors: OKLab lightness moved until 3:1; the predicted series also dashed | C12 |
| Q6 | Compare slot colors overlap the provider and project hues | Accepted, with letters wherever a color shows (GM's A); no separate palette | C12, C23 |
| Q7 | Compare measures | Observed, Predicted, Residual; a member without the measure stays, dimmed, with the reason; changing the measure fetches nothing | C7, C21 |
| Q8 | Mixed quantities and axis groups | Allowed, each in its own group; `water_level_prediction` shares `water_level`'s axis and `wind_gust` `wind_speed`'s; the panel shows at most 3 groups, the expanded chart all | C5, C21 |
| Q9 | Per-member query exceptions | None in Phase 5: a member keeps the choice it had when added (the user's for the selected station, defaults otherwise); range, units and zone are shared | C19 |
| Q10 | Undo after removing a member | None; removal is explicit and announced | C19 |
| Q11 | Is the compare set remembered? | For the run only; sessions in Phase 6 | C19 |
| Q12 | What does a data export hold? | The shown series over the fetched range in display units (netCDF in canonical units), with a visible-window option; IMEDS only with one series per station | C16 |
| Q13 | Compare data export | One station per member: long CSV (D27, no union or resampling), multi-station netCDF, IMEDS of one measure | C24 |
| Q14 | Image themes and page | PNG as drawn, at least 2× pixels; PDF in light colors, landscape, Letter or A4 by locale, with a title block | C18 |
| Q15 | Series JSON from the app? | Not offered (the plan lists CSV, IMEDS, netCDF; the CLI has JSON) | C16 |
| Q16 | Cross-station statistics (peak lag, peak difference) | Phase 6, with D53's measures | — |
| Q17 | Table view in v5.0 | Yes, in the expanded chart; first to cut | C15 |
| Q18 | Overview brush in the panel? | Expanded chart only | C14 |
| Q19 | Show IMEDS' `rows_omitted` (Phase 2 open item 8)? | In the done toast's details, with the other writer warnings | C16 |
| Q20 | Manual y range, log axes | Not in Phase 5; y follows the visible window | — |
| Q21 | A shortcut for Add to compare or Export? | None beyond Shift-click and Shift+Enter in search | C22 |

---

## 12. Sync items for other documents

Each is applied when the package that builds it lands.

| Document | Change | WP |
|---|---|---|
| `docs/core-design.md` §2.10 | The recipe is built: `core::IndexedSeries` and `view::decimate`; step 4's "a column with `has_gap()` ends the polyline" became runs and K2 | C2, C3 |
| `docs/gui-design.md` §1.3, §11 item 8 | The chart slot is `ChartView`; the chart's zone and units come from `Ready` | C10, C12 |
| `docs/gui-design.md` §4.3 | `SelectionFetch` over `StationFetch` (as built) | C8 |
| `docs/gui-design.md` §6.1 | Chart tokens and the line-color contrast cases | C12 |
| `docs/cli.md`, `src/cli/include/mov/cli/series_output.hpp` | `assemble` and `in_system` are io's | C6 |
| `docs/rearchitecture-plan.md` §2.5 | M4 with a block index; PDF via `QPdfWriter` from the chart model (D68); Qt Graphs linked by `ui` only | C12, C18 |
| `docs/packaging.md` | Qt Graphs in the packages and its licenses; the self-test chart | C12 |
| `tools/bench/chart_bench/README.md` | The real decimation; the new scenarios; the stand-in as oracle | C11 |
| `CLAUDE.md` Build | The chart tests (stub layer for `qt`, Qt Graphs for `gui`), the two new fuzz targets | C12, C3, C4 |
