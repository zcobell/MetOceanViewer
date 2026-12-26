# MetOceanViewer v5 — Phase 6 design: model data, high-water marks and sessions

Status: **draft 1** (2026-12-25), for the owner's review. Nothing of it is built. The questions
in §10 are open; each has a recommendation, and the text above it assumes that recommendation.
References to code are to commit `926aa37e` (`ui-loose-ends`, for `phase5`).

**Reading order.** §0 (overview, decisions) → §1 (scope) → the parts, §2 to §7 → §9 (work
packages) → §10 (questions).

Other pages: `docs/rearchitecture-plan.md` (plan), `docs/gui-design.md` (GD),
`docs/chart-design.md` (CH), `docs/core-design.md` (CD), `docs/providers-design.md` (PD),
`docs/legacy-formats.md` (LF), `docs/v5-extras.md` (EX).

| Tag | Meaning | Defined in |
|---|---|---|
| `D#` | owner decision | plan §6 |
| `L#` | this page's own decision | §0.3 |
| `Q#` | question to the owner; `CH Q#` is the chart page's | §10 |
| `P#` | work package | §9 |

---

## 0. Summary

### 0.1 What the user gets

1. **Model output through Add data.** ADCIRC (ASCII and netCDF) and D-Flow FM files, with an
   options pane for what a file does not say.
2. **Model against observation.** A model station is paired with the gauge beside it. Details
   draws both, and lists bias, RMSE, R² and the other measures of D53.
3. **High-water marks.** Marks colored by their error on the map, a scatter plot with its
   regression, and the statistics.
4. **Sessions.** `.movs` files that hold the data they show, with Open, Save, Open recent, and a
   question before unsaved work is lost.
5. **Import of v4 sessions** (`.mvs`).

### 0.2 What is there already

| Need | State | Where |
|---|---|---|
| Readers for ADCIRC, D-Flow FM, HWM CSV | built and tested, the text readers fuzzed | `src/io/include/mov/io/adcirc_ascii.hpp:98`, `adcirc_netcdf.hpp:87`, `dflow.hpp:154`, `hwm_file.hpp` |
| File detection for all of them | built; Add data lists them as "later" | `file_type.hpp:130`, `src/view/include/mov/view/add_data.hpp:72` |
| HWM classes, regression, statistics | built, with exact golden values | `src/core/include/mov/core/hwm.hpp:146`, `hwm_stats.hpp:269` |
| Observed minus predicted | built; joins equal times only | `src/core/include/mov/core/series_ops.hpp:364` |
| Vertical offset, time shift, scale | built, no caller in the app | `series_ops.hpp:396`, `:441`; `datum_shift.hpp:41` |
| Great-circle distance; the point index | built; `nearest_on_ground` is not | `great_circle.hpp:25`; GD §5.3 |
| One station's fetch as an object of its own | built | `src/app/include/mov/app/station_fetch.hpp:272` |
| Atomic writes; JSON reading with limits; gunzip | built; there is no gzip *writer* | CD §4.4; `src/io/include/mov/io/detail/json.hpp:41`; `gzip.hpp` |
| Session commands and their keys | listed, disabled | `src/ui/qml/ShellActions.qml:30-78` |

### 0.3 Decisions made here

| # | Decision | Why |
|---|---|---|
| L1 | A project layer has a **role**, *Model* or *Observations*. ADCIRC and D-Flow layers are Model; station netCDF and IMEDS start as Observations and can be switched. | A station netCDF may hold either, and pairing must know. |
| L2 | What the user states or changes about a layer is kept **beside** the file's data, never written into it: a *statement* (quantity, unit, datum) and an *adjustment* (vertical shift, time shift). | It can be undone, and a session stores both. |
| L3 | Observations from the user's own files are paired before a network's gauge; within each, the nearest wins. | A user who adds observations wants to compare with them. |
| L4 | A layer whose datum differs from the gauge's is not shifted (D52). Instead **the gauge is asked for in the model's datum**, where the network offers it. | No number of ours enters the comparison. |
| L5 | A high-water mark is not a station: it has its own reference type, so it cannot enter Compare or favorites. | `ProjectStationRef` leads to a time series everywhere (`station_ref.hpp:31`). |
| L6 | An HWM layer's classes stay as they were when it was added; a change of display units converts the legend and never recolors a mark. | Colors that change with a unit would be read as changed errors. |
| L7 | `.movs` is JSON compressed with gzip; plain JSON is read too. | Text of numbers shrinks well, and a user can unpack or edit it. |
| L8 | A `.movs` names its source files without their folders, and opening one reads no other file and sends no request. | Portable (D57), private, and safe with a file from a stranger. |
| L9 | Opening builds everything off the GUI thread, then swaps it in within one turn. A file that fails leaves the open session as it was. | Half a session is worse than none. |
| L10 | Dropping a `.movs` opens it; dropping a `.mvs` imports it into the open session. | The first is a whole session, the second v4's list of series. |
| L11 | A layer's color is a palette slot or a color of the user's own. | D56's override; v4 sessions bring colors. |
| L12 | No autosave and no recovery after a crash in v5.0. | Their own design; the atomic save already protects the file. |

---

## 1. Scope

**In Phase 6:** §2 to §7 below, taken from the plan (§5 item 6, §2.6, D51 to D57, D71, D73, D74,
D78), GD §1.2 and CH §1.2: the options pane, pairing, shifts by hand, D53's measures, statistics
over the chart's window, cross-station peaks (CH Q16), project colors, exports of model data and
marks, macOS' open-file event, and a screen-reader pass on each OS.

**Not in Phase 6:**

| What | Why |
|---|---|
| Automatic datum conversion of model output | D52. A `DatumTable` that carries its station (Phase 2's open item 12) is therefore not needed here either; it stays open. |
| Vector rotation by meridian convergence | D28 |
| Spectra, exceedance, fits over many storms (EX #15) | after Phase 6 |
| A link that reproduces a view (EX #16) | rejected in EX |
| Autosave, several windows or sessions at once | L12 |
| Drags other than files | D66 |

---

## 2. Add data: model files and options

### 2.1 What the user sees

Adding works as now (GD §4.9): drop or choose files, and each gets a row with its status. A row
that needs input says "Needs options", the dialog opens (D55), and selecting the row shows its
options in the pane beside the list. **Add** reads the file; **Add all** does so for each row
whose options are complete. Files of one kind added together offer "Use these for all 6 ADCIRC
files", since a run writes several.

| Kind | Asked for | Starts as |
|---|---|---|
| ADCIRC ASCII | what it holds; the station file; cold start (UTC); coordinate system; datum | the two kinds that fit the header's column count (elevation or pressure; velocity or wind); the station file is never guessed |
| ADCIRC netCDF | cold start (UTC), only when the file has no usable date; coordinate system; datum | the file's date, shown and editable |
| D-Flow FM history | variable; layer, for a 3D variable, "1 is the bottom"; coordinate system; datum | water level when the file has it |
| High-water marks | the unit (the file has none); classes, under "More" | feet or metres by the display units |

- **Coordinate system** is an EPSG number, 4326 at first, with its name beside it once known. The
  readers warn when it contradicts the file (`crs_mismatch`, `adcirc_netcdf.hpp:83`).
- **Datum** applies to elevations only: "Not stated" or one of `core::VerticalDatum`'s. It is
  asked for because the ADCIRC and D-Flow readers find none in the file, and nothing can be
  compared without it (Q5).
- **Remembered:** the coordinate system and the datum used last, for the next file of the run
  only, until the application closes. A cold start is never carried to another run.
- A file with more than one thing to show (a D-Flow history has many variables) becomes one layer
  per variable that is ticked.

**A layer's row** in the Data tab gains a menu: Rename, Color (the eight palette slots, then a
color of one's own), Role, "Units and datum…" (L2's statement, also for an IMEDS or v4 file
whose series is only called `value`), "Shift…", Zoom to, Remove.

**Shift** is by hand (D52), for a whole layer: a height in metres or feet, with the datum that the
result is on, and a time in hours and minutes. A shifted layer always says so in its row and in
the chart's legend: "+0.12 m to MLLW, +1 h".

### 2.2 Types and layers

| Layer | New |
|---|---|
| `io` | nothing for reading; `FileType` gains `session` and `legacy_session` (§5, §6) |
| `view` | `AddOptions = variant<AdcircAsciiOptions, AdcircNcOptions, DflowOptions, HwmOptions>`, each a form's plain values; `complete(options, inspected) -> expected<ReadRequest, MissingOption>` makes `io`'s request, so no reader is called with a guess. `LayerRole`; `LayerStatement{optional<QuantityId>, optional<Unit>, optional<VerticalDatum>}`; `LayerAdjustment{optional<VerticalShift{Length by; optional<VerticalDatum> onto}>; Time::duration time; Calibration imported}`; `LayerColor = variant<PaletteSlot, OwnColor>` |
| `app` | `AddData` gains a stage between detection and read: *inspect* (`inspect_adcirc_netcdf`, `inspect_dflow` on the netCDF queue, the ASCII header on the pool), then a wait for `AddOptionsForm`, a `QObject` over the row's `AddOptions` |
| `ui` | the pane in `AddDataDialog.qml`; `LayerMenu.qml`, `ShiftDialog.qml` |

- `AddRoute::later` goes; its rows become `inspect_netcdf`, `inspect_text` and `read_marks`.
- `ProjectLayerData` (`project_layer.hpp:24`) holds a `StationTable`, which marks are not. Its
  content becomes `variant<StationContent, MarkContent>`; the name, the summary and the map
  payload stay outside it.
- **Adjusted series are made on use.** Details, Compare, the statistics and export ask one
  function, `view::adjusted(TimeSeries, LayerStatement, LayerAdjustment)`, on the pool. The table
  is shared and never copied. The order is: statement, imported scale, vertical shift, time shift.
- A waiting row holds no queue slot and does not hold back the layers behind it:
  `commit_in_order` (`add_data.hpp:305`) must pass over files that wait for the user.

### 2.3 Errors and limits

- The readers' errors are shown as they are now, under the file's name. A wrong option comes back
  to the pane with the field marked (`cold_start_required`, `unsupported_crs`,
  `station_count_mismatch`) and not as a failed file.
- A read is limited to 2²⁷ values and 1 GiB (`read_limits.hpp:31`). For a file past that, the row
  gives its number of stations and times. Reading only some of the stations is not offered yet,
  though the readers can do it (`AdcircNcRequest::stations`).
- **No real D-Flow FM file has been read yet**, nor an ADCIRC netCDF file with a real NCDATE
  (D26; Phase 2's open item 14). See Q9.

### 2.4 Tests

`view`: `complete` for each missing field and each kind; `adjusted` against each `core` operation
and their order; a statement never overrides a unit the file has. `app`: each kind through
detection, inspection, options and read; cancel while waiting; a waiting row among others; "for
all" on a mixed list. `qt`: the pane's keys, names and marked fields. `io`'s own tests exist.

---

## 3. Model against observation

### 3.1 What the user sees

**Choosing a gauge** that a shown Model layer has a station beside: Details draws the observed
series and one line per model layer, in the layer's color. **Choosing a model station** shows the
same comparison from the other side; the paired gauge is fetched over the model's time.

Below the chart, a section "Model comparison":

```
Paired with 8761724 Grand Isle, LA · 43 m                       Change…
                     Bias     RMSE     R²     Peak error
■ Run A (fort.61)   +0.04 m   0.11 m   0.96   −0.08 m, 12 min early
■ Run B (fort.61)   −0.10 m   0.19 m   0.91   −0.31 m, 30 min late
1,412 of 1,440 observations · datum NAVD88            All measures
```

- **All measures** opens the full table, with the number of matched times and how each measure
  is defined.
- **Change…** lists the stations within reach that measure the same thing, with their distance,
  and "None". A station that the user picks can lie farther away than the tolerance. The choice
  holds for that model station, and is saved with the session.
- **The tolerance** (100 m, D71) is in Settings as the default for new sessions and in the same
  list for this one: "Pair stations within [100] m".
- **Another time.** When the model run lies outside the range asked for, its row says "Run A
  covers 24 Aug to 1 Sep 2005" with a button "Show that time", which sets the range.
- **Window.** The expanded chart has "Statistics for: whole range | visible window", for this
  table and the tiles above it. The window's are worked out when a pan or zoom has settled.
- **Compare** gains the measures "Model" and "Model − observed", per layer, beside Observed,
  Predicted and Residual. A member without a pair sits out with the reason, as now. The list
  also shows each member's peak against the highlighted one: "0.21 m higher, 38 min later"
  (CH Q16).

When a comparison cannot be made, the section says why, with the way out:

| Case | Text and action |
|---|---|
| no station within the tolerance | "No gauge within 100 m. The nearest is 1.2 km away." Pair with it |
| the layer's datum is not stated | "Run A's datum is not stated." State it… |
| the gauge does not offer that datum | "This gauge has no NAVD88. Run A was not shifted." Shift… |
| units or quantities that do not compare | the reason, as `ResidualErrc` has it now |
| fewer than 2 matched times | "No common times" |

### 3.2 Measures (D53, for review: Q3)

`o` is observed, `m` model, `e = m − o`, over the `n` matched times; a bar is a mean.

| Measure | Definition | Undefined when |
|---|---|---|
| Bias (mean error) | `ē` | — |
| RMSE | `√(mean of e²)` | — |
| R² | the squared correlation of `o` and `m` | either is constant |
| Willmott index of agreement | `1 − Σe² / Σ(abs(m − ō) + abs(o − ō))²` | its denominator is 0 |
| Nash–Sutcliffe | `1 − Σe² / Σ(o − ō)²` | `o` is constant |
| Scatter index | `RMSE / ō` | the quantity can be 0 or below (a water level): not shown for those |
| Peak error | `max m − max o` | — |
| Peak timing | time of `max m` − time of `max o` | — |

- R² here is not the HWM page's: that one is uncentred for a line through the origin (D25). The
  table's explanation says so.
- The peaks are each series' own highest value inside the time that both cover, not of the
  matched samples: a 6-minute gauge's peak must not be lost because a run writes every half hour.
  A peak at either end of that time is marked, since the true one may lie outside.
- Directions have none of these measures: 359° and 1° are 2° apart, not 358°.

**Matching times (Q4).** The model is interpolated linearly to the observations' times, between
two consecutive values at most an hour apart, never across a Missing or Dry one. At a common time
that is the value itself. At a one-hour step, the error for an M2 tide is at most about 3 % of its
amplitude (`(ωΔt)²/8`); at half an hour, 0.8 %. Observations without a model value are left out and
counted, and those at times when the model is dry are counted apart. `core::residual` stays as it
is, on equal times: its two series come from one network.

### 3.3 Types and layers

| Layer | New |
|---|---|
| `core` | `skill.hpp`: `matched(obs, model, MatchRule) -> expected<Matched, ResidualErrc>`, `skill(Matched) -> Skill`, whose measures are `optional` each. `Matched` holds the triples and the counts. `PointIndex::nearest_on_ground(Location, Length)` (GD §5.3) |
| `view` | `pairing.hpp`: `pair_of(ModelStation, Candidates, Length tolerance, ManualPairings) -> Pairing`, `Pairing = variant<Paired{StationRef, Length distance, PairedBy}, NoneNear{optional nearest}, UnpairedByUser>`; `can_observe(station types or schema, Quantity)`; `SeriesRole::model`; `Measure` becomes a variant with `Model{LayerId}` and `ModelMinusObserved{LayerId}` |
| `app` | `Pairings` (tolerance, manual pairs); `ModelComparison`, which follows the selection and gives Details the model series and the table; `PairFetch`, a `StationFetch` for the gauge of a selected model station |
| `ui` | `ModelComparison.qml`, `SkillTable.qml`, `PairingDialog.qml` |

- **The sums are the HWM ones.** `core::Moments` (`hwm_stats.hpp`) already joins the means and
  the second moments of `x`, `y` and `e`, and gives bias, RMSE, R² and Nash–Sutcliffe. P1 takes
  the numeric part out of it, so that both use it; the HWM golden values must not change by a
  bit. Willmott's index needs the mean of `o` first, so it is a second pass.
- **Which gauges measure the quantity.** A CO-OPS station's catalog entry says what it offers. An
  NDBC station's type says only what platform it is (`ndbc.buoy`), and a USGS site's series are
  known once they are asked for. Such a station is a candidate for the quantities its network
  serves, and can turn out to have none: the section then says so.
- **One axis.** Series share a pane only when `view::axis_key` agrees (`axis_key.hpp`), and an
  unstated datum never does. So a model without a datum gets its own pane: seen, not compared.
- **The gauge's datum** (L4) is chosen when the comparison is first shown, unless the user has
  chosen one for that station. The Datum field shows it as usual.
- **Politeness.** Showing a model station sends the requests that choosing its gauge would, once,
  through the request gate. Moving the pointer over model stations fetches nothing.

### 3.4 All stations of a run (Q7)

A layer's menu has "Compare all stations…": a table with a row per pair, its measures, sortable,
where a click selects the station, and CSV export. It fetches each gauge that is not in the
cache over the run's time, so it starts with a count ("38 gauges to fetch"), runs as one job with
progress and Cancel, and goes behind everything else at the gate
(`fetch::Priority::background`). A gauge that fails is a row with the reason. Runs longer than what
the network serves in one request are split by the providers as now.

### 3.5 Tests

`core`: the measures against exact values from a Python script, as the HWM golden file has them
(CD §3); a perfect model; a constant series; matching against a brute-force join over generated
times, across gaps, at the hour limit; `nearest_on_ground` against `core::distance` over all points,
at the poles and the antimeridian. `view`: pairing order, tolerance edge, manual pair whose layer
or station is gone. `app`: selection from both sides gives one comparison, with
`FakeTransport`; a removed layer; the gauge's datum follows the model's and the user's choice
wins; a run outside the range. `qt`: the section's names and keys, the reasons.

---

## 4. High-water marks

### 4.1 What the user sees

**On the map** each mark is a disc in the color of its error class, the ramp `Tokens.hwmClasses`
(`Tokens.qml:158`) from blue (model too low) to red (too high). A dry mark is an empty ring, as
v4 drew it white. The layer's row opens to show the legend, with the count in each class:
"−1.0 to −0.5 m · 14". The discs lie above the network layers, like all project data (D108).

**Choosing a mark** shows its card: observed, modeled, error, ground, the water's depth over the
ground, the class, the position, and "Mark 37 of gustav.csv". The file has no names (LF §6).

**The scatter plot** is reached from the layer's menu and from a mark's card. It is a card of
its own in the panel, and Expand shows it large (D58's frame):
- modeled over observed, one scale for both axes, so that the 1:1 line is a diagonal;
- the regression line with its equation; "Through zero" switches the intercept (Q8);
- the band `y = x ± kσ`, off at first; k is 1, 2 or 3;
- discs in their class color (v4's "color dots", now the only way);
- hover or arrow keys walk the marks; the mark is ringed on the map as well, and Enter selects it;
- below: marks, wet, dry, slope, intercept, R², mean error, standard deviation. Dry marks are
  counted and never enter a sum (D16).

**Classes.** "Classes…" edits the seven breaks, in the unit of the layer's file. A list that does
not rise is refused at the field that breaks it, as is a break that is not finite. "Use for new
layers" writes the user's default, one per unit (`defaults/hwmBreaksMeters`,
`defaults/hwmBreaksFeet`), and Reset returns to `ErrorClasses`' defaults (D54).

### 4.2 Types and layers

| Layer | New |
|---|---|
| `view` | `MarkContent`, the marks, the file's unit and an `ErrorClasses`; `hwm_payload` (a feature per mark, with its class as a property); `MarkRef{LayerId, uint32}` and `Selected = variant<StationRef, MarkRef>`; `HwmPlot`: the common range, ticks, the lines clipped to it, the discs by class; `nearest_mark(HwmPlot, point)` |
| `app` | `HwmLayerModel` (legend, breaks, statistics), `HwmPlotSurface` (size in, drawing and readout out, as `ChartSurface`) |
| `ui` | `ScatterPlot.qml`, `MarkCard.qml`, `ClassesDialog.qml`; the marks' layer in `StationMapStyle.qml` |

- The class on the map, in the plot and in the legend is `core::classify`'s and nothing else's:
  its ties go by a decimal grid (CD §3), which a comparison in the map's style would not repeat.
  So a change of breaks makes the payload anew, on the pool.
- `HwmPlot` uses `view::PlotRange` and `view::value_ticks` for both axes; `app::Chart` stays a
  time chart.
- **Drawing.** One filled `Shape` path per class, not an item per mark: an item each is what the
  chart's markers cost (`decimate.hpp:29`). Marks of one class that fall on one pixel are drawn
  once. P7 measures it with 10,000 marks.
- `Selection` holds a `Selected`. Compare, favorites and search keep taking `StationRef`, so the
  compiler shows every place that must decide what a mark means to it (L5).

### 4.3 Errors and limits

- `HwmStatsError` has four cases (`hwm_stats.hpp:265`). Each gets a sentence, and the plot
  still shows: "All 12 marks are dry", "One wet mark: no regression", "All observed heights are
  equal: no regression".
- A header-only file is not detected as HWM (Phase 2's open item 5); its row says that the file is
  not recognized, and the options pane is not offered.
- Fewer than eight classes in use is normal; the legend keeps all eight, with their zeros.

### 4.4 Tests

`view`: payload classes against `classify`, also after an edit; the plot's lines clipped at every
side; equal scales; the golden file's fit through two points of the drawn line. `app`: legend
counts add up to the marks; an edit moves map, plot and legend in one turn; unit changes recolor
nothing (L6). `qt`: keys, names, the refused break. `gui`: pixels of a disc, a dry ring and the
1:1 line, in both themes. The CLI's `hwm-stats` and the application must give equal numbers for
one file.

---

## 5. Sessions: `.movs`

### 5.1 What the user sees

- **Commands** (`ShellActions.qml:30`): New, Open…, Open recent (the last ten, per user), Save,
  Save as…, with the keys of D63. A session can also be opened by dropping it, from the file
  manager and as a command-line argument.
- **The title** has the session's name and a mark while it has unsaved changes.
- **What counts as a change:** layers and all that is set on them, the compared stations, the
  query, pairings, the types shown, new data fetched for what is shown. The camera, the
  selection, the chart's window and what is open are saved too, but moving the map does not make
  a session "changed".
- **Before unsaved changes are lost** (New, Open, Quit), the application asks: Save, Don't save,
  Cancel (Q6). It asks only when there is a layer or a compared station to lose, and one question
  covers an export under way too (D129). At the end of the login session nothing is asked (D129).
- **Opening** shows the stations and curves of the time of saving at once, without a network. A
  line in Details says "Saved 20 Dec 2026, 14:05", with Refresh.
- **Saving** a large session shows the toast with Cancel after a second, like an export, and the
  done toast gives the file's size.

### 5.2 What is in it

| In the session | Not in it: the user's (GD §4.10) |
|---|---|
| project layers in order: data, name, role, color, shown, statement, adjustment, HWM classes and plot settings | theme, translucency, basemap |
| the pairing tolerance and the pairs made by hand | favorites, recent stations, recent sessions |
| station types shown (D122), by token (D116) | the USGS key and the Mapbox token, ever |
| the query: range, products, datums; the compared stations with their choices, slots and measure | cache and update settings |
| the fetched series behind Details, the compared stations and the shown pairs (Q1), with when they were fetched | the harmonics file |
| the selection, the camera, the chart's window | |
| the display units and zone, for information (Q2) | |

While a session file is open, the types shown and the camera are the session's: they are not
written to `state/networkTypes` and `state/camera`, which is what a start without a file shows
(D122).

### 5.3 The format

```json
{"format": "metoceanviewer-session", "version": "1.0",
 "application": "5.0.0", "saved": "2026-12-20T14:05:11Z",
 "display": {"units": "metric", "zone": "America/Chicago"},
 "layers": [
  {"name": "Run A", "source": "fort.61.nc", "kind": "adcirc_netcdf", "role": "model",
   "color": {"slot": 0}, "shown": true,
   "statement": {"datum": "NAVD88"}, "adjustment": {"vertical_m": 0.12, "onto": "MLLW", "time_ms": 0},
   "columns": [{"quantity": "water_level", "unit": "m", "single": true}],
   "stations": [{"id": "0", "name": "Grand Isle", "longitude": -89.957, "latitude": 29.263}]}],
 "answers": [{"network": "noaa_coops", "station": "8761724", "fetched": "2026-12-20T14:03:40Z",
              "from": "…", "to": "…", "columns": [ … ]}],
 "view": {"camera": { … }, "types": { … }, "query": { … }, "selected": { … },
          "compare": { … }, "pairing": {"tolerance_m": 100, "manual": [ … ]}},
 "axes": [{"start": "2005-08-24T00:00:00.000Z", "step_ms": 360000, "count": 1440}],
 "series": [{"of": {"layer": 0, "station": 0, "column": 0}, "axis": 0,
             "value": [0.123, 0.125, null, … ]}]}
```

- **Names** (quantities, units, datums, networks, types) are the tokens of `docs/series-json.md`
  and `docs/station-netcdf.md`. A network is a member's value, never a member's name, so a new
  network changes no schema (D105, D115).
- **Values.** Missing is `null`; a series with Dry samples has a `status` array, as in
  series JSON. A column whose values are all exact as 32-bit floats is written in their shorter
  digits, marked `single`, and reads back bit for bit.
- **Order matters** for `axes`, `marks` and `series`: they come last, and each element is read,
  checked and turned into samples before the next. The JSON reader can already hand over one
  top-level array this way (`detail/json.hpp:44`); P2 lets it do so for several. A
  parsed number takes about 48 bytes and a `Sample` 16 (`sample.hpp:97`), so a layer kept whole as
  JSON would cost four times its data.
- **A series belongs** to a layer's station (as above) or to an answer
  (`{"answer": 0, "column": 0}`).
- **Marks:** an element of `marks` names its layer and holds one mark,
  `[longitude, latitude, ground, observed, modeled]`, with `null` for a dry one. The layer has
  the unit.
- **Versions** follow the rule of our other formats (`docs/station-netcdf.md` §13). A minor
  version adds; an older reader ignores what it does not know, opens the file and warns: "Saved
  by a newer version; some of it is not shown". Saving over such a file is refused in favor of
  Save as, since it would drop what was ignored. A new major version is refused, with the version
  that is needed. Every major version stays readable.
- An unknown token loses only its own element: an unknown network's compared station is left
  out and named in the warning.
- The schema is published as `docs/schemas/session-v1.schema.json`, and the format as
  `docs/session-format.md`.

### 5.4 Types, and how a session is taken and put back

| Layer | New |
|---|---|
| `io` | `session.hpp`: `SessionFile`, plain values of `core` types and tokens; `read_session(path, ctx)`, `write_session(path, SessionFile, stop)`; `gzip()` in `gzip.cpp`, the one place that may use zlib |
| `view` | `session.hpp`: `SessionState`, the same in `view`'s types (`Viewport`, `MemberChoice`, `CameraPosition`, …); `to_file`, `from_file -> Restorable{SessionState, warnings}`. `same_work(a, b)` decides "changed", comparing data by identity |
| `app` | `Sessions`: the open file, `snapshot()`, `restore()`, save, open, recent files; `UnsavedChanges`, which `QuitGuard` (`quit_guard.hpp:31`) asks beside the export |
| `ui` | the commands, `UnsavedDialog.qml`, the open-file event |

- **Snapshot:** a turn of the GUI thread copies values and shares the tables; the pool converts
  and writes. The write is `write_file_atomic`: a failed save leaves the old file whole, which
  v4's did not (plan §1.2, B19). What was changed during the save stays "changed".
- **Restore** (L9): the pool reads, checks and builds each layer (`build_project_layer`, with new
  `LayerId`s), then one turn on the GUI thread, in this order: clear the selection and Compare,
  replace the layers, then the types shown, pairings, compared stations, query, selection,
  camera. Each owner gets one `restore(...)` and emits once. State before signals, as in
  `CompareSet` (CH §6.3).
- **Saved answers.** `SeriesSource` (`displayed.hpp:115`) gains a third alternative,
  `SavedAnswer`: the inputs with their roles that `inputs_of` makes of a network's answer today
  (`src/app/displayed.cpp:66`), so no network's own types enter the format. A `StationFetch`
  that is handed one ends at once, as for a cached answer. Refresh or another query fetches as
  usual.
- **A catalog that has changed:** a saved station that its catalog no longer lists shows its saved
  series, with its saved name and position, and Refresh says that it is not listed.

### 5.5 Errors, limits, hostile files

| Limit | Value | On passing it |
|---|---|---|
| file, compressed | 512 MiB | not read |
| text, unpacked | 1 GiB (`read_limits.hpp:35`) | `gunzip` stops there (`GzipErrc::too_large`) |
| samples in all; marks in all | 2²⁶ (1 GiB in memory); 1,000,000 | not read |
| layers; compared; manual pairs | 1,000; 6; 100,000 | not read |
| nesting | 16, `wire::max_json_depth` | not read |

- The writer keeps the same limits, the text's size included, and refuses with "too large to save as
  a session": what we save, we can open.
- Every index (`layer`, `station`, `column`, `axis`) is checked, every axis must rise strictly,
  lengths must match, and a series may not come twice. `count` is checked against the samples
  left before anything is allocated.
- Text goes through `StationText` and is shown as plain text (GD §3.3). No path and no URL in a
  file is ever followed (L8).
- An error names what is wrong and where in the unpacked text; the message says "is not a
  session", "is damaged" or "needs version 6", with the rest in its details.
- A `.movs` on a full disk or in a read-only folder: `write_file_atomic`'s errors, as for exports.
- To be measured in P2: time and memory to save and open 200 stations over 30 days (1.4 million
  samples; I expect a few MB) and the largest file allowed. If opening takes over a second for
  the first, the values become binary blocks in version 1.0, before anyone has files.

### 5.6 Opening from the system

- The packages register `.mvs` as v5's session type today (`packaging/macos/Info.plist.in:78`,
  `packaging/windows/installer.iss:24`, `packaging/linux/io.github.zcobell.metoceanviewer.xml:9`),
  from before D57. They must register **`.movs`** as ours, and offer `.mvs` as a file that we can
  open, without taking it from an installed v4.
- Linux and Windows pass the file as an argument; `run_application` reads arguments only for the
  self-test (`src/ui/application.cpp:207`). macOS sends a `QFileOpenEvent`, which may come before
  the window is there, so it is kept until it is.
- A second start with a file opens a second window with its own session. Both write one settings
  file, as two starts do now.

### 5.7 Tests

`io`: each field written and read back, bit for bit; a session of every layer kind; a 1.1 file
with unknown members at each level; 2.0; each limit; each index out of range; a truncated and a
padded gzip; a bomb; save cancelled at every poll; `fuzz_session`, over the unpacked text and over
the bytes. `view`: `from_file(to_file(s)) == s` over generated states. `app`: snapshot, clear,
restore, snapshot gives an equal state; restore while fetches run (`live_jobs() == 0` for the
old); a failure at each stage leaves the open session as it was; no request is sent by opening;
the changed mark for each kind of change; quit with a changed session and an export. `qt`: the
dialogs. A committed `1.0` file of each layer kind stays readable for good.

---

## 6. Import of v4 sessions: `.mvs`

A v4 session is a netCDF file of a table: a row per series, with a *path* to its data (LF §10).
It has no HWM data and no gauges.

**What the user sees.** File → Import legacy session, or a drop. Each row becomes a file in the
Add data dialog with its options filled in; files that need nothing more are added silently
(D55). A file that is not where the session says is a row "Not found", with "Look in another
folder…", which then tries that folder for all the missing ones by name. A toast at the end:
"4 of 5 series imported".

**Mapping:**

| v4 | v5 |
|---|---|
| path, relative to the session | the file; an absolute path stays absolute (B20); `\` is read as `/` |
| kind, as a number or as a name (B22) | ignored: detection decides, and a difference is a warning |
| cold start, station file, EPSG, D-Flow variable, layer | the file's options; the cold start is taken as UTC, with a note (v4 read local time: LF N5) |
| name, color, checked | layer name, own color (L11), shown |
| unit multiplier | below |
| y shift, x shift (hours) | the layer's vertical and time shift |
| plot title, axis labels, line style, y range, dates | not imported; the note says so. The dates become the range asked for when "use all data" was off |

**The multiplier.** v4 computed `value × multiplier + shift` (`usertimeseries.cpp:225`), mostly to
turn metres into feet. When the factor is one from v4's own menu and fits the unit of the file,
v5 drops it, as the display units do that job, and divides the shift by it. Any other factor is
kept as the layer's scale, shown in its row ("× 1.05"), and can be reset.

**Types.** `io::read_legacy_session(path, ctx) -> expected<Read<LegacySession>, Error>`, on the
netCDF queue, with a status per row; only the dimension `ntimeseries` and `timeseries_filename` are
required. `view::import_row(LegacyRow, Inspected) -> AddOptions` and the adjustment. `app::AddData`
takes the prepared rows. Nothing writes `.mvs`.

**Limits.** 10,000 rows; strings 64 KiB. A v4 session makes the application read the files it
names, unlike a `.movs`; they are read as data only, and a row's address is shown before "Look in
another folder" is used. Network paths (`\\server\…`, `//server/…`) are never opened by
themselves, unless the session itself was opened from that server: such a row waits for the user,
since on Windows merely opening one can send the login's hash to that server.

**Tests.** Both committed sessions with the values of LF §10.4; B19 to B22; a session with each
variable absent; every menu factor both ways; missing files found in another folder; an empty
table; a hostile schema with the structure fuzzer (`fuzz_station_netcdf_structure`'s approach).

---

## 7. Export

- **Model series.** In a comparison, "Shown series" includes the model lines, adjusted as shown,
  each under its own station and layer name. That is a table per station, which CSV can write and
  the compare plan makes already (CH §6.4). For one model station everything works as for any
  project station.
- **The statistics** of §3 as CSV: a row per layer, or per pair for §3.4, with the matched count,
  the datum, the shift and the time covered, so that a number can be traced.
- **Marks** as CSV: v4's six columns under a header that names the unit, so the file reads back
  as an HWM file. The class is left out: a seventh column would be refused by our own reader.
- **The scatter plot** as PNG and PDF, through `ChartPainter` and `ImagePage` with a page of its
  own (CH §6.4).

Tests: a read-back of each; the statistics' columns against `core::skill`.

---

## 8. Drawings needed

Outside the repository (D79), at 1280 × 800 and 960 × 600, light and dark:

1. **Add data with the options pane**, one ADCIRC and one D-Flow file, a field marked wrong.
2. **Details with a comparison**: two model layers, chart, section §3.1, and "All measures". The
   card is already full at 800 px (CH Q30), so this is the one that most needs a picture.
3. **Marks on the map**, the legend in the Data tab, a mark's card.
4. **The scatter plot** in the panel and expanded, with the band and a hovered mark.
5. **A layer's row and menu** with a shift, a state of its own and a long name.
6. **"Compare all stations"** (if Q7 is yes).

The session dialogs are plain questions and need none.

---

## 9. Work packages

Sizes: S, M, L as in CH §9, in effort, not dates. Reviewers follow CLAUDE.md's roster; the first
one leads.

| P | What | Size | Needs | Reviewers |
|---|---|---|---|---|
| P1 | `core`: `skill.hpp`, matching, the shared moments, `nearest_on_ground`, golden values | M | Q3, Q4 | ben-deane, sean-parent, jason-turner, conor-hoekstra |
| P2 | `io`: the session format, `gzip()`, reader, writer, schema, fuzzing, the measurement of §5.5 | L | Q1, Q2 | neckbeard-nate, ben-deane, sean-parent |
| P3 | `io`: `read_legacy_session`; both v4 files | S | — | neckbeard-nate, ben-deane |
| P4 | `view` and `app`: layer content, role, statement, adjustment, own colors; the layer's menu | M | — | ben-deane, architecture-clarity-reviewer, uncle-bob-martin |
| P5 | Add data: inspect stage, options for ADCIRC and D-Flow, the pane | L | P4, drawing 1, Q5 | architecture-clarity-reviewer, bryce-lelbach, neckbeard-nate |
| P6 | HWM layer: options, payload, map style, legend, `MarkRef` and the mark's card, classes | M | P4, P5's pane, drawing 3 | architecture-clarity-reviewer, ben-deane, uncle-bob-martin |
| P7 | HWM scatter plot and statistics, its measurement | M | P6, drawing 4, Q8 | architecture-clarity-reviewer, conor-hoekstra, neckbeard-nate |
| P8 | Pairing and `ModelComparison` without QML: candidates, `PairFetch`, the gauge's datum, model lines in the chart | L | P1, P4 | bryce-lelbach, ben-deane, architecture-clarity-reviewer |
| P9 | The comparison in Details, all measures, changing a pair, statistics of the window | M | P8, drawing 2 | architecture-clarity-reviewer, uncle-bob-martin |
| P10 | Compare: Model and Model − observed, peaks against the highlighted member | S | P8, C27, C29 | architecture-clarity-reviewer, ben-deane |
| P11 | `app::Sessions`: snapshot, restore, saved answers, the changed mark | L | P2, P4, P6, P8 | bryce-lelbach, neckbeard-nate, ben-deane, architecture-clarity-reviewer |
| P12 | Session commands, recent files, the question, arguments, `QFileOpenEvent`, the packages' file types | M | P11, Q6 | architecture-clarity-reviewer, uncle-bob-martin, neckbeard-nate |
| P13 | `.mvs` import in the application | S | P3, P5 | neckbeard-nate, architecture-clarity-reviewer |
| P14 | Exports of §7 | M | P7, P9 | conor-hoekstra, neckbeard-nate, architecture-clarity-reviewer |
| P15 | Compare all stations | M | P9, P14, drawing 6, Q7 | bryce-lelbach, architecture-clarity-reviewer |
| P16 | Phase end: pictures, screen readers on each OS, the other pages' sync, the whole gate | M | all | architecture-clarity-reviewer on the whole phase, then documentation-reviewer and prose-editor |

**Side by side.** P1, P2, P3 and P4 can start together, before any drawing; P2 and P3 meet only
in `file_type.*`, where each adds its kind.
After P4, three lanes: P5 → P13; P6 → P7, where only the unit's option waits for P5's pane; and
P8 → P9 → P10. P11 joins them, then P12. P14 and P15
come last.

- P2 fixes the format before P6 and P8 exist, so it is reviewed against the tables of §5.2 and
  stays "1.0 draft" until P11 has saved every kind of layer.
- Shared files, where the lanes will meet: `project_layer.hpp`, `project_layer_list_model.*`,
  `app_state.*`, `DetailsFrame.qml`, `Tokens.qml`. P4 changes the first two once, for all.
- **Longest chain:** P1 or P4 → P8 → P11 → P12 → P16.
- **To cut first:** P15, then P10.

**Risks**

| Risk | Mitigation |
|---|---|
| Real D-Flow or ADCIRC files differ from our made-up ones | Q9: files from the owner before P5 ends |
| Details has no room for the comparison | drawing 2 before P9; "All measures" moves the rest out of the card |
| Restore meets every view-model at once | one `restore` per owner with its own test, then the round trip of §5.7 |
| Users compare a run with a gauge on another datum | no statistics without a stated datum; the datum stands under the table and in the export |
| JSON is too large or slow | measured in P2, with the change named in §5.5 |
| Opening a stranger's file | L8, §5.5's checks, fuzzing |

---

## 10. Questions for the owner

| # | Question | Recommendation | Depends on it |
|---|---|---|---|
| Q1 | **Do sessions hold the fetched observations too?** D57 says that a session embeds the data it shows, and D86 that observations are not cached on disk. | Yes, for what is shown: Details, the compared stations and the pairs. The session then shows the same curves and statistics years later, offline, though a network has since revised its data; Refresh gets the new ones. It is the user's own file, not a cache. No would mean that opening always needs the network. | P2, P11 |
| Q2 | **Does a `.movs` carry the display units and zone** (left open by D120)? | Record them, but do not apply them: units and zone stay one user setting. When they differ, a toast offers "Use this session's: feet, America/Chicago". | P2, P12 |
| Q3 | **Are §3.2's measures and definitions right (D53)?** In particular: R² as the squared correlation; the scatter index as RMSE over the mean observation, hidden for water levels, where that mean can be near zero; peak error and timing from each series' own peak. | As §3.2 has them. In the card: bias, RMSE, R² and the peak; the others under "All measures". | P1, P9, P14 |
| Q4 | **May the model be interpolated to the observations' times?** Runs often write every 30 or 60 minutes, gauges every 6 or 15. | Yes, linearly, over steps of at most one hour, never across a dry or missing value; the number of matched times always shows. With equal times only, many comparisons would use a tenth of the observations, and some none. | P1 |
| Q5 | **Must the user state a model's datum?** Our ADCIRC and D-Flow readers find none in the file. | Ask when adding an elevation file, with "Not stated" allowed and the last answer filled in for the rest of the run. Without a datum the model is drawn in its own pane, without statistics, with "State it…". The gauge is then asked for in the model's datum. This means that elevation files always open the dialog (D55's "missing input"). | P5, P8, P9 |
| Q6 | **Should the application ask before unsaved changes are lost?** It does not exist today: project layers vanish at quit without a word. | Yes, at New, Open and Quit: Save, Don't save, Cancel; only when there is a layer or a compared station, and never for a moved map alone. | P11, P12 |
| Q7 | **"Compare all stations" of a run in v5.0?** v4 had none. It is the table a validation report needs, and the only feature that fetches many gauges at one click. | Yes, last, and first to cut. The number of gauges is shown before it starts, and it runs behind all other requests. | P15, drawing 6 |
| Q8 | **Which HWM regression shows first?** v4 always drew the line through zero, whatever its box said (LF N1). | Through zero, as v4's users know it, with the switch beside it; the choice is kept with the layer. R² then differs from v4's by D25. | P7 |
| Q9 | **Can you give us real files?** We have none of: a D-Flow FM history file (2D, and 3D if possible); an ADCIRC netCDF station file from a run with a real NCDATE; a v4 session with ADCIRC or D-Flow rows; an HWM file from a study. | Small ones, or ones that may be cut down and committed as fixtures; if they may not be public, we test with them and commit none. Without them v5.0 reads these formats by their documentation only. | P3, P5, P7 |
| Q10 | **Who draws §8's five or six drawings, and do you approve them before the QML is built,** as in Phase 5 (D125)? | Yes, the same way. Drawings 1 and 2 first. P1 to P4 and P8 need none. | P5, P6, P7, P9 |

---

## 11. Sync items for other documents

To change when this page is approved; nothing is changed yet.

| Page | What |
|---|---|
| `docs/packaging.md` and `packaging/` | `.movs` as the session type, `.mvs` as a file that can be opened (§5.6); the page and the plist say "JSON in v5" of `.mvs` |
| `docs/gui-design.md` §4.9, §4.10, §1.2 | the options pane; the keys `defaults/pairingToleranceMeters`, `defaults/hwmBreaksMeters` and `…Feet`, `state/recentSessions`; what a session holds |
| `docs/chart-design.md` §1.3, §6.3 | `SeriesRole::model`, the `Measure` variant |
| `docs/core-design.md` §3, §5, §9.3 | `skill.hpp`, the shared moments; `session.hpp`; the importer |
| `docs/legacy-formats.md` §10 | the importer's defaults, once built |
| `docs/cli.md` | nothing: the CLI does not read sessions |
| new: `docs/session-format.md`, `docs/schemas/session-v1.schema.json` | the format |
