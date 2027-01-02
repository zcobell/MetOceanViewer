# MetOceanViewer v5 — Phase 6 design: model data, high-water marks and sessions

Status: **approved by the owner, with its drawings (2026-12-25)**. Revision 2, after three
reviews. What is built says so where it stands (§2.5). The owner's answers are D130 to D143 (§10).
References to code are to commit `926aa37e` (`ui-loose-ends`, for `phase5`).

**Reading order.** §0 (overview, decisions) → §1 (scope) → the parts, §2 to §8 → §9 (work
packages) → §10 (decisions). Whoever builds sessions reads §5 before §6.

Other pages: `docs/rearchitecture-plan.md` (plan), `docs/gui-design.md` (GD),
`docs/chart-design.md` (CH), `docs/core-design.md` (CD), `docs/providers-design.md` (PD),
`docs/legacy-formats.md` (LF), `docs/v5-extras.md` (EX).

| Tag | Meaning | Defined in |
|---|---|---|
| `D#` | owner decision | plan §6 |
| `L#` | this page's own decision | §0.3 |
| `CH Q#` | a question of the chart page | CH §11 |
| `P#` | work package | §9 |

---

## 0. Summary

### 0.1 What the user gets

1. **Model output through Add data.** Station files of ADCIRC (ASCII and netCDF) and Cocoa,
   with an options pane for what a file does not say.
2. **Model against observation.** A model station is paired with the gauge beside it. Details
   draws both, and lists bias, RMSE, R² and the other measures of D53.
3. **High-water marks.** Marks colored by their error on the map, a scatter plot with its
   regression, and the statistics.
4. **Sessions.** `.movs` files that hold the data they show, with Open, Save, Open recent, and a
   question before unsaved work is lost.

### 0.2 What is there already

| Need | State | Where |
|---|---|---|
| Readers for ADCIRC and HWM CSV | built and tested, the text readers fuzzed | `src/io/include/mov/io/adcirc_ascii.hpp:98`, `adcirc_netcdf.hpp:87`, `hwm_file.hpp` |
| File detection for both | built; Add data lists them as "later" | `file_type.hpp:130`, `src/view/include/mov/view/add_data.hpp:72` |
| HWM classes, regression, statistics | built, with exact golden values | `src/core/include/mov/core/hwm.hpp:146`, `hwm_stats.hpp:269` |
| Time shift, scale and offset; speed from components | built, no caller in the app | `series_ops.hpp:396`, `:441`; `vector_series.hpp` |
| Great-circle distance; the point index | built; `nearest_on_ground` is not | `great_circle.hpp:25`; GD §5.3 |
| One station's fetch as an object of its own | built | `src/app/include/mov/app/station_fetch.hpp:272` |
| Atomic writes; JSON reading with limits; gunzip to a string | built; no gzip *writer*, no inflating in pieces | CD §4.4; `src/io/include/mov/io/detail/json.hpp:41`; `gzip.hpp` |
| Session commands and their keys | listed, disabled | `src/ui/qml/ShellActions.qml:30-78` |

### 0.3 Decisions made here

| # | Decision | Why |
|---|---|---|
| L1 | A station layer has a **role**, *Model* or *Observations*. Model output's layers are Model; station netCDF and IMEDS start as Observations and can be switched. | A station netCDF may hold either, and pairing must know. |
| L2 | What the user states or changes about a layer is kept **beside** the file's data, per column, never written into it. | It can be undone, and a session stores both. |
| L3 | Observations from the user's own files are paired before a network's gauge, unless they have nothing for the run's time. | D134, which amends D51, and D169. |
| L4 | A run is never shifted by itself (D52). Instead **the gauge is asked for in the run's datum**, where the network offers it. | D133: no number of ours enters the comparison. |
| L5 | A high-water mark is not a station: it has its own reference type, so it cannot enter Compare or favorites. | `ProjectStationRef` leads to a time series everywhere (`station_ref.hpp:31`). |
| L6 | An HWM layer's classes stay as they were when it was added; a change of display units converts the legend and never recolors a mark. | Colors that change with a unit would be read as changed errors. |
| L7 | `.movs` is gzip over text lines, each a JSON document; the same lines unpacked are read too. | One line at a time bounds memory, and a user can still unpack and read the file. |
| L8 | A `.movs` names its source files without their folders. Opening one reads no other file and sends no request. | Portable (D57), private, and safe with a file from a stranger. |
| L9 | Opening builds everything that can fail off the GUI thread, then swaps it in within one turn. A file that fails leaves the open session as it was. | Half a session is worse than none. |
| L10 | Dropping a `.movs` opens it. A `.mvs` is refused with a sentence that says what to do (§7). | v5 does not support v4's sessions. |
| L11 | A layer's color is a palette slot or a color of the user's own. | D56's override. |
| L12 | No autosave and no recovery after a crash in v5.0. | Their own design; the atomic save already protects the file. |
| L13 | A peak that a gap may hide is **withheld**, with the reason. | A gauge that fails in the storm would otherwise report its highest later tide as the peak. |

---

## 1. Scope

**In Phase 6:** §2 to §8, taken from the plan (§5 item 6, §2.6, D51 to D57, D71, D73, D74, D78),
GD §1.2 and CH §1.2, and a screen-reader pass on each OS. The passes on macOS and Windows need the
owner's machines and are lines in the owner's test list.

**Two items of the plan's parity list are closed without new code of their own:**
- *Generic netCDF:* the station reader reads CF station files from elsewhere
  (`io::FileType::foreign_cf_netcdf`), and export writes station netCDF (CH §6.4).
- *Vertical datum conversion.* v4 added VDatum offsets from its station list; D32 dropped them, as
  CO-OPS serves the datums itself. What is left is to ask the gauge in the run's datum (L4) and to
  shift a layer by hand onto a named datum (§2.1). `core::shift` and a `DatumTable` that carries its
  station (Phase 2's open item 12) stay without a caller.

**Not in Phase 6:**

| What | Why |
|---|---|
| D-Flow FM and Delft3D files | D142: until there is a real file. The D-Flow reader stays as it is; Add data says "D-Flow FM files cannot be read yet". What then has to be added: the choice of variables and of a layer, and a rule for dry stations, which report their bed level (`dflow.hpp:37`) and would enter every statistic |
| Automatic datum conversion of model output | D52 |
| Vector rotation by meridian convergence | D28: a run on a projected grid gives speeds, not directions (§2.4) |
| Spectra, exceedance, fits over many storms (EX #15) | after Phase 6 |
| A link that reproduces a view (EX #16) | rejected in EX |
| Autosave, several sessions in one process | L12 |

---

## 2. Add data: model files, options, layers

### 2.1 What the user sees

Adding works as now (GD §4.9): drop or choose files, and each gets a row with its status. A row
that needs input says "Needs options", the dialog opens (D55), and selecting the row shows its
options in the pane beside the list. **Add** reads the file; **Add all** does so for each row
whose options are complete. "Use these for the other ADCIRC files" copies the coordinate system,
the datum and the cold start, since a run writes several files. It never copies the station file
between elevation, velocity and wind or pressure files: ADCIRC has a list for each, and equal counts
in another order would put stations in the wrong places without an error.

| Kind | Asked for | Starts as |
|---|---|---|
| ADCIRC ASCII | what it holds; the station file; cold start (UTC); coordinate system; units of the run; datum | a kind that fits the header's column count and the file's name; the station file is never guessed |
| ADCIRC netCDF | cold start (UTC), only when the file has no usable date; coordinate system; datum | the file's date, shown and not edited (§2.7) |
| High-water marks | the unit (the file has none); classes, under "More" | feet or meters by the display units |

Cocoa's station files are read as ADCIRC's. What differs between the two is being checked against both
programs' sources (branch `model-formats`); P8 follows what that finds.

- **Coordinate system** is an EPSG number, 4326 at first, with its name beside it once known.
- **Datum** applies to elevations only: "Not stated", or a datum that means the same at every
  station (`core::comparable_across_stations`), so never a gauge's own zero (STND) nor
  chart datum (CD). The menu has the datums of the United States, the tidal ones, then the national
  ones of other countries. It is asked for
  because our readers find none in these files, and nothing can be compared without it (D132).
- **Remembered** until the application closes: the coordinate system and datum used last. A cold
  start is never carried to another run by itself.

**A layer's row** in the Data panel has its name, a second line ("Model · NAVD88", "Model · raised
0.12 m", "Observations · datum not stated"), the eye, and a menu button. The menu holds, from the top:
- Rename…; Color (the eight palette slots, then a color of one's own); Line style (solid, long
  dashes, dotted; decision 156; disabled for a layer of predictions alone, which keep their short
  dashes); Use as (Model, Observations);
  "Units and datum…" for what the file leaves out (a v4 file, and an IMEDS file whose header
  does not name it, calls its series only `value`); "Shift…", with the present shift beside it;
- "Compare all stations…" (§3.6, for a Model layer); Zoom to;
- Remove.

Zoom to and Remove leave the row, which gives a long name their room; it is elided in the middle.

**Shift** is by hand (D52), a column at a time, with a time shift for the whole layer. A height is
either *raised* ("+0.12 m", on the same datum) or *put on another datum* ("+0.12 m, now MLLW").
Any other quantity gets a plain offset in its own unit; a direction stays within the circle. A
shifted layer says so in its row, in the chart's legend and in what is exported.

### 2.2 Layers and their settings

`ProjectLayer` (`project_layer.hpp:41`) becomes a sum, so that a mark layer has no role and no time
shift, and the user's settings leave the immutable data:

```cpp
class  StationLayer;   // StationContent, shared, and StationSettings that fit it: only by make
class  HwmLayer;      // HwmData, shared, and its marks sorted into core::ErrorClasses (§4.5)
struct ProjectLayer { view::LayerId id; QString name; bool shown;
                      std::variant<StationLayer, HwmLayer> content; };

struct Raise { core::Length by; };                                 // the datum stays
struct Rebase { core::VerticalDatum from; core::Length by; core::VerticalDatum onto; };
struct PlainOffset { double by; std::optional<core::Unit> unit; }; // the series' own unit
struct ColumnSettings { ColumnStatement stated;                    // quantity, unit, datum
                        std::optional<std::variant<Raise, Rebase, PlainOffset>> shift; };
```

- `StationSettings` (`view`) has the role, the color (`variant<PaletteSlot, OwnColor>`), the
  `LineStyle` and the `SeriesSettings` (`core`): the time shift and a `ColumnSettings` per column.
  `SeriesSettings::make(schema, …)` checks them once
  and names the column at fault: a statement must not contradict what the file says, a height shift
  needs a length, `Rebase` leaves the datum that the heights are on, and one that is the same at
  every station.
- `core::adjusted(TimeSeries, SeriesSettings, column)` applies the statement, the shift and the
  time, in that order, on the pool; only a time out of range is left to fail. The
  table is shared, never copied. `Rebase` needs `core::rebase(series, by, onto)`, since only `core`
  may change a datum that is set (`meta.hpp:89`).
- **The settings are part of a display's identity.** Details and Compare reuse series whose
  `Derivation`s are equal (`series_plan`, `displayed.hpp`), and a project station's is only
  `{layer, station}` (`displayed.hpp:107`). `ProjectSeries` therefore gains the `StationSettings`;
  otherwise a shift would change nothing on the screen.
- `ProjectLayerListModel::settingsChanged(LayerId)` tells of a change. Its listeners: Details and
  `CompareData`, which display the station again as they do for new units; `ModelComparison`
  (§3.5); `Sessions` (§6.5). Export takes what is displayed at the press and needs no signal.
- **Runs with the same station list.** Their rings would cover each other, so they nest: of the shown
  layers with a station at one position, the first has its ring as now, and each later one is a step
  wider (a ring's width and 1 px of gap). With more than three, the three topmost are drawn, which are
  the last in the layers' order. The step is a property of the feature, worked out when a layer comes,
  goes, or is shown or hidden. `view::project_radius` takes the step, so that a click hits what is
  drawn, and the rings of hover and selection go around the widest.

### 2.3 Adding, inside

The types below are the plan; §2.7 has those that were built (one form for both formats of ADCIRC).

`AddData` gains a stage between detection and read, *inspect*: `inspect_adcirc_netcdf` on
the netCDF queue, the ASCII header on the pool. What it finds makes the form.

```cpp
using AddForm = std::variant<AdcircAsciiForm, AdcircNcForm, HwmForm>; // each with what was found
std::expected<LayerPlan, std::vector<MissingOption>> complete(const AddForm&);
struct LayerPlan { ReadRequest read; std::optional<core::VerticalDatum> datum; LayerRole role; };
```

- `complete` names every missing field at once, so that the pane can mark each. The form holds what
  the inspection found, so options of one kind never meet a file of another.
- **Inspection needs the coordinate system** and transforms every position. A projected mesh read
  as 4326 fails with `bad_coordinates`: that and `unsupported_crs` lead to "Needs options" with the
  field marked, and a changed coordinate system inspects again.
- `AddStatus` gains `needs_options`: not pending, needs the dialog, never silent. Such a row holds no
  place on the queue, and `commit_in_order` (`src/app/include/mov/app/add_data.hpp:305`) passes over it.
- `AddRoute::later` keeps only D-Flow (D142); the other rows become `inspect_netcdf`,
  `inspect_text` and `read_marks`.

### 2.4 Components, errors, limits

- **Wind and currents.** ADCIRC writes components, gauges give speed and direction. A layer with a
  registered pair gets a speed, and wind also the direction it blows *from*. On a projected grid the
  components are along the grid's axes, which leaves the speed right and the direction unknown: speed
  only. A current gets a speed only: a velocity file of an older ADCIRC on a rotated pole would give a
  wrong direction, and nothing in the file shows it (`docs/model-formats.md` §2.4).
- **Speed and direction are computed for the station shown** (`core::derived_columns`,
  `core::derive`; `inputs_of` in `src/app/displayed.cpp`), on the pool, with its display. The layer's
  table holds what the file does. So the read limit below is of the whole table, Cancel has nothing
  more to stop, and a session stores no derived column. A menu lists them without computing one. A
  data export leaves them out and says so (`view::SeriesOrigin`, `docs/station-netcdf.md` §6); an
  image draws them.
- **A computed speed is shown for its components**, for wind and current alike, since people read
  both by it. `view::display_series` puts it in the place of the first of the two, with the wind's
  direction after it; the two come last and are hidden at first, and their chips switch them on. So
  the cards, the chart's title, its upper plot, the summary and a comparison are the speed's. In a
  file that has other series before the components, those stay first. A layer's own order
  (`AdjustedTable`) is the file's: menus, dialogs, pairing and sessions do not see this rule, and a
  data export writes the file's columns in the file's order. A speed that is shown brings its
  components into the file, though they are hidden; not into an IMEDS file, which holds one series
  of a station. Components that give no speed, or that have the file's own speed beside them, stay
  as they are.
- **Winds at two heights** have one standard name, and which u is of which v is not known: a table
  with a second column of a component's standard name gets neither speed nor direction.
- A reader's error about an option (`cold_start_required`, `station_count_mismatch`) comes back to
  the pane with the field marked. Other errors are shown as now.
- A read is limited to 2²⁷ values and 1 GiB, of memory or of text (`read_limits.hpp:31`). In ASCII
  that is less than 500 stations for a year at six minutes (about 1.3 GB). The row then gives the
  number of stations and times. Reading some of the stations is not offered yet.

### 2.5 As built (P4)

- **What a display's identity has.** `ProjectSeries` carries the `SeriesSettings` (time shift and
  columns), not the whole `StationSettings`: a new color, line style or role derives no
  series again. A new line style is drawn at once, in the window as it is
  (`ProjectLayerListModel::lineStyleChanged`).
  `SeriesSettings::make` does the checking; role, color and line style have nothing to
  check.
- **The legend** says the shift after the series' name ("raised 0.12 m, 1 h later",
  `ShownSeries::note`). A hidden series stays hidden when its shift changes. The dialog and the
  toast of an export, and a netCDF file itself, say the shift and what the user stated.
- **One position** is one to 1e-5° (`view::PositionKey`), of the coordinates as floats, so that
  those kept as floats in one file and as doubles in another still nest.
- **A station that is not drawn,** under three others, is still found: a click on the rings lists it
  with them, search finds it, Details names it under "Also here", and hiding a later layer draws it
  again. Its layer's row says "120 of 120 stations lie under later layers".
- **An offset is of what it was given for.** A `Rebase` keeps the datum it left and a `PlainOffset`
  its unit, so that a statement made afterwards cannot turn 5 kt into 5 m/s, or a difference from MSL
  into one from NAVD88: it is refused until the shift is removed. A shift by nothing is no shift,
  but for a `Rebase` by a typed 0.
- **A computed speed or direction** (§2.4) comes from the file's own components in the unit that is
  stated for them, and moves in time with the layer. A shift of a component does not reach it: it is
  no height, and to add to one component alone says nothing of the wind.
- The settings of the scatter plot come with P13.
- **What nesting costs**, on the GUI thread, once per change of the layers: 5.1 ms for the rings and
  24 ms for the points of three layers of 20,000 stations each, all at the same places
  (`tests/view/bench_view.cpp`, hidden; release preset, dev container, Xeon E5-2696 v4).
- **The statement of a quantity** is possible only for a series the file calls `value`, a unit and a
  datum only where the file has none. A statement that the layer's shift stands on cannot be taken
  back before the shift.
- **"Compare all stations…"** came with P19 (§3.6), and a layer of marks' drawing, menu and
  classes with P12 (§4.5).
- **The Shift dialog** asks for heights in the display units and for anything else in the series' own.
  A field that was not edited keeps the exact amount, of which it shows three decimals. A shift in
  time has a unit to choose (decision 155, `docs/gui-design.md` §4.9).

### 2.6 Tests

`view`: `complete` for each missing field of each kind; `StationSettings::make` for each fault;
`adjusted` against the `core` operations and their order; the ring steps of one to four layers, and
with one hidden. `core`: `rebase`; speed and direction
against hand-made winds from eight directions. `app`: each kind through all stages; a D-Flow file is
refused with its sentence; a wrong coordinate system and its mending; cancel while waiting; a waiting
row among others; a changed shift reaches Details, Compare and the comparison. `qt`: the pane's keys,
names, marked fields. `gui`: the pixels of two and three nested rings, each in its layer's color, and
a click on the outermost.

### 2.7 As built (P8)

- **One form for ADCIRC**, not one for each format: `AddForm` is `variant<HwmForm, RunForm>`
  (`mov/view/add_form.hpp`, `mov/view/run_form.hpp`). Most of what is asked is the same, and
  `RunForm::file` (`variant<AsciiRun, NetcdfRun>`) has what is not. `view::plan_of(form)` is the plan
  (`AsDetected`, `HwmPlan` or `RunPlan`), or what is missing; `view::state_of(form)` says
  whether it is complete, open, or has an answer that is wrong. The list says "Check the options" of
  the last, in the color of a danger.
- **Nothing is asked when nothing needs asking, and nothing goes unseen that somebody should see.**
  Each answer carries who gave it (`view::AnsweredBy`): it was preset, it is remembered from another
  run, the file says it, or the user gave it here or for the whole run.
  - A file is read at once, and silently, only when the file says all that is asked of it
    (`view::asks`). For a coordinate system that means that EPSG 4326 fits and nothing in the file
    speaks against it. So the winds of a run with a usable start go at once.
  - **Add all** takes the files whose pane the user has seen, and those whose every answer the file or
    the user gave (`view::may_go_unseen`). Another one stays, says "Check the options", and the first
    such file is selected: an EPSG number that is only remembered from another run fits any grid of
    that size, and would put the stations elsewhere without a word. Marks stay too, since the unit that
    they start with is the user's display unit.
  - A **doubt** about where the stations are keeps a file in the same way: the two coordinates may be
    exchanged, the file speaks of another kind of coordinates, or stations lie outside the area that the
    coordinate system is for (`io::AreaOfUse`, from PROJ's database). That area does not tell one
    UTM zone from another: the numbers of each fall in the strip of whichever zone they are read in. It
    does find a wrong State Plane zone.
- **What a netCDF file says of its start is shown, not edited**, against §2.1's table: the user could
  only contradict the file. An older ADCIRC's file that has no usable date is asked for one.
- **The units of the run**, metric or English, are asked of ASCII files, which do not say them. They
  are one answer for heights, currents and pressure (`docs/model-formats.md` §2.4); the wind is in m/s
  either way. ADCIRC allows English units only on a grid, so metric is preset in degrees, and on a
  grid nothing is. The answer goes to the reader (`AdcircAsciiRequest::units`), so the unit is then the
  file's own: "Units and datum…" does not offer it any more, and a wrong answer is mended by adding
  the file again.
- **Longitude and latitude exchanged.** Where both coordinates could be longitudes, the pane has the
  choice "Exchange longitude and latitude"; where the file leaves it open, a warning too, which opens
  the pane. The reader's own judgment stands until the user makes that choice (`AxisOrder::automatic`
  goes to it unchanged, so its warning is in the row). A station list has the longitude first by its
  format. It is taken as exchanged when only that can be, and is in doubt only when it would put every
  station south of 60° S: the list of any place on the east coast of America, or in Europe, could be
  read both ways, and to doubt them all would help nobody.
- **Where an answer puts the stations** is looked at while the user answers (`app::PlaceLooks`,
  `app::find_places`): on the pool for a station file, on the queue, ahead of the reads, for a netCDF
  file, 300 ms after the last key. The answer names the coordinate system and the first station's
  position, or says what is wrong. Meanwhile the pane says "Looking at the stations…", and after 30 s
  that the file is not responding. No answer is called wrong while it is typed.
  `mov/app/place_looks.hpp` has the one rule for when a look begins, ends and counts.
- **The answers of a run** (`view::RunAnswers`: coordinate system, units, datum, start) go to the other
  ADCIRC files of the list while "Use the grid, … for … too" is on, as it is at first: with each edit,
  and when it is turned on. The line names only what another file asks and does not say itself, and
  its second line what the user has answered. A file that comes later takes them too. The kind
  and the station file stay each file's own. `view::RunSharing` holds them. Closing the dialog forgets
  the start; the rest of what files were added with is proposed until the application closes.
- **A reader's error about an answer** comes back to its field if the pane asks for it
  (`view::question_at_fault`), and stays there until that answer is another one. Any other error ends
  the file. When the count of stations is not what the inspection found, the file changed: it is
  inspected again, with its answers. An error about the file's size adds its number of stations and
  times.
- **ADCIRC's inspection reads little**: the first lines of the ASCII files (`read_adcirc_ascii_outline`,
  `read_adcirc_station_outline`), and of a netCDF file its dimensions, times and stations
  (`outline_adcirc_netcdf`). The time of the last ASCII record is the header's plan, not read. What no
  answer can mend is refused there, before anything is asked: too many samples, another calendar, a
  unit of time without a date.
- **Closing the dialog** drops the files that still need options, and a toast says how many
  ("2 files were not added"). Those under way go on.
- **`app::SelectedFile`** is the file in the pane; `HwmOptions` and `RunOptions` are the objects
  of the two forms, each `active` while the pane shows one of its files.
- **The places of another kind of form**, in the order the compiler and the tests lead to them:
  1. `view/add_form.hpp`: an alternative of `AddForm` with its `state_of`, `plan_of` and
     `may_go_unseen`; one of `LayerPlan` with its `reads_netcdf` and `settings_of`.
  2. `view/add_data.hpp`: the `AddRoute` of its files in `file_kind_table`.
  3. `app/add_data.cpp`: the route in the switch of `on_detected`, the read in `read_file`, and, for
     what is not a layer of stations, `on_read` and `BuiltLayer`.
  4. `app/selected_file.cpp`: its `facts`. An options class like `HwmOptions`, a member of `AddData`
     and a property.
  5. `ui`: its registration in `src/ui/qml_types/`, its fields (`HwmFields.qml`), and those in
     `AddDataPane.qml`.

---

## 3. Model against observation

### 3.1 What the user sees

**Choosing a gauge** that a shown Model layer has a station beside: Details draws the observed
series and one line per run, in the layer's color. **Choosing a model station** shows the same
comparison from the other side; the paired gauge is fetched over the run's time.

"Model comparison" stands **above the chart, in the place of the three tiles** (D143): the runs' names
in it are the key to the lines' colors, so the two are seen together.

```
Model comparison  43 m away · on NAVD88 ⌄                  All measures
                   n       Bias      RMSE      R²            Peak
(━ Fine mesh)    1,017   +0.03 m    0.07 m    0.99     not observed
(━ Coarse mesh)    657   −0.16 m    0.23 m    0.97     not observed
─────────────────────────────────────────────────────────────────────
● Highest observed 2.13 m Sep 16, 05:36   ● Predicted 0.40 m Sep 12, 15:12
ⓘ Observations stop Sep 16, 05:36, before the runs' highest values:
  2.31 m at 08:30 and 1.82 m at 09:00.
```

- **A run's name** is a chip like those of the chart's own series, and hides or shows its line.
- **Peak** is the difference, with the timing under it: "−0.21 m", "1 h 30 min late" (§3.3).
- **What becomes of the tiles.** Two of their numbers are the line under the table. The largest
  residual is only on the Residual line's readout. Without a run to compare, Details has its tiles as
  today. While the comparison waits for data, its place is kept, so that the chart does not jump.
- **In a short window** the section is the table alone: the line of highest values and the note go
  into the tooltip and the accessible description of an ⓘ beside "not observed", and into All
  measures. The chart is lower. At 960 × 600 the table and the whole chart are visible without
  scrolling. "Short" is where the whole form would push the chart's time axis out of the card.
- **n** is each run's own count of matched times. "Same times for all" counts only the times that
  every listed run has, so that a ten-day run and a storm run can be compared.
- **All measures** is a dialog with the full table, a line of explanation for each measure, the time
  compared, "Same times for all", the note, and Export CSV (§8).
- **"43 m away · on NAVD88"** is a button ("up to 43 m away" when the runs' stations differ). It lists
  the stations within reach that offer the quantity, with their distance, and "None". A station picked
  by the user may lie beyond the tolerance. The choice is kept for that model station and saved with
  the session.
- **The tolerance** (100 m, D71): the default for new sessions in Settings, this session's in the
  same list.
- **Window.** The expanded chart has "Statistics for: whole range | visible window", for this table
  and the tiles; the window's are worked out once a pan or zoom has settled.
- **Compare** gains the measures "Model" and "Model − observed", per layer. Its list also shows
  each member's peak against the highlighted one: "0.21 m higher, 38 min later" (CH Q16).

When there is nothing to compare, the run's row says why, with the way out:

| Case | Text and action |
|---|---|
| no station within the tolerance | "No gauge within 100 m. The nearest is 1.2 km away." Pair with it |
| the pair chosen by hand is gone | "Its gauge's file was removed." The pair's button, "Choose a gauge" |
| the run's datum is not stated | "Run A's datum is not stated." State it… |
| the gauge does not offer that datum | "This gauge has no NAVD88." Shift Run A… |
| the gauge is shown on another datum | "The gauge is on MLLW, Run A on NAVD88." Show the gauge on NAVD88 |
| the gauge knows only its own zero | "This gauge gives heights above its own zero, not above a common datum." (D135) |
| the gauge is shown for another quantity | "This is the wind speed." Show the water level |
| the run is at another time | "Run A covers 8 to 18 Sep 2004." Show that time |
| under 2 matched times | "Fewer than two common times", or "Run A has no value for 3 h there; 1 h is the most we fill in" |

### 3.2 Measures (D130)

`o` is observed, `m` model, `e = m − o`, over the `n` matched times; a bar is a mean. Both series are
in the display unit *before* they are matched: a gage height in feet meets a run in meters, and a
bias in °C is not converted as a temperature is.

| Measure | Definition | Not shown when |
|---|---|---|
| Bias (mean error) | `ē` | — |
| RMSE | `√(mean of e²)` | — |
| R² | the squared correlation of `o` and `m` | n is 2 (always 1), or either is constant |
| Willmott index of agreement | `1 − Σe² / Σ(abs(m − ō) + abs(o − ō))²` | its denominator is 0 |
| Nash–Sutcliffe | `1 − Σe² / Σ(o − ō)²` | `o` is constant |
| Scatter index | `RMSE / ō` | the quantity is not a wave height, a period or a speed; `ō ≤ 0` |

- R² here is not the HWM page's: that one is uncentred for a line through zero (D25). The table
  says so.
- Directions have none of these: 359° and 1° are 2° apart, not 358°.

**Matching times (D131).** The model is interpolated linearly (`std::lerp`) to the observations'
times, between consecutive values at most an hour and a minute apart, never across a Missing or Dry
one. The minute is for runs whose step does not divide the hour: 0.7 s gives 3,600.1 s. At a common
time that is the value itself. At a one-hour step the error is at most about 3 % of the amplitude
for an M2 tide and 12.5 % for M4 (`1 − cos(ωΔt/2)`); at half an hour, a quarter of that.
`core::residual` stays as it is, on equal times: its two series come from one network.

### 3.3 Peaks

A gauge often stops in the storm that the run is about. Its highest *remaining* value may be a
tide two days later, and "+1.9 m, 2 days late" would be false. So:

1. **The time compared** is the range asked for, cut to the run's. It is *not* cut to the
   observations': where they stop matters.
2. **A gap** of a series is more than §3.2's hour and a minute without a value, also at the start or
   the end of the time compared, or any Dry sample. So a few missing samples hide nothing, and an
   hourly gauge has no gaps.
3. **The observed peak** is the highest observed value; `t` is every time from its first sample to
   its last neighboring one of that value, since a gauge that rounds holds its highest reading for a
   while. **The model's peak** is the highest model value within 6 hours of `t`, so that a month of
   spring tides does not give "14 days late". For air pressure both are the lowest. An equal value
   after a lower one is another peak; the first is taken.
4. **The peak is withheld** when
   - the observed peak is the last value before a gap or the first after one: the water may have
     risen further unseen;
   - it is the first or the last value of the time compared, and the gauge did not stop there: the
     range, or the run, ends in the storm;
   - the model's highest value of the whole time compared lies in a gap of the observations, or
     touches one;
   - `t` lies in a gap of the model, or the model's peak touches one;
   - the model's highest value within the 6 hours is at their edge, so it is no peak.

   Any time at which a series has its highest value counts, also a separate later one. The row then
   says "not observed", "not modeled" or "no peak within 6 h", and for a peak at the end of the time
   compared "highest at the end" (or "start"); for a gap, the note says when the series stops and how
   far that is from the other's peak.
5. Else the row shows the difference and the timing. A peak is the interval of its equal values, and
   the timing goes from the middle of the one to the middle of the other. It is no finer than the
   coarser of the two series' steps there, nor than the longer of the two intervals: "within 30
   min", "1 h early". So a gauge that reads 0.1 m steps and has the right tide is "within 2 h", not
   "1 h late". When the run's highest value lies outside
   the 6 hours, the row adds "the run's highest value is on 28 Sep".
6. The values are the samples as they are, not interpolated: an hourly run can miss up to 3 % of a
   tide's height, which All measures says.

A gap does not withhold bias and RMSE, which hold for the `n` times they are of. The note about
where observations stop is there whenever rule 4 fires.

### 3.4 Pairing, and what is asked of the gauge

**Which station.** For a model station and its quantity, in this order; the first that exists wins:
1. the user's own choice: "None", or a station that has the quantity;
2. a station of an Observations layer that has the quantity (L3, D134);
3. a gauge *known* to have it at the run's time: a CO-OPS station by its catalog entry, a USGS site
   by the series in its entry, which are dated;
4. a gauge that *may* have it: an NDBC station, whose entry says only what platform it is.

Within a step the nearest wins, inside the tolerance; but in steps 3 and 4 a gauge that has the
heights on the run's datum goes before a nearer one that has not (D157), since without a common datum
there are no statistics (D135). At Brazos Santiago Pass a USGS site with gage heights alone is 7 m
from a CO-OPS gauge that has NAVD88: a run on NAVD88 is compared with CO-OPS. A run whose datum is
not stated, or is STND, takes the nearest. When a gauge turns out to have none at that
time, the next candidate is taken. The user's choice is of a station for every quantity: one that
does not have a quantity leaves it to the rule.

**Against the predicted tide (D160).** A run of tides alone has no weather in it, so against a
measurement the weather counts as its error. The user may compare such a run's water level with
NOAA's predicted tide; the measured level stays the default. The partner is then a CO-OPS station
that predicts the tide, by the same rule: the nearest, but one with the run's datum first. It need
not measure anything. The run's time rules none out, as a prediction exists for any time. Neither a
file nor another network has the tide, and a station that the user chose and that does not predict it
leaves it to the rule. For every other quantity the run is compared as before. Of the 1,398 CO-OPS
stations in our catalog 1,260 predict at every interval, and 1,026 of those measure no water level;
these are partners for the tide only. The four that give only high and low waters are not.

**The run's time matters.** Of the 13,127 USGS sites with a water level, 5,834 have none on the day
of Ike (12 September 2008). So the time of the run's station decides which site is known to have the
quantity, and which of its parameters and sublocations is asked for, by the rule that the fetch
resolves a series with (`core::usgs::sub_range`: the series' days and one more at each end). A site
that has the quantity at other times only is no partner by the rule; it is named with its days, and
the user may pick it. The catalog gives a last day to series that still report, too: one that is at
most 30 days (`core::usgs_current_within`, D92) older than the catalog counts as none. Of the
19,976 instantaneous series that this takes in, 19,724 had reported within a day of our catalog; the
30 days are for a sensor that is silent for some weeks.
To ask a gauge that did not come back costs one request, and to pass over one that did would go
unnoticed. CO-OPS gives no dates at all: see below.

The order of the steps matters: 239 of the 1,398 CO-OPS stations in our
catalog have an NDBC entry within 100 m, often the same gauge listed again, and by meters alone it
could win and then have no water level. From a gauge's side, the runs shown are those whose stations
have *it* as their pair: the inverse of the same rule, never a search of its own.

**What is asked.** `view::observed_choice(inputs, partner, quantity, range, picked)` works it out,
from both sides, by one table with a row per network: the CO-OPS product, the USGS parameter, the
NDBC column. A new network needs a row, which `docs/adding-a-network.md` lists (D105). Where a CO-OPS
gauge is asked for six-minute water levels, the hourly ones follow if there are none: the six-minute
ones begin in the mid-1990s, at a date of each station's own that NOAA states nowhere
(`docs/provider-apis.md` §2.1).

**The datum (L4).** Of the shown runs, in the layers' order, the first on a datum that the gauge has
at that time decides it, before the first request is made, so nothing is fetched twice. A run without
a datum, on a station's own zero (STND), or on one that the gauge lacks leaves it to the next. `CoopsChoice` and `UsgsChoice` keep who chose the datum:
`default`, `follows_run` or `user`. A user's choice is never changed for them. Runs on other datums
say so in their row. Of 295 CO-OPS stations with observed levels, 168 offer NAVD88. For USGS a datum
is a parameter: 144 sites give heights above a common datum (62620, 62619); 13,112 others give only
gage height above their own zero, which is drawn and not compared (D135).

### 3.5 Types and layers

```cpp
// core/skill.hpp, as built (docs/core-design.md §3.1)
std::expected<void, ComparisonErrc> comparable(const SeriesMeta& observed, const SeriesMeta& modeled);
std::expected<ObsVsModel, ComparisonErrc> ObsVsModel::make({.observed, .modeled}, const Unit& in);
std::optional<TimeRange> time_compared(const ObsVsModel&, const TimeRange& asked);  // for display
std::expected<Matched, MatchError> matched(const ObsVsModel&, const TimeRange& asked);  // n >= 2
struct Skill { Unit unit; double bias, rmse;
               std::optional<double> r_squared, willmott, nash_sutcliffe, scatter_index; };
std::expected<Skill, NonFiniteMoments> skill(const Matched&);
using PeakWithheld = std::variant<NotObserved, AtEdge, NotModeled, NoPeakNearby>;
using PeakResult = std::variant<PeakDifference, PeakWithheld>;              // §3.3
PeakResult peaks(const ObsVsModel&, const TimeRange& asked);
// view
using ComparisonRow = std::variant<Waiting, Compared{Skill, MatchCounts, PeakResult}, NotCompared>;
using Pairing = std::variant<Paired{StationRef, Length, PairedBy}, NoneNear, Undecided, PairGone,
                             UnpairedByUser>;
```

- `ComparisonErrc` and `MatchError` are their own types: `ResidualErrc` would refuse a temperature
  bias and two units that convert. They have the cases of §3.1's table that the series decide:
  quantity, direction, units, datums (STND at two stations is refused); step too long, too few.
  `NotCompared` adds the others. `comparable` needs the metadata alone, so it is asked before a
  series is copied. `make` takes the display unit: nothing is converted after it.
- `StepTooLong::step` is the shortest stretch without a model value at an observation, not
  the run's step: hence "no value for 3 h there", never "a value every 3 h". "Same times for all" is
  `core::common_times` and `at_times`.
- **The sums are the HWM ones.** P2 takes a plain `PairMoments` of `(x, y)` out of `core::Moments`
  (`hwm_stats.hpp:55`), which becomes `{seen, PairMoments}`; the HWM golden values must not change by
  a bit. It gives bias, RMSE, R² and Nash–Sutcliffe. Willmott's index is a second pass, as it needs
  `ō`. Sums that are not finite give no measure.
- The user's pairs are a map from model station to station or "None"; `Pairing` is worked out from
  it, the roles and the layers on every change. A pair is never with a Model layer.

**Who owns what in `app`.**
- `Displayed` stays the selected station's own: Compare takes it over from Details as a seed, and
  model lines in it would leak there. The title, the line of highest values and the footer are of the
  selected station.
- `ModelComparison` follows the selection, the layers and the pairs. It owns the pairing, the
  other side's series, the rows, and the lines: each a shown series with its own `StationRef`.
- `PairFetch`, inside it, owns the `StationFetch` for the gauge of a selected model station, with
  its own range and USGS sink.
- `Details` composes the chart from its `Displayed` and those lines, with policy `Restore`, when
  either changes: `ModelComparison::linesChanged` comes when a line lands late, the state stays
  `Ready`, and nothing else in Details changes.
- `ChartColor` (`chart_content.hpp`) gains a layer's color beside the series' and the slot's, and so
  do the swatches of a selected model station. `SeriesRole` gains `model`.
- At most six runs are drawn, the first in the layers' order; the table lists all. Showing a model
  station sends what choosing its gauge would. Moving the pointer fetches nothing.

**Compare.** `view::Measure` becomes a variant with `Model{LayerId}` and `ModelMinusObserved{LayerId}`.
Such a line needs a second source, the pair in that layer; a member without one sits out with the
reason. A member that is itself a station of that layer shows its own series. When the layer goes,
the measure is Observed again.

**As built (P9).** All of it is Qt-free, in `view`:
- `adjusted_table.hpp`: an `AdjustedTable` is a layer's table with its settings, and the one way to
  its series: by the quantity, unit, datum and shift that the user gave, the computed wind speed
  included. Details draws from it, and pairing and P10 read from it.
- `observed_choice.hpp`: §3.4's table, an `ObservedOf<P>` per network. Its `Offer` for a gauge, a
  quantity and a time is `Offered`, `NotThen` with the days it has, or `NotOffered`; `catalog_knows`
  is false for NDBC, where `Offered` is only a chance. `WantedDatum` holds the CO-OPS datum that the
  user picked last (D153), which goes first, and the runs'; a `RunDatum` is never STND or CD. USGS has
  what its catalog lists: four parameters, so only water levels and discharge, and no others are
  added. What is asked for is a `GaugeSeries`: a registered quantity that was measured, or
  `PredictedTide`, whose one row is CO-OPS's six-minute predictions.
- `pairing.hpp`: `PairingInputs` is all that a pair depends on, compared with `==`: each layer's id,
  role, shown and `PlacedStations`; the gauges; the tolerance; the user's pairs; what gauges had none
  of when asked; and the order of the networks. A layer's name and color are not in it.
  `app::pairing_layer` makes a layer's part. `pairing_of` goes from a run's station to its partner,
  `runs_beside` back. The second asks the first of each station near the gauge, so the two cannot
  disagree.
- Each network is `Pending`, `Unavailable` or has its `SharedGauges`. While a network is pending that
  could have a partner at least as good, the pair is `Undecided`, and nothing is asked for: a pair
  with the user's own file, or "None", does not wait, and a known gauge does not wait for NDBC.
- `Paired` says by which step, and in `nearest_with` the run's datum where a nearer gauge was passed
  over for it: "nearest with NAVD88". The rule asks `ObservedOf<P>::has_datum`, by which the gauge's
  datum is chosen too. `PairGone` says why the user's choice is no partner: its layer was
  removed or is a run's now, or the catalog could not be read or does not list it.
- `PairingInputs::against_tide` holds the runs that the user compares with the tide. `compared_with`
  makes a `ComparedWith` of a run and a quantity: the same quantity, or `PredictedTide`. So the tide
  is never beside another quantity. `Paired::against` and `RunBeside::against` carry it, and
  `observed_choice` takes it.
- Ties in distance: the layer added first, then the network that is listed first, then the first station. The
  order of the layers decides no pair, only the order of the runs beside a gauge and whose datum
  leads. `goes_before` in `pairing.cpp` is the one place that orders candidates.
- A station whose column holds no value has not the quantity, and one that is only `value` pairs with
  nothing until the user says what it is. A hidden layer of observations still pairs.
- **For P10.** `run_times` is the range to ask for from a run's side. When `ObservedChoice::first`
  comes back with no data, ask for `if_none`; when that has none either, or there is no such, add the
  range to `PairingInputs::without`, and the next candidate is the pair. Never after a request that
  failed. A range in `without` counts for the stations whose time lies within it.
- **For P10, the tide.** Pass `Paired::against` on to `observed_choice`. For the tide that is a
  `PredictedLevel` with no `if_none`; it is asked for on the same datum as the measured level, that
  of the first run beside the gauge that it serves. The key of `without` names the series, so a
  gauge without measurements keeps its tide.
- **The tide.** The choice puts the run's layer into `against_tide`; the session's format
  (§6.3) has no place for it yet. The row says "against the predicted tide" where `against` holds a
  `PredictedTide`; with `NoneNear`, ask `compared_with`. Beside one gauge some runs can be against the level and others
  against the tide: `ObservedVsPredicted`, which a gauge that has both is asked for, has both series.
  `core::comparable` takes the prediction as the observed side of a modeled water level, and never
  the other way round. The measures and the peak rule are the same.
- `NoneNear` does not name a neighbor: `nearest_beyond` does, for the shown station
  alone. The table of all stations (§3.6) says "no gauge near". The neighbor can be a gauge near by
  that is `NotThen`: the row gives its days in place of its distance.
- Measured (release, one core of a 2.2 GHz Xeon E5-2696 v4; `[benchmark]` in
  `tests/view/bench_view.cpp`): the pairs of a run's 3,000 stations with the 19,617 gauges that we
  ship take 6 ms, and 5 ms where the run is far from all of them. With a file of observations that
  has a station at every one of the run's, the best case, they take 3 ms. One station takes 1.5 µs,
  and so do the runs beside one gauge. `nearest_beyond` takes 7 µs with a gauge 4 km away and 12 µs
  in the middle of the South Atlantic. An index of the 16,902 USGS sites takes 2.5 ms to build.

**As built (P10).** In `app`; the chart of a run's station and its gauge, and of a gauge and its runs:
- `RunPairs` makes the `PairingInputs` of the layers and the networks' gauges, and says `changed` only
  when they differ. It holds what the user or a gauge's answer adds: `compare_with`, `pair_with`,
  `set_tolerance` and `note_without`.
- `StationLayers::set_unavailable` is called where a network's catalog could not be read, so a pair
  does not wait for it.
- `PairFetch` has the one fetch of the gauge. It asks the session's answers at once, and the network
  from the next turn on: `first`, then `if_none`. `HasNone` is only after "no data" to each, where a
  series without a value counts as none, and so does a USGS site that lacks the series asked for. While
  newer data are asked for, the series shown stay. Those of a run's time before it was moved stand in
  (`StandsIn`) until the new ones come.
- `ModelComparison` works out what stands beside the station that Details shows: the gauge and the other
  runs at it, or the runs beside a gauge. `beside()` has all of them; `lines()` draws six runs at most,
  and has none while a line is still in the units or the time before. `gauge()` says in one closed value
  why there is no gauge's line, or that there is one (`GaugeStatus`).
- `Details` composes the chart (`composed`): its own series, then those lines, with the window, what is
  hidden, and the drawing-in of each kept. New units come to all lines in one turn. A line without a
  value in the chart's span is left out. A name, a color or a line style is drawn again and nothing is
  fetched.
- A run's line has its layer's color, name and style, whichever station is selected (`ChartColor` has a
  `view::LayerColor` for it), and its tiles that color. The gauge's lines keep the series colors.
- The title, the tiles, the count in the footer and what Compare takes over are the selected
  station's. For a run's station the footer names the gauge and the age of its data ("From Fine mesh ·
  Pensacola (NOAA CO-OPS) updated 3 min ago"), and Refresh and Cancel are the gauge's. Refresh asks
  also a gauge that had no data. `reason_without_gauge` words `GaugeStatus`.
- A station of the user's own files is a partner by the rule only with a value of the quantity at the
  run's time (D169). Its times are looked at first, then its values, which are in memory. One that has
  data of other times alone is `NotThen` in `within_reach`, after all that can be partners.
- A gauge that is selected beside runs starts on their datum (`Query`, `DatumBy::follows_run`) unless
  the user picked one. Where the pair waits for a station list, the datum follows when that has come. A
  run that comes later does not change the datum of the gauge that is shown.
- A run's compared series has its layer's color, and its layer's name while another line is beside it.
  Alone on its chart it is named by its quantity ("Wind speed").
- A run of wind or current components is compared, and named in its layer's color, by its speed, also
  where no network observes one (a current). Its components stay hidden and the gauge gives its speed
  alone. In a data export each station's speed brings that station's own components.
- The quantity compared is the run's first (`compared_quantities`), a water level where it has one; for
  a gauge it is the one shown.
- **Open.** Refresh asks for hourly values again where those had come for want of six-minute ones, though the
  gauge may have the others by now: decide whether it should start over.
- `RunPairs::choices` and `replace_choices` are the user's choices as one value, which a session keeps
  and puts back (`against_tide`, `manual`, the tolerance). Which gauges had no data (`without`) is not kept: opening a session clears it.

**As built (P11).** "Model comparison" and what it opens:
- `view::compare` (`comparison.hpp`) makes the measures and the peak of one run at one gauge, or says why
  not (`NotCompared`). `compare_shown` takes the two stations' shown series, so the numbers are in the
  units and on the datum of the lines. `core::common_times` and `at_times` give "Same times": the peaks
  stay each run's own, as a peak needs no common times. The switch is of one comparison: with another
  gauge it is off again. While it is on, the table in Details says so.
- `ComparisonCard`, in `app`, follows `Details` and `ModelComparison` and has all that the block, the
  dialog and the expanded chart say. The statistics are made on the pool (`statistics_on_pool`), once for
  each `StatisticsSubject`. While newer ones are on their way the old numbers stay if they are of the
  same stations; else the rows are there and wait. The words are `comparison_words` and
  `comparison_reason`, whose `WayOut` is what a button does.
- A run without numbers has its reason and button in its row. Where no run can have any, the block has
  the reason alone, and the station keeps its tiles.
- `PairPicker` is the list under the button: the gauges in reach, the nearest beyond where there is none,
  the user's own choice, and "None". Beside a gauge with several runs it first asks for which run. The
  choice of what the rule would take is no choice of the user's: the pair follows the rule again.
- A session has the settings' tolerance until the user has another one in the list (1 to 10,000 m).
  `PairChoices::tolerance` is that own one, and nullopt while the session follows the settings: a saved
  session without one goes on following them.
- A gauge opens on what the runs beside it have, where they do not have its default: a run of winds has
  it open on its wind speed. A choice of the user's for that station goes first.
- "Statistics for" stands under the legend of the expanded chart, and has the numbers there too, since
  the chart covers the table. The window is taken 300 ms after its last move. `ComparisonCard` keeps this
  time for a station without runs too: `tiles` are the ones to show, and `timeText` says what the numbers
  on the screen are of, which can be those of the window before. It is not kept for the next start.
- The short form of the block has its ⓘ in the heading, not beside a value: one for all runs. Where the
  table and the chart still do not fit, the first plot is as high as what is left, 64 px or more
  (`chartLowHeight`). Where not even that fits, it keeps its height and the card scrolls.
- **For P18.** `view::compare` and `observed_series` need no `Details`.
- **For P19.** The same, and `statistics_of` is a plain function that a job can call. The tolerance and
  the user's pairs are in `RunPairs::inputs`.

**As built (P18).** Compare against the runs, and the peaks against each other:
- `view::Measure` is `SeriesMeasure` (observed, predicted, residual) or, per run, `ModelMeasure` or
  `ModelMinusObserved`. `view::measures` has the list, the same for the menu, the feed and
  `measureIndex`. Every layer that is a run is in it, hidden or not: a layer's eye is about the map.
- `view::run_beside` is the pair of one gauge in one run, hidden or not; `shown_runs_beside` has those
  of the runs that are shown. `run_lines` makes the two lines of it from the
  shown series, and the difference is `core::misfit`: the model less each observation, at the times of
  the gauge, without a value where the run has none near. A run's own station gives its own series
  under Model.
- `MemberRuns`, in `app`, has those lines for each member, made on the pool, and `CompareChartFeed`
  draws them. The chart keeps the measure before until a run's lines are there. With another
  shift, newer data or other units the lines stay until the new ones come, and another measure is not
  drawn from them meanwhile. `standing_of` of the feed,
  not of `CompareData`, is what a row shows.
- A Model line is the run's: its style, and in an export the run's station and source. A difference
  belongs to the gauge. All differences of a length share a pane, as they have one quantity.
- With a run in the project the bar has a menu in place of the three buttons, grouped by run. When the
  run goes, the measure is Observed again.
- Who has nothing to draw sits out: "no station of Fine mesh here", or "the observations can't be
  subtracted" with the reason under it, in the words of "Model comparison". Against the predicted tide
  a row says so.
- **A peak** has one definition, in `core`, for the rows of Compare, for `view::peak_against` and for
  the model comparison: the highest value, or an air pressure's lowest (`core::peak_is_lowest`), so
  Compare's row for a pressure says "lowest Sep 16, ...". Where the value is held, a delay is counted
  from the middle of the plateau.
- `view::peak_against` compares two drawn lines: heights only where unit and datum allow it, times
  always. The times are rounded to the coarser step of the two, so a gauge's six minutes and a run's
  hour give "within 1 h". Where one has no values at the other's peak, as when a gauge stops in the
  storm, the row says that in place of numbers, as Details says "not observed"; so it does where both
  miss the other's, and where a gap touches a peak (`core::peaks_apart`). A difference has no peak to
  compare, and two members on one station of a run have one line: a row says nothing of either.
- A gauge that joins the set starts as a selected one does (`Query::first_choice_of`): on the datum of
  the first shown run beside it, or, under a measure of a run, of that run, hidden or not. One that
  joined before the run was there keeps its own.
- **For P17.** `view::ReadyMember::gives` is the member's own series, its lines of a run, or why it
  has none, and `series_of` takes them; a file names the run's station for a Model line.
- **For the sessions.** `io::SessionMeasure` has the same three forms with a layer's index in place of
  its id. The layers go in first: `CompareChartFeed::set_measure` takes a measure of a run that is not
  there as Observed. So does a file whose layer is no run, with the warning
  `session_measure_replaced`.

### 3.6 All stations of a run (D136)

A layer's menu has "Compare all stations…": a table with a row per pair and its measures, sortable,
where a click selects the station, and CSV export. It first asks for the **time to compare**, from
the run's start or later, since a run's first days are its spin-up. It shows how many requests that
means, not how many gauges: a year at six minutes is 12 requests a gauge at CO-OPS. It runs as one
job with progress and Cancel, at the lowest priority (`fetch::Priority::background`). A gauge that
fails is a row with the reason.

**The parts,** all in `app`:

| Type | What it is |
|---|---|
| `all_stations_plan` | A pure function, run on the pool: of a copy of `RunPairs::inputs`, a run, the time to compare and the datum picked, the pairs of the run's stations, what is asked of each gauge, and how many requests that is. `over_another_time` makes it for another time without pairing again |
| `AllStationsJob` | Asks and compares: a few `PairFetch` at background priority, then one pool task a gauge. It owns the plan and its inputs, and adds to both what gauges turn out to lack |
| `KeptAnswers` | What the gauges answered, up to 10 million samples |
| `compare_at_gauge` | The pool task (`gauge_work.hpp`): the series of a gauge and of the stations paired with it (`derive_series`), then `statistics_of`. What it gives is small: the measures and texts, in the units of both systems, not the matched values |
| `table_row`, `file_row` | All words about a station, for the table and for the CSV (`all_stations_rows.hpp`) |
| `AllStationsTable` | The list model: the rows, and the order they are shown in |
| `AllStations` | The dialog's view-model. `AppState` owns it, and it owns the job and the table |

- **One rule for a pair and for its numbers.** `pairing_of`, `run_times`, `observed_choice`,
  `derivation_of`, `derive_series` and `statistics_of` are those of Details, and so are the words and
  the buttons. The datum is chosen for the station's whole time, as Details chooses it, also when less
  is compared. So a row has the numbers of that station's own card for the same time. A test compares
  the two.
- **The prediction stays out.** CO-OPS sends it with the level in Details, where it has a line; no
  column here shows it. `measured_alone` asks for the same levels without it, in half of the requests.
- **Two stations of a run can have one gauge.** Each is a row, and the gauge is asked once, also when
  a station comes to it from another gauge while it is being asked.
- **The numbers stay** until the run that was compared last is removed, another run is compared or
  another session is opened: also when the dialog closes. Other units and another zone only word them
  anew.
- **The answers stay as far as there is room:** 10 million samples, some 240 MB. That is some 1,300 gauges
  over a month at six minutes, or 110 over a year. What goes beyond that is compared and not kept, and
  is downloaded again when another time is compared. An answer for a longer time serves a shorter one,
  and takes its place. What the run that is shown does not ask for is dropped.
- **The button says what it does.** "Compare"; "Compare again" for a time that not all rows are of;
  "Try 2 again" where only failures are left, which asks for those alone; "Download again" where
  nothing is left, which asks every gauge anew, those without data too: for a forecast, whose gauges
  have more data by then. Enter in a field never downloads what is here.
- **The downloads have a rough time beside them** from a minute on: "1,200 downloads, about 4 min".
  `fetch::rough_duration` has it from each host's `HostPolicy`. For the time of an answer itself,
  which decides at USGS, 0.4 s is assumed; it is not measured.
- **A gauge without data** of the station's whole time is passed over for the next one, as Details
  does. The job keeps this to itself: `RunPairs` hears of it when the station is selected. Where no
  other gauge is there the row names the nearest, as Details does.
- **A row without numbers says why,** one cause a sentence: the run has nothing in this time, or the
  gauge has not, or it has data of other times only, or what its network answered. The gauge's name
  stands beside it and is not repeated.
- **From the table to a station:** a click, or Space, selects it and the dialog stays. Enter, a double
  click or "Show station" closes the dialog, so that the station is seen.
- **What ends the job:** Cancel, closing the dialog, and any change that gives other pairs or other
  questions: the layer, its settings, the tolerance, the picked datum, another session. A catalog that
  is refreshed and gives the same pairs does not. While a plan is made no gauge is asked, and one plan
  is made at a time.
- **A network that asks for a pause** holds one lane. The others go on with the other networks.
- **No work on the GUI thread grows with the samples.** Rows are told to the view at most four times a
  second while the job runs.
- **5,000 stations,** each at a gauge of its own, in a build as it is shipped (RelWithDebInfo, dev
  container, Xeon E5-2696 v4): the plan takes 58 ms on the pool and a sort 1.2 ms. With the gauges in
  a file all are compared in 0.3 s. With them at CO-OPS, and a session with 100 answers open, the
  download decides: 200 ms between two requests are five gauges a second, 17 minutes for all. In both
  the GUI thread is busy for less than 12 ms at a time. Cancel takes it 23 ms and another zone 17 ms,
  as each words or counts all rows; another layer's new name takes less than 0.01 ms, with the
  dialog open or closed (`bench_all_stations.cpp`, tag `many_stations`).
- **A session stores nothing of this.**

**Tests:** the plan over generated runs (shared gauge, own file, no gauge, lists awaited, requests
counted); the job with `FakeTransport` (a gauge that fails, Cancel, nothing asked twice, a pause, a
plan on its way, a layer that goes, another session); what is kept, and its bound; each row against
`ComparisonCard` for the whole time and for a later start; the order of the table; the CSV; the
dialog's keys, names and way to the shift dialog; 5,000 stations.

### 3.7 Tests

- `core`: the measures against exact values from a Python script, as the HWM golden file has them
  (CD §3); n of 2 and 3; constant series; feet against meters; matching against a brute-force join
  over generated times, at the hour's limit.
- `core`, peaks: **the gauge that fails six hours before landfall and returns two days later; the one
  that never returns**; one whose record ends while it rises; the one that fails on the falling side;
  a run dry at the peak; two equal
  spring tides; an outage far from both peaks, which must not withhold; pressure.
- `core`: `nearest_on_ground` against `core::distance` over all points, at the poles and the
  antimeridian.
- `view`: the order of §3.4, over the shipped catalogs; both sides give the same pairs; a pair that
  is gone; the request table for each network.
- `app` with `FakeTransport`: selection from both sides; the datum follows the run with one request;
  the user's choice wins; two runs on two datums; a line that lands late; Compare's seed holds no
  model line; a removed layer.

---

## 4. High-water marks

### 4.1 What the user sees

**On the map** each mark is a disc in the color of its error class, the ramp `Tokens.hwmClasses`
from blue (model too low) to red (too high). A dry mark is an empty ring. The
layer's row opens to show the legend, all eight classes, with the count in each: "−1.0 to −0.5 m ·
14". The highest is "1.5 m or more", since an error on the limit is in it, and the lowest "below
−1.5 m". The discs lie above the network layers, like all project data (D108).

**The ramp's ends** were changed (P12): its lowest class had nearly the blue of CO-OPS, and its
highest nearly the orange of NDBC, whose discs stand beside the marks. The networks' colors stay.

| | Before | Distance to the network | Now | Least distance, usual sight | Least of all three |
|---|---|---|---|---|---|
| light, lowest | `#1f5fbf` | 4.2 from `#0d6dcf` | `#1c3f94` | 14.8 | 13.6 |
| light, highest | `#c8452c` | 2.7 from `#c24400` | `#96001e` | 14.3 | 10.4 |
| dark, lowest | `#4f8fe8` | 2.5 from `#338ced` | `#3c60d3` | 11.5 | 10.2 |
| dark, highest | `#e2654a` | 3.3 from `#e76624` | `#d02246` | 13.9 | 10.4 |

The distance is Euclidean in OKLab, times 100. "All three" are the usual sight and the two common
forms of red-green color blindness, complete (Machado et al. 2009). The three colors this design
first proposed for the light highest, dark lowest and dark highest class had 7.4, 9.5 and 6.8 there.
`tests/ui/test_tokens.cpp` requires 10 between an end class and each network's color for all three,
and 3:1 on the map and on the card.

**Choosing a mark** shows its card: observed, modeled, error, ground, the water's depth over the
ground, the class, the position, and "Mark 37 of gustav.csv" (the file has no names). Nothing asks for or
shows a datum: both heights are on the same one, and that is the user's part (D167).

**The scatter plot** is reached from the layer's menu and from a mark's card. It is a card of
its own in the panel, the plot with its statistics beside it, and Expand shows it large (D58's frame),
with the classes and their counts:
- modeled over observed, one scale for both axes, so that the 1:1 line is a diagonal;
- the regression line with its equation; "Through zero" switches the intercept (D137);
- a band of 1, 2 or 3 standard deviations around the mean error, `y = x + ē ± kσ`, shown at first
  with 2 (D138);
- discs in their class color;
- hover or arrow keys walk the marks; the mark is ringed on the map as well, and Enter selects it;
- statistics: marks, wet, dry, slope, intercept, R², mean error, standard deviation. Through zero,
  R² is labeled "R², about zero" (D174). Dry marks are counted and never enter a sum (D16).

**Classes.** "Classes…" edits the seven breaks, in the unit of the layer's file. A list that does
not rise is refused at the field that breaks it. "Use for new layers" writes the user's default, one
per unit (`defaults/hwmBreaksMeters`, `defaults/hwmBreaksFeet`); Reset returns to `ErrorClasses`'
own (D54).

### 4.2 Types and layers

What P12 and P13 built of this, and how it differs, is §4.5 and §4.6.

| Layer | New |
|---|---|
| `view` | `HwmContent`: the marks, the file's unit and its name. `hwm_payload(id, marks, classes)`: a feature per mark, its class a property. `HwmRef{LayerId, uint32}` and `Selected = variant<StationRef, HwmRef>`. `HwmPlotSettings{Intercept, optional<BandWidth>}`, `BandWidth` an enum of one, two, three. `HwmPlot`: `expected<HwmStats, HwmStatsError>`, the common range if there is a wet mark, ticks, the lines clipped to it, the band if σ exists, the discs by class |
| `app` | `HwmLayer`, `HwmClassesForm`, `HwmCard`, `HwmWalk` (built, §4.5); `HwmPlotSurface` (size in, drawing and readout out, as `ChartSurface`) |
| `ui` | `ScatterPlot.qml`; built: `HwmPanel.qml`, `HwmLegend.qml`, `ClassesDialog.qml`, the marks' layers in `StationMapStyle.qml` |

- The class on the map, in the plot and in the legend is `core::classify`'s and nothing else's:
  its ties go by a decimal grid (CD §3), which a comparison in the map's style would not repeat.
  So a change of breaks makes the payload anew, on the pool; the marks are untouched.
- `HwmPlot` uses `view::PlotRange` for both axes; `app::Chart` stays a time chart.
- **Drawing.** Not an item per mark: an item each is what the chart's markers cost
  (`decimate.hpp:29`). Marks of one class on one pixel are drawn once. What draws them is in §4.6.
- `Selection` holds a `Selected`. Compare, favorites and search keep taking `StationRef`, so the
  compiler shows every place that must decide what a mark means to it (L5).

### 4.3 Errors

The plot shows whatever the statistics say. Each `HwmStatsError` gets its sentence, by the fit in
use: "All 12 marks are dry"; with an intercept, "One wet mark: no regression" and "All observed heights
are equal: no regression"; through zero, one mark has a slope and no R², and only observed heights
that are all zero have no line. A header-only file is not detected as HWM (Phase 2's open item 5)
and is listed as not recognized.

### 4.4 Tests

`view`: payload classes against `classify`, also after an edit; the lines clipped at every side; the
golden file's fit through two points of the drawn line; no wet mark, one, all equal, for both fits.
`app`: legend counts add up; an edit moves map, plot and legend in one turn; new units recolor
nothing (L6). `qt`: keys, names, the refused break. `gui`: pixels of a disc, a dry ring and the 1:1
line, in both themes. The CLI's `hwm-stats` and the application give equal numbers for one file.

### 4.5 As built (P12)

- **The unit** of a layer of marks is `core::MarkUnit`, the unit of its file's heights as the user
  said it: the breaks are edited in it, and an export is written in it. It is not the unit shown,
  which is the application's. `io::SessionMarks::unit` is the same type and the same thing. Another
  unit means that the file is read again. `HwmContent` has the file's name too, for the card.
- **Types.** `view::HwmPayload` holds the classes, each mark's `HwmCategory`, the counts and the
  features. `app::HwmLayer` is a value: shared `HwmData` (the marks, their `PointIndex`), the classes
  the user gave it, and the payload shown. `HwmLayer::make` and `sort_marks(data, classes)` belong on
  the pool. New layers take `Preferences::hwm_classes.for_unit(unit)`.
- **New classes** are the layer's at once (`ProjectLayerListModel::set_classes`), so that whoever reads
  the project meanwhile, as a session's save does, has what the user chose. The pool then returns a
  payload, and `set_payload` takes it if the layer still wants its classes. When the sorting fails,
  the layer keeps the classes that it shows.
- **No model of its own for a layer.** The legend is a role of `ProjectLayerListModel` (`legend`), so
  that it changes in the turn in which the map's source does. `HwmCard` is the selected mark's,
  `HwmClassesForm` the dialog's, and `HwmWalk` goes from mark to mark (`view::next_mark`).
- **The limits as typed** are `view::ClassLimits`: seven, each the exact break it was, or the text that
  was typed over it with the number that it is, if any. A limit that nobody typed over is thus never
  read back from what its field shows. `HwmBreaks` has them for QML, one for the dialog and one for
  Add data's pane (`HwmOptions`), with the same fields (`LimitFields.qml`).
- **In Add data** the classes are under "More". They start as those of new layers for the unit, and
  choosing another unit enters that unit's. The file cannot be added while a limit is wrong, and "More"
  stays open then. What is typed stays with its file (`view::HwmForm`), right or wrong, while the
  user looks at another.
- **On the map** the marks have one source of their own, and two circle layers under the project
  stations' rings and over the networks' (`view::hwm_layer_rank`). Of marks at one place the first of
  the file is on top, and the first layer over the later ones, and a click selects that one. Over
  satellite imagery the rings of project stations are filled; the fill is a layer under the marks, so
  that a mark in a ring is seen as well as the ring. Color is not the only sign of an
  error's size: a disc is a fifth larger for each class that it is farther from the middle, 6 px at
  style zoom 12 for the two middle classes and 9.6 px for the outer two (`view::hwm_radius_stops`).
  The legend's swatches differ in the same way.
- **Contrast.** The six classes between the ends have 1.3:1 to 3.0:1 on the light basemap. So a disc's light outline
  has a thin dark edge round it (`MapPalette.hwmEdge`), which has 3:1. In the dark theme every class has
  3:1 itself.
- **A click** selects a mark. Marks are in the list of what lies on each other (`StationsHere`,
  `view::markers_here`), by the same rules as stations: the next click on the selected mark, or on its
  label's "+1", opens it, with a gauge under a mark, a mark in the ring of a project station, or the
  second mark at a point. A mark's row has its label, its file and its class's swatch. A mark has no
  series, so Shift does nothing on it; over a station, Shift opens the list, where the station can be
  compared. The ring goes round the mark's own disc, and its label is "Mark 74 ·
  +0.55 m".
- **The legend** shows while the layer is shown. A click on a row, or Enter, goes to the next mark of
  its class: without the pointer this is the way to a mark.
- **The card** has only Close. While stations are compared, the card stays Compare's; the selected
  mark's label on the map tells its error, and the card's button leads to the mark ("Back to Mark 74
  of ivan_marks.csv"). A mark whose ground is above the observed water has no depth: the card says
  "Ground is above the observed water".
- **Hidden, a layer keeps the selection:** the ring and the card of its mark stay, as those of a
  project station do.
- **The menu** has "Rename…", "Classes…", "Zoom to" and "Remove".
- **Cost.** Of 20,000 marks: 8.7 ms to sort them into classes and write their features, on the pool,
  as the layer comes and after each edit of its classes; 0.19 ms to join the map's source on the GUI
  thread; under 3 µs for a pick (`tests/view/bench_view.cpp`, hidden; release preset, dev container,
  Xeon E5-2696 v4). In the window (`tests/ui/bench_map_layers.cpp`, hidden; Release, Xvfb, Mesa's
  software renderer):

  | | GUI-thread call | first frame's sync, which blocks the GUI thread | seen after |
  |---|---|---|---|
  | layer added | 28 ms | 58 ms | 104 ms |
  | classes changed | 4.7 ms | 55 ms | 0.32 s |
  | hidden | 1.2 ms | 3.0 ms | 33 ms |
  | shown again | 6.2 ms | 10 ms | 21 ms |

  Two runs; of the classes the median of ten changes on a map that stands still. The slowest of twenty,
  ten of them on a moving map, blocked the GUI thread for 99 ms. The first frame after a change (at 87 ms) still has the old colors: the map's workers lay the
  tiles out again first, which took 0.3 s, and 0.5 s for the first change of a run.

  Panning at zoom 11 with the 20,000 marks shown takes 29 ms per frame (the median; six runs, 26 to
  32 ms), 22 ms without the layer of dark edges, and 11 ms without marks. 11 ms of the marks' 18 ms are
  the software renderer's drawing, and of the edges' 7 ms it is 5 ms. So the edges stay a layer of
  their own until a machine with a graphics card shows that they cost something there; a circle has
  only one stroke, which is the light outline.

### 4.6 As built (P13)

- **The settings** are `view::HwmPlotSettings`, a plain value of the layer (`HwmLayer::plot_settings`,
  `ProjectLayerListModel::set_plot_settings`): the intercept and the band, by default through zero and 2 σ. A
  session's layer of marks has the same two (`io::SessionMarks`), and P14 saves the one as the other.
- **On the pool** are the sums over the marks (`HwmData::totals`, made with the layer) and, as before,
  the classes. The fit, the axes and the lines come from the sums in 1.4 µs, so
  a click on "Through zero" or on the band shows in the same turn. The discs' centers are made on the
  GUI thread when the size or the classes change: that sorts the marks by class and pixel, and then
  a new mesh of their triangles is made and uploaded in the next frame.
- **Who has the panel.** `app::HwmPlotPanel` is the plot that is open, and its statistics, as words.
  The plot, Compare and a selection share one card. Opening the plot ends comparing, and the other way
  round. Choosing a station or a mark closes the plot, also when it is the selected one already
  (`Selection::chosen`), as a tap on its ring on the map is. The plot closes with its layer, and is not
  part of a session. The mark from whose card the plot was opened stays selected:
  the plot rings it, and the card's button leads back to it, as from Compare.
- **Two surfaces**, the card's and the expanded frame's (`app::HwmPlotSurface`): a side in, the discs
  and the mark under the pointer out. One is active at a time.
- **Which mark is pointed at** belongs to `app::Hover`, for the map and the plot. Each says what it
  points at, and both are kept: shown is what the last one to point at something points at, and once
  that one points at nothing, what the other does. `MapMarks` and the plot both draw the ring from it,
  so a mark under the pointer on the map is ringed in the plot as well. The keys act only on the mark
  that the plot itself points at.
- **The axes** end on whole steps, the same for both and in the unit shown, so that they have a number
  at each end (`view::HwmAxes`). They have the marks, the lines are clipped to them, and heights on
  both sides of zero have it among the steps. The ends are found among the computed multiples of the
  step, since neither 0.8 nor a step of 0.05 is a double. A mark that has the lowest height of all and the highest
  is never in a corner, save where zero is: such axes get a step more.
- **Drawing.** `mov::ui::MarkDiscs` is one item of one mesh, with a triangle fan for each disc's edge and
  one for its fill. The design had one filled `Shape` path per class; 10,000 marks took 809 ms so
  (debug build), at every new size, in Mesa's software renderer, and 43.6 s with the curve renderer. A path with a
  stroke instead of the edge lost its fills under its neighbours' strokes, and round dots on a stroked
  path (105 ms) had no edge. The lines, the band and the rings are still a `Shape`. Qt counts
  a mesh's bytes in an `int`, so a mesh holds at most 2,982,616 discs (`MarkDiscs::max_discs`). Beyond
  that the plot says "Too many marks to draw"; the statistics stay.
- **No band** where all errors are equal: a deviation of nothing, or of rounding, has neither area nor
  limits, and no key.
- **Cost.** Of 20,000 marks: 0.53 ms for the sums, on the pool; 2.5 ms for the discs' centers at 600 px,
  on the GUI thread; 1.9 ms to find the mark nearest the pointer (`tests/view/bench_view.cpp`, as
  above). Of 10,000 marks in the window (`[scatter_plot_time]` in
  `tests/ui/test_scatter_plot_pixels.cpp`, hidden; Release, Xvfb, Mesa's software renderer), the median
  of three runs. The window was idle before each change, and the frame is the first whose sync came
  after it:

  | | GUI-thread call | that frame's sync, which blocks the GUI thread | seen after |
  |---|---|---|---|
  | plot opened, 279 px, 6,819 discs | 10 ms | 7.6 ms | 0.22 s |
  | another band | 1.1 ms | 0.4 ms | 0.13 s |
  | the next mark pointed at | 2.0 ms | 0.4 ms | 18 ms |
  | expanded, 584 px, 9,088 discs | 20 ms | 5.1 ms | 0.18 s |
  | expanded, another size | 3.9 ms | 3.6 ms | 0.14 s |

- **Order.** The outer classes are drawn last, for they are few and are what one looks for.
- **Discs** have the map's colors, its dark edge and its difference in size between the classes
  (6.5 px for the outer two), but not its light outline: they lie closer than on the map. The edges of
  a class are under all its fills, so that marks in a crowd run together and do not turn dark.
- **Of marks at one place on the map** the selected one is on top: two circle layers over the marks',
  whose source is the selection's ring. A mark that is only pointed at in the plot has its ring and its
  label, and stays under those that cover it.
- **Hover** shows the mark's name, both heights and the error in a card beside the mark, on the side
  where there is room. A click or Enter selects the mark, which closes the expanded plot and the plot, and
  shows its card.
- **Keys.** Left and Right go by the observed height, Down and Up by the modeled one, Home and End to
  the lowest and highest observed. A pointer that rests on the plot does not end the walk, one that
  moves does. Escape ends the walk first and then closes the frame. A mark that is
  walked to is announced once the keys rest for 150 ms.
- **Expanded,** the classes stand beside the plot, with a bar for each and its count; the most
  frequent class has the longest, whatever the number of dry marks. They are to read:
  the way from a class to its marks is the legend. "Classes…" opens the dialog.
- **No motion of its own.** The frame grows from its button as the chart's does; rings and values are
  there at once.
- **The CLI** fits through zero, as the application does. `--with-intercept` is v5's flag for the
  other; `--through-origin` is gone.

---

## 5. Restoring an answer

A session shows the gauges' curves of the time of saving, without the network. The code as it is
would fetch again for every network, so this part comes before the file format. It touches only
what exists and can be built first (P5).

**Why it would fetch today.** What Details and Compare compare is a *request*
(`view::edited_request`), and a restored station cannot make the same one:

| Network | What is missing after opening |
|---|---|
| CO-OPS | Without a catalog the choice is `CoopsUnlisted` (`query_state.hpp:70`). When the catalog lands, `relist` starts at the station's default product and datum: the saved ones are lost, and the next save would write the loss. |
| USGS | The series menu is known only from a fetch, so the request is `SeriesFirst`, which sends. |
| NDBC | The file's columns are one answer; a display holds only the chosen one (`inputs_of`, `src/app/displayed.cpp:93`), so another column could not be shown. |
| all | "Latest 7 days" is another range at every opening. |

**The wish.** A choice that cannot be resolved yet carries what it wants, in itself, so there is no
second place to keep in step:
- `CoopsUnlisted` gains `optional<CoopsWish{ProductChoice, Datum, DatumBy}>`. `relist` hands it to
  the catalog's entry as `CoopsChoice` already does for a kept choice (`coops_choice.hpp`,
  `choose_in`).
- `UsgsChoice` is either `UsgsPending{optional<usgs::ByParameter> wish}` or its `UsgsSeriesMenu`;
  `adopt_series` gives the wish to `UsgsSeriesMenu::adopt` as the row to keep.
- `view::saved_choice(MemberChoice) -> SavedChoice` is total: a resolved choice gives its product,
  parameter or column, an unresolved one its wish, unchanged. So saving before a catalog has landed
  loses nothing. `view::from_saved(SavedChoice)` gives the unresolved choice.

```cpp
using SavedChoice = std::variant<SavedCoops, SavedUsgs, NdbcChoice, ProjectStation>;
struct Question { core::QueryRange range; SavedChoice choice; };   // the range as asked: "Latest 7 days"

struct CoopsAnswer { StationId<Coops> station; CoopsWish wish; };
struct UsgsAnswer  { StationId<Usgs> station; usgs::ByParameter series; usgs::SiteSeries site; };  // the menu
using AnsweredChoice = std::variant<CoopsAnswer, UsgsAnswer, NdbcChoice>;   // no project station
struct SavedAnswerParts { core::ResolvedRange range; AnsweredChoice choice;  // as asked, and its instants
                          core::Time fetched;
                          core::StationText name; core::Location location;
                          std::vector<SeriesInput> inputs; };      // NDBC: every column
class SavedAnswer { explicit SavedAnswer(SavedAnswerParts);
                    const SavedAnswerParts& parts(); const Question& asked(); };
```

**The rule.** *Two questions are the same when the range asked for and the choice are equal,
whatever `now` is*; the NDBC column does not count, as it does not in a request today. While a
session is open, a question that it has the answer to gets that answer. Nothing is sent.

**Where it is looked up.** `app::SavedAnswers`, a table filled by a restore and emptied by New and
Open, is given to the three that fetch. Each asks it at the one place where it would start:

| Who | Where | What changes |
|---|---|---|
| `SelectionFetch` | `restart()`, before `StationFetch::start` | with an answer it ends in a new outcome, `Restored{answer}`. `on_request_edited` compares questions, not requests, while an answer is shown: a catalog that lands then changes nothing |
| `CompareFetch` | `start(id, range)`, beside `seed_for` | takes the answer as it takes a seed. `asks_anew` and `seed_for` compare questions likewise |
| `PairFetch` | its start | as `SelectionFetch` |

- `SeriesSource` (`displayed.hpp:115`) gains `shared_ptr<const SavedAnswer>` as its third
  alternative; `inputs_of` picks the column for NDBC. From there on nothing knows the difference:
  units, zone, tiles, chart and export work as for a fetch. `Arrival::requested` is the answer's `at`
  and `Arrival::fetched` its time, so the footer says "Saved 20 Dec 2026, 14:05".
- **Compare's range** is restored settled: `SettledRange{asked, at}` with the saved instants. So the
  promise that every `Ready` member's data are of `instants_of(range())` holds.
- **The header and the map** use the answer's name and position until a catalog has the station,
  and when none has it any more.
- **USGS** menus are made from `site`, so the parameter can be changed; another parameter fetches.

**When it ends.** Refresh and Retry ask the network, whatever the table has. The saved answer is shown
until something better is here. When nothing comes it stays, and Details and the row say why. Another question (another station, product, datum or range) fetches as usual,
and coming back to the first gives the saved answer again. When a new catalog no longer offers the
saved product or datum, the choice falls to the default as today; that is another question, so it is
fetched, and a note says which product is gone, in Details and in the compared station's row. It is
the only case in which opening leads to a request.

**What a save writes:** the answers of what is shown then: Details, the compared stations, the pair.

**Tests**, `app`, for each network, each with a `FakeTransport` that fails the test on any request:
restore before and after the catalog lands, with a product and datum that are not the defaults;
snapshot before it lands gives the wish back; every NDBC column; a USGS parameter from the saved
menu; "Latest" opened a year later; the same gauge in Details and in Compare on two datums, each
with its own answer; Refresh, its failure, and the way back; a product that is gone.

**As built (P5).** As above, and:
- **`core::ResolvedRange`** refuses instants that are not the range's: a `Between` must be them, a
  `Latest` as long as they are. The question is made of the parts, so the two cannot differ.
  `app::saved_answer(arrival, name, location)` makes the answer of what is shown, under the question
  that the arrival itself carries (`FetchedArrival::asked`).
- **Newer data** (`SavedAnswers::newer_came(question, at)`), from Details or from Compare, take the
  answer out of use for good, for an older answer never follows a newer one. An answer over the same
  instants is given to nobody any more. One over other instants is given only to who asks for those
  (`find(question, at)`): Details' three days until now do not take the curve from a comparison that
  stands at the session's three days.
- **Nothing is set aside in the table.** Who asks the network first (`AskFirst::network`) remembers it
  for that fetch alone and does not look into the table, not even when a USGS site's series come or
  a catalog lands. Whoever gets nothing looks again. So Details and Compare cannot put back what the
  other one asked for.
- **Newer than the session** are the data that come while it is open. What was fetched before a session
  is opened does not count: the session is shown as it was saved.
- **Coming back to a station.** A station of the session that is selected, or added to Compare,
  starts at its saved choice, the one over the query's range if it has several, and a USGS site with
  its saved series. That holds for as long as the session is open, also after newer data came. A datum
  that the user picked since the session was opened goes first where the station serves it (decision
  153).
- **"Latest" in Compare is the session's** until a member, of the session or not, has data of later
  instants of that range. From then on that range has the clock's instants for as long as the
  session is open, whatever is taken out or put in. Until then the set's instants are the saved
  ones, the Range field shows those days instead of the preset's name, and the footer says "Saved
  …", the time of the oldest answer shown. "Fetch range" over the same range asks again for the
  members whose answer stopped short of it, as in Details.
- **A Refresh of Compare** over a Latest range asks for the instants of now. The set's instants, and
  so the chart's span, move with the first data that come; when none do, nothing moves. Every line
  stays until its newer one is here. A station that gets nothing keeps its line, of the older instants
  beside the newer ones of the others, and its row says "Not refreshed: …" with Retry. (Until D158 it
  lost the line and showed the error.) A station that joins during a refresh starts over the set's
  instants, and again when these move.
- **The Refresh button** (D158) is `Details::refresh()` and `CompareData::refresh()`: `docs/gui-design.md`
  §4.7. It took the place of Details' "Show the saved data" and of the Retry beside "Saved …".
- **What does not count** in a question, besides the NDBC column: who chose the datum, and the datum
  of a product that takes none. Neither changes a request.
- **Several answers to one question** may differ in their instants (Details' and Compare's of one
  gauge). Details takes the first of the list, so a restore puts Details' answers first. Compare
  takes only one over its own instants.
- **The order of a restore** is in §6.8.
- **`io::SessionAnswer` and `SavedAnswer` are one another** for every network
  (`tests/app/test_session_answer.cpp`). The two
  that have no counterpart: `SeriesInput::origin`, which in an answer is always `given` (what is
  computed for display belongs to a project station, and is in no answer); and an NDBC column that
  the menu does not have, which the file may name. The buoy then has the usual column, its answer is
  left out, and the user is told.
- The footer uses the app's own date style, "Saved Dec 20, 14:05", with the year when it is another.
- `DatumBy::follows_run` is stored and compared like the others; P10 is the first to set it. The
  USGS choice has one since P9. An answer's `UsgsAnswer` does not name it, and `io::UsgsPick` can: P14
  carries it over.
- **A save while newer data are being asked for** (P14) writes the saved answers of the stations asked,
  as they are what can be shown. It may also share the `RawSeries` instead of copying it.
- `PairFetch` (P10) asks the table as the other two do.

---

## 6. Sessions: `.movs`

### 6.1 What the user sees

- **Commands** (`ShellActions.qml:30`): New, Open…, Open recent (the last ten, per user), Save,
  Save as…, with the keys of D63. A session also opens by a drop, from the file manager and as a
  command-line argument.
- **The title** has the session's name and a mark while it has unsaved changes.
- **What counts as a change** is the work: layers and all that is set on them, the compared stations
  and their range, pairs, the types shown. The view is saved too, but looking around changes nothing:
  the camera, the selected station with its query, the chart's window.
- **Before unsaved work is lost** (New, Open, Quit), the application asks: Save, Don't save, Cancel
  (D141), only when there is a layer or a compared station. An export under way is part of the same
  question (D129). When the save fails or is cancelled, New, Open and Quit stop there. A log out or a
  shutdown asks as Quit does (D129, amended 2027-01-01).
- **Too large to save:** said when the layer that makes it so is added, in its row and once in a
  toast, not at the first Save.
- **Saving** shows the toast with Cancel after a second, like an export; the done toast gives the
  file's size.
- **The file changed meanwhile** (another window, a synchronized folder): Save asks before it
  replaces it, by the size and time remembered when it was read or written.

### 6.2 What is in it

| In the session | Not in it: the user's (GD §4.10) |
|---|---|
| *Work:* layers in order, with data and settings; pairing tolerance and pairs by hand; types shown (D122); the compared stations with choices, slots, measure and range | theme, translucency, basemap |
| *View:* camera, the selection with its choice, the range, the chart's window | favorites, recent stations, recent sessions |
| the answers of what is shown (D139, §5) | the USGS key and the Mapbox token, ever |
| the display units and zone, for information (D140) | cache and update settings, the harmonics file |

While a session file is open, the camera and the types shown are the session's: `MapCamera::remember`
and the types' writer in `AppState` (`remember_shown_types`, `src/app/app_state.cpp`) ask
`SettingsStore::remembers_look` first, which `Sessions` sets, and write nothing. New brings the user's own back (D122).

### 6.3 The format

**Built (P3). The normative text is [`session-format.md`](session-format.md)**, with every member,
limit and error; this section is the reasons and an outline.

Gzip over lines of UTF-8, each a JSON document. **A line is read, checked and turned into values
before the next is unpacked.** The order is fixed; a file with another one (sorted by a tool, say) is
told "the lines are in the wrong order", not "damaged".

```text
{"format":"metoceanviewer-session","version":"1.0","requires":[]}    at most 4 KiB
{"application":"5.0.0","saved":"2026-12-20T14:05:11Z","display":{…},"work":{…},"view":{…},"answers":1}
{"answer":{…}}                                                       one line each
{"axis":[[1094601600000,360000,2400],[1095465960000,360000,12]]}     runs of [start, step, count], ms
{"series":{"layer":0,"station":0,"column":0,"axis":0,"value":[0.123,null,…]}}
{"marks":{"layer":1,"mark":[[-87.2,30.4,1.2,2.31,2.05],…]}}          lon, lat, then meters; null is dry
```

**Header members.** `?` is optional. Tokens are those of `docs/series-json.md`,
`docs/station-netcdf.md` and the CLI (`--product`, `docs/cli.md`), so none is invented here.

| Object | Members |
|---|---|
| `display` | `units`? (`metric`, `english`), `zone` (as `defaults/displayZone`) |
| `work` | `layers`, `types` (token to bool, unknown ones kept), `pairing`, `compare`? |
| a layer | `name`, `source` (file name only), `shown`, and either `stations` or `marks` |
| `stations` | `kind`? (`io::FileType` token, for information), `role` (`model`, `observations`), `color` (`{"slot"}` or `{"rgb"}`), `line`? (`solid`, `long_dashes`, `dotted`), `time_shift_ms`, `columns`, `station`: a list of `{id, name, lon, lat, native?, network?}` (`native`: `{x, y, epsg}`, which a station netCDF export writes) |
| a column | `quantity`, `standard_name`? (of a quantity that is not in the registry), `label`?, `unit`?, `datum`? as in the file; `stated`?: `{quantity?, unit?, datum?}`; `shift`?: `{"raise_m"}`, `{"rebase_m", "from", "onto"}` or `{"add"}` |
| `marks` | `unit` (`m`, `ft`), `breaks_m` (7), `plot`: `{intercept: "free" or "through_zero", band: 1, 2, 3 or null}` |
| `pairing` | `tolerance_m`, `manual`: a list of `{layer, station, with: a station or null}` |
| `compare` | `range`, `at`?, `measure` (`{"of": "observed", …}`, with `layer` for a model's), `members`: a list of 1 to 6 `{slot, shown, station}`, no station twice |
| `view` | `camera` `{lat, lon, zoom}`, `range`?, `selected`? (a station, or `{layer, mark}`), `window`? `{from, to}`, `highlighted`? (a slot), `picked_datum`? (CO-OPS), `comparing` |
| `answers` | how many `answer` lines follow, so that a cut file is known for one |
| a station | by `network`: `noaa_coops` `{id}` and, once picked, `{product, interval?, datum, datum_by}`; `usgs` `{id}` and, once picked, `{parameter, sublocation?, datum_by?}`; `ndbc` `{id, column?}`; or `{layer, station}`. A network without a rule here is an unknown station |
| a range | `{"latest_ms"}` or `{"from", "to"}` |
| an answer | `range` and `station` (its question), `at` (`core::ResolvedRange`: it agrees with `range`), `fetched`, `name`, `lon`, `lat`, `site` (USGS only: the site's series, as `docs/station-catalog.md` writes them), `columns` with a `role` each. Its series follow with `answer` in place of `layer` and `station` |

- **Values** are the shortest text that reads back as the same double; `-0.0` keeps its point, as a
  JSON reader takes `-0` for an integer. Missing is `null`; a series with Dry samples has their
  runs, `"dry":[[first,count],…]`, and not a word for every sample as series JSON does.
- **Indices and pooled axes exist in the text only.** `io::SessionFile` nests its data: a layer owns
  its table or its marks, an answer its series, and layers are named by position. So a session in
  memory cannot hold an index into nothing.
- **Line 1** is at most 4 KiB, its line end included, in every version. `detect_file` knows a
  session by it, from the first 64 KiB of the text.
- **Versions** follow our other formats (`docs/station-netcdf.md` §13). Line 1 is read alone, before
  anything else, so a 2.0 file says "needs a newer version" and not "is damaged". A minor version
  adds; what an older reader would ignore and then draw wrong numbers, such as a new member of a
  column that changes its values, is named in `requires`, and a reader that does not know a name
  there refuses the file. A new alternative, such as another kind of shift, needs no name: the layer
  is left out.
  The words are pinned to the minor by a test ("the words of version 1.0"), and a file states the
  lowest minor that has all it uses. A quantity more in the registry is a new word in
  `stated.quantity` and in the `column` of an NDBC station, and `minor_of` asks at those two places.
  As a column's `quantity` it is none: a token that is not known is the file's own there, and one that
  the registry knows by now wins over the `standard_name` beside it.
- **What is dropped, whole.** An unknown token in a layer's columns drops that layer, never the one
  member: a height without its new datum would be a wrong height. So do settings that do not fit the
  columns (`session_settings_unfit`). An unknown network drops that compared station or answer. Words
  that only inform (a layer's `kind`, `units`) read as nothing. Indices are resolved before anything is dropped. Each has its warning.
- When anything was dropped, or the file's minor version is newer, the open file is `Partial`: the
  warning names what is missing, and Save becomes Save as, since it would destroy the rest.

### 6.4 Limits and memory

| Limit | Value |
|---|---|
| series (64 and 16 a value), axes (64 and 8 a time), marks (48) and the text of the `answer` lines, all together | 1 GiB in memory |
| values of one series; runs of one axis | 2²² (40 years at 6 minutes); 2²⁰ |
| line 1, with its line end; line 2, the header; any other line; all of the text | 4 KiB; 16 MiB; 128 MiB; 4 GiB |
| layers; stations of a layer; columns; answers; compared; pairs by hand; marks | 1,000; 2¹⁷; 64; 1,000; 6; 100,000; 1,000,000 |
| a name or label; nesting | 4 KiB; `wire::max_json_depth` (16) |

- Every array has its `Keep::max_elements` (`detail/json.hpp`), so it is cut off while it is parsed
  and not after. The sum is checked with each axis and series, before its values are made. An axis is
  made through the checked time functions, with a positive step.
- The writer keeps the same limits: what we save, we can open. `check_session` finds all that
  `write_session` can refuse, before a file is opened: it measures line 2 and the `answer` lines, and
  bounds the others by their counts. Raising a limit takes a name in `requires`.
- **Peak, saving:** the tables, which are shared, and one line. `gzip` is a sink in front of
  `write_file_atomic`'s stream, never a string. **Opening:** the new session's values, one line
  with its parsed form (about 48 bytes a number: 0.3 GiB at the limit), and the session still open.
  At the limits that is 2.3 GiB.
- Two runs of 500 stations for a year at six minutes (700 MB each) can be open together, and not
  saved. §6.1 says so in time.
- **Measured by P3** on 200 stations for a year, 17.5 million values
  (`mov_io_session_tests "[session][benchmark]"`, `release`, two runs each, on a 20-core host that
  other builds kept busy): 348 MB of text, a file of 167 MB.

  | | With the JSON parser alone | Now |
  |---|---|---|
  | save | 9 to 10 s | 9.5 s |
  | open | 11.4 to 12.6 s | 3.7 s |
  | every line, in memory | 10.5 s | 1.7 s |
  | peak while it saves | 287 MB | 287 MB |
  | peak while it opens, with the old session (280 MB) still there | 570 MB | 562 MB |

  The bound was 5 s for opening, else the `series` lines would have become binary. They stay text: the
  time went into the parser's way through the numbers, so the lines that are spelled as our writer
  spells them are read without it (`src/io/json/session_series.cpp`). Every other line, and each number
  that needs care (`-0`, too small for a normal double, too large), goes to the parser whole, which
  gives verdict and column. `fuzz_session_series` compares the two bit for bit. Of the 9.5 s of a save,
  3.7 are the text; the rest is zlib and the disk. Giving up what was read takes 0.02 s.
- No path and no URL in a file is ever followed (L8). Text goes through `StationText` and is shown as
  plain text (GD §3.3). Errors are `io::Error`'s; the message says "is not a session", "is damaged"
  or "needs a newer version", with the line in its details.

### 6.5 Types, and how a session is taken and put back

| Layer | New |
|---|---|
| `io` | `session.hpp`: `SessionFile`; `read_session(path, ctx) -> expected<Read<SessionFile>, Error>`, `write_session(path, SessionFile, stop)`. `gzip.hpp`: a sink and a reader by lines; zlib stays in `gzip.cpp` |
| `view` | `session.hpp`: `SessionState`, all of a session in `view`'s types, a layer being one value with its data; `work_of(SessionState) -> SessionWork`, the same without data; `to_file`, `from_file`. "Changed" is `work != saved`, with the compiler's own `==`, so no field can be forgotten |
| `app` | `Sessions`: `variant<Untitled, SavedIn, OpenedInPart>`, snapshot, restore. `SessionCommands`: New, Open, Save, Save as and the question before unsaved work is lost. `RecentSessions`. `QuitGuard` asks `SessionCommands` beside the export |
| `ui` | the commands, `UnsavedDialog.qml`, `ReplaceFileDialog.qml`, `RecentMenu.qml`, `SessionFileDialog.qml` |

- **Snapshot:** a turn of the GUI thread copies values and shares the tables; the pool converts and
  writes. What was changed during the save stays "changed".
- **Restore** has two steps (L9):
  1. *Prepare*, on the pool: read, check, build each layer with a new `LayerId`, the map's joined
     source, the choices, the answers. All that can fail or throw is here.
  2. *Swap*, in one turn and `noexcept`: if there is more to lose than when the question was
     answered, ask again. Then files still being added and fetches under way are stopped, and one
     owner after the other takes its prepared part and tells of it (§6.8). The layer list tells of a
     reset, not of each removed layer. The old tables go to the pool to be freed: a gigabyte takes too
     long here.

### 6.6 Opening from the system

- The packages register **`.movs`** as ours (built in P1; `docs/packaging.md`, "Keep in sync"), and not
  `.mvs`: v4 never registered the type, so v5 would be the only program offered for files that it
  refuses.
- Linux and Windows pass the file as an argument. macOS sends a `QFileOpenEvent`, which may come
  before the window is there, so it is kept until it is. `ui::FilesToOpen`
  (`mov/ui/files_to_open.hpp`, P1) takes both to Add data; a file that comes while the application
  runs also brings its window up.
- **Every way in meets in one place:** these two, a drop and the file chooser all end in the switch
  on the route in `AddData::on_detected`, once the file's kind is known. The row of `.movs` in
  `view::file_kind_table` has a route of its own (§6.8).
- A second start with a file opens a second window with its own session.

### 6.7 Tests

- `io`: `read(write(f)) == f` for a session of every layer kind, each optional member absent and
  present, by value; 1.1 with unknown members at each level; `requires`; 2.0; each limit, one over;
  each index out of range; lines swapped, cut, repeated; a bomb; many tiny axes with great counts;
  save cancelled at every line; `fuzz_session` over the lines and over the bytes.
- `view`: `to_file(from_file(f, ids)) == f` when nothing was dropped; the dropped layer, station and
  answer, with the others in place.
- `app`: snapshot, New, restore, snapshot gives an equal file; restore during fetches
  (`live_jobs() == 0`); a throw at each step of prepare leaves the session as it was; a change made
  while it reads; opening sends nothing (§5); each kind of work is a change, no kind of view is; a
  full disk at Quit; a file changed by another program.
- A committed `1.0` file of each layer kind stays readable for good.

### 6.8 As built (P14, P15)

`Sessions` (`mov/app/sessions.hpp`, `AppState::sessions`) saves, opens and starts a session, and asks
nothing. `SessionCommands` (`mov/app/session_commands.hpp`) is what the user meets: the commands, the
window's title and the question before something is lost.

- **What belongs to whom.** `Sessions` has the file, what would be lost (`at_stake`), and what runs. `session_capture` takes a session from the view-models, `session_install` puts one into
  them, and both see them only as `SessionParts`. `view::to_file` and `from_file` are the way between
  `view::SessionState` and `io::SessionFile`: pure, and the only place that knows both.
- **Which answers are saved** goes by station: the selected one, the compared ones, and the gauge beside
  a selected run. Where a network's data are shown it is those. Where none are, because they are on
  their way, or a newer request failed or was held back, it is the open session's own of that station.
  Whether some other station waits plays no part. A station that is shown nowhere any more has none.
- **No save is refused for an answer.** One that has no room is left out, and the toast names its station:
  it can be fetched again. A layer that no session can hold is told of when it is added, with the
  whole check of the format and not its size alone (`io::session_share`), and so are layers that have no
  room together.
- **What a file can have sent.** A range comes back as it was saved, however long. What a session has no
  answer for is asked of the networks when it opens, for 30 requests in all (`RequestBudget`): "the
  latest 3 days" of a gauge is two, and a year of one-minute levels is 92. What does not fit in what is
  left is not sent: the place where its data would be says how many requests it takes, with a button
  "Load". The user lifts that for a station by the button, by selecting or adding it, or with another
  range. 30 is provisional: six compared stations with a month each fit.
- **Work and look.** `view::SessionWork` holds no data: a file's data never change, so a layer is the
  same when its id and its settings are. `app::is_same_work` compares two of them. The choice of a
  compared station counts only when it joins, since later a catalog can change it and the user cannot.
- **What a file cannot have** `to_file` sees to, so that no save is refused for it: a `source` without
  `/`, `\` and bytes that are no UTF-8; no pair whose partner has become a run; no `compare` without a
  station.
- **Saving.** `save` writes to the session's file. It answers `needs_path` for a session without one, and
  for one that was opened with something left out: the file has more than we would write
  (`OpenedInPart`). Before it writes over a file it looks at its size and time.
- **Opening.** The pool reads, converts and builds; `on_step` lets a test throw at each. `PreparedLayers`
  holds what the map needs too, joined already. The ids are reserved before the number of layers is
  known, 1,000 of them.
- **The swap is not §6.5's.** The parts are not all moved in before the first signal. They go one after
  the other, in one turn and with a state between any two that is one the user could have made: the old
  selection and tray go first; then layers, types, pairs, answers; then range, selection, Compare
  and camera. So no view-model needs a second way in, without signals, which only a restore would test.
  Nothing in the swap reads a file, and a network is asked only after the turn, for what has no answer.
  It is `noexcept`: without memory for the little that is left the program ends, since half a session
  under another one's name would be saved over that.
- **Files that are still being added** were for the session before. Opening another, or starting a new one,
  cancels them, and their rows say so. The question before New, Open and Quit counts them as
  something to lose. Without other changes there is nothing to save then, and it only asks whether to
  go on (`SessionQuestion::Kind::DropFiles`).
- **One run, one generation.** `busyChanged` comes once a call is done, so a slot of it can start the
  next. An open that takes another's place reads its file only when that one's read has ended: two large
  sessions are never in memory beside the open one. The price is that a read that hangs, on a network
  drive, holds up the next one until it gives up; Cancel frees the window, not the read.
- **What it may not do.** Restoring makes no recent station (`Selection::restore`), offers no undo and
  says nothing in Compare's toasts (`Compare::forget`, `restore`), and does not write the user's camera
  or types while there is a file.
- **What comes from the file** is written on one line with nothing hidden before it is shown
  (`plain_line`): the names of layers, files and stations, labels and units. A layer's name is cut at 255
  characters wherever it is given (`layer_name`), so that it comes back as the user left it.
- **The question and what is agreed.** New, Open and Quit are a *wish* that `SessionCommands` holds until
  nothing stands in its way. The user agrees to lose what the question named: a value
  (`SessionLosses`: the work and the files being added) that goes with the wish and into
  `Sessions::open`. There the same value is compared with what is there when the file has been read. If
  there is more, nothing is opened (`openHeld`) and the question comes again. So no agreement outlives
  what it was given for.
- **A save under way** is waited for by New, Open and Quit, and by a session that is dropped or comes from
  the system. If the question asked for the save and it fails, is cancelled, or its file dialog is
  dismissed, the wish ends with it. One that only waited goes on, and asks if it must. The same holds
  when the user does not let the save replace another program's file.
- **A save told to stop is over at once** for all of them: on a disk of the network that does not answer
  it may never end. Its task asks the flag right before the rename, so it does not replace what a
  later save wrote. Only a rename that hangs itself still can. At the end of the process the pool waits
  for that task, so a process without a window may remain until the system gives the disk up.
- **One question at a quit.** With unsaved work it is the session's, and it says too that an export under way
  will be cancelled. With an export alone it is the export's (`QuitDialog.qml`).
- **A log out or a shutdown** (`QuitGuard::request_log_out`, `mov/ui/session_end.hpp`) asks the session's
  question too, in the words of Quit, and the answer to the system is no until the user has chosen. After
  Save or Don't save the application quits; the log out goes on by itself on Windows, and is repeated by
  the user on macOS and X11. Cancel keeps the application, and an export under way with it. A session that is being
  saved is waited for, and then asks if something would still be lost. With nothing to lose nothing is
  asked, and an export alone is cancelled. The window comes up by itself (`quitHeld`), since on Windows
  nothing closes it. A system that ends the process before the answer is beyond us: what is not saved is
  then lost.
- **Another program's file.** Save looks at the size and time of the file before it writes. If they are
  others it writes nothing and asks (`ReplaceFileDialog.qml`, Cancel is the default).
- **A name that is no text** (on Windows a path can hold half of a surrogate pair) is refused when a
  session is opened or saved: neither the window nor the settings could name the file.
- **Recent sessions** are the last ten that were opened or saved (`state/recentSessions`). One whose file has
  gone stays in the list, and says so when it is opened: looking for ten files at each opening of the menu
  would stop the window on a network drive that hangs.
- **Save as proposes** the session's own name and folder, else `Untitled.movs` beside the last session, else
  the documents folder. For a session that was opened in part it is "<name> copy.movs".
- **In Add data** a session opens, by the same question as Open's, when it is the only file added. With others it is refused in its row:
  it would take the place of the session that they go into.
- **New** asks nothing of `start_new` itself: the caller has asked. The camera and the types it brings back
  are the settings'.
- **`against_tide` stands with the pairs** and not in its layer: it is a choice of what a run is compared
  with, made, applied and forgotten with the pairs by hand. As a member of a layer it would need a rule
  of its own against a layer of observations, which `role` gives.
- **Not in a session:** "Same times" and the window of the statistics. They are how one comparison is
  looked at, and end with it.
- **What the title's mark costs:** a pass over all layers at each change (`Sessions::check`), 7 ms for
  1,000 layers in a debug build.
- **Left for later:** a fetched series is copied when it is saved and when it is opened, which §6.4
  does not count; an open that is cancelled while a large layer is built ends with that layer.
- **Not built:** the text in the row of a layer that makes a session too large (§6.1). It is told once
  in a toast.

---

## 7. Sessions of v4: `.mvs`

v5 does not open a session of v4 (the owner, 2026-12-31). Such a file is still told from others
(`io::FileType::legacy_session`): Add data lists it as one that can't be read, and says that its data
files can be added themselves. The CLI's `convert` refuses it in the same way. The packages do not
register the type.

---

## 8. Export

- **Model series.** In a comparison, "Shown series" includes the runs, adjusted as shown, each
  under its own station and layer name: a table per station, which CSV can write and the compare plan
  makes already (CH §6.4).
- **The statistics** of §3 as CSV: `statistics-<gauge>.csv`, from "Export CSV…" in "All measures".
  `app::ComparisonExport` takes them from `ComparisonCard::on_screen()`, so the file has the numbers that
  the card shows: of the window or the whole time, each run at its own times or at those that all have.
  `io::write_skill_csv` writes a row per run, and for §3.6 a row per pair. A row says what its numbers are
  of: the run and the gauge, what was done to either (shifts, stated units), how far apart they are, the
  quantity, the unit, the datum, the time asked for and the one covered, and how many times matched. The
  numbers have all their digits, where the table has two or three decimals. The peaks are there with
  their times and the step to which the delay is known, and so is a higher value of the run that is more
  than 6 h from the observed peak. They are always those of the run's own times, also where the measures are
  at the times that all runs have; the column `peak_times_used` says so beside `times_used`. `remark` says
  why there is no peak, or why a run has no measures, in the card's words but with its days in UTC, as all
  times of the file are. A ratio that core does not define for the values is an empty cell without a remark.
- **Marks** as CSV: v4's six columns under a header that names the unit, so the file reads back
  as an HWM file. The class is left out: our own reader would refuse a seventh column.
- **The scatter plot** as PNG and PDF, with a painter (`paint_plot`) and a page of its own
  (`PlotPage`).

**The seam, as built.** `app::FileSaver` saves one file at a time: the folder, the tasks, the toasts
and Cancel are the same for all. Whoever knows what there is to save proposes it as a `FileToSave`: a
name, what the toast says of it, and one of
- a `view::DataPlan`: the series of a chart, which `app::Export` plans;
- a `TextWriter`, which writes a text into the file's stream on the pool, piece by piece, and asks
  the stop token before each: so a long one can be cancelled and never is in memory whole. The marks
  are such a text, and the statistics;
- an `ImageJob`: what lays a picture out, and the thread that may paint it. `image_job()` makes one of
  any kind of picture and its `PageFor<Picture>`, so `FileSaver` knows no picture.

From `propose()` to the end of its save dialog a file is pending. Another one is refused meanwhile, since
not every platform's dialog keeps the window from being used.

`app::HwmExport` (`AppState::hwmExport`) proposes both files of a layer of marks:
- **Marks**: `marks-<layer>.csv`, `io::write_hwm_csv`, beside its reader in `io`. Heights are in the
  file's own unit, not the one shown, with at most nine decimals, on which the classes compare them. A
  mark where the model is dry has ADCIRC's -99999, and its sixth cell is empty. What the round trip
  does not keep is in `hwm_file.hpp`: the seventh column of an ADCIRCModules file (how far the wet
  node is), and heights beyond a billionth of the unit.
  *Open, for the owner:* the header names the unit, but the reader takes the unit chosen in Add data
  and skips the header with a warning. Should it warn when the header names another unit?
- **The plot**: `scatter-<layer>.png` or `.pdf`. `app::plot_picture` lays out what the plot in the
  window has: the name and the counts, the axes in the units shown, the band, the lines, the
  statistics, the lines' meanings and the classes with their counts. The words are
  `hwm_plot_words`' and `hwm_plot_keys`', for the window and the image alike. The rings of the selected mark and of the
  one pointed at are the window's alone. A PNG is 960 by 720 logical pixels at 2 to one, in the theme
  shown; a PDF is the chart's page, in light colors. Of discs of one class within half a logical pixel
  one is drawn. A PDF has at most 5,000 discs (`ui::pdf_most_discs`): beyond that the pixel grows as far
  as it takes, and the counts beside the plot stay those of all marks. Only the GUI thread can paint a
  PDF, at 7 to 9 µs a disc: 84 ms for 10,000 scattered marks with a disc each, 0.7 s for 100,000 and
  4.7 s for a million; with the limit 43, 35 and 33 ms. A PNG is painted on the pool (0.4, 2.4 and 16 s) and has them all.

A layer's name in a file's name is data from outside: `view::layer_file_name` makes it a legal part of
one on every system, as `view` does a station's. A cell of text in a CSV that a spreadsheet would take
for a formula begins with `'` (`io::csv_text`, the one rule for every CSV we write, the command line's
too); a number that we write is none, so `-0.7` stays as it is.

The ways to it: the export button of the plot's card and of the expanded plot has a menu (Plot as PNG
image…, Plot as PDF…, Marks as CSV…), and the layer's menu has Export marks as CSV…. There is no
export dialog, since there is nothing else to choose. While another file is being saved they open the
export dialog, which can cancel that one.

**The composed chart of P10** has series of several stations, each with its own in
`view::ChartedSeries`. In a file of several stations a layer's has the layer's name behind its own
(`view::stations_of`: "Pensacola (Fine mesh)"), and a CSV has a table for each.

Tests: a read-back of each; the statistics' columns against `core::skill`.

---

## 9. Work packages

Sizes: S, M, L as in CH §9, in effort, not dates. Reviewers follow CLAUDE.md's roster; the first
one leads.

| P | What | Size | Needs | Reviewers |
|---|---|---|---|---|
| P1 | Both new `FileType`s through detection, Add data's table, the CLI's `convert`; `.movs` in the packages; a file named at start and `QFileOpenEvent` reach Add data | S | — | neckbeard-nate, architecture-clarity-reviewer |
| P2 | `core`: `skill.hpp` with peaks, `PairMoments`, `nearest_on_ground`, `rebase`, golden values | M | — | ben-deane, sean-parent, jason-turner, conor-hoekstra |
| P3 | `io`: the session format, gzip in pieces, schema, fuzzing, the measurement of §6.4 | L | P1 | neckbeard-nate, ben-deane, sean-parent |
| P4 | Layers as a sum, `StationSettings`, the settings in a display's identity, own colors, the layer's menu, nested rings | M | `rebase` of P2 | ben-deane, architecture-clarity-reviewer, uncle-bob-martin |
| P5 | Restoring an answer (§5), without a file: wishes, `SavedAnswers`, the three sources | M | — | bryce-lelbach, ben-deane, neckbeard-nate |
| P7 | Speed and direction of a run's components | S | — | neckbeard-nate, conor-hoekstra |
| P8 | Add data: inspect stage, forms, the pane | M | P4 | architecture-clarity-reviewer, bryce-lelbach, neckbeard-nate |
| P9 | Pairing and the request table, in `view` | M | P2, P4 | ben-deane, conor-hoekstra |
| P10 | `ModelComparison`, `PairFetch`, Details' composed chart and its export under each series' own station (§8), the gauge's datum | L | P7, P9 | bryce-lelbach, architecture-clarity-reviewer, ben-deane |
| P11 | The comparison in Details, all measures, changing a pair, statistics of the window | M | P10 | architecture-clarity-reviewer, uncle-bob-martin |
| P12 | HWM layer: payload, map style, legend, `HwmRef`, the mark's card, classes, the ramp's ends | M | P4; the unit's option needs P8 | architecture-clarity-reviewer, ben-deane, uncle-bob-martin |
| P13 | HWM scatter plot and statistics; the CLI's default (D137) | M | P12 | architecture-clarity-reviewer, conor-hoekstra, neckbeard-nate |
| P14 | `Sessions`: snapshot, restore, what changed, open files | L | P3, P5, P9, P13's settings | bryce-lelbach, neckbeard-nate, ben-deane, architecture-clarity-reviewer |
| P15 | Session commands, recent files, the question at New, Open and Quit | M | P14 | architecture-clarity-reviewer, uncle-bob-martin, neckbeard-nate |
| P17 | Exports of §8, first the seam: a text and an image source that is no `Chart` | M | P11, P13 | conor-hoekstra, neckbeard-nate, architecture-clarity-reviewer |
| P18 | Compare: Model and Model − observed, peaks against the highlighted member | M | P10, C27, C29 | architecture-clarity-reviewer, ben-deane |
| P19 | Compare all stations | M | P11, P17 | bryce-lelbach, architecture-clarity-reviewer |
| P20 | Phase end: pictures, screen readers, the other pages' sync, the whole gate | M | all | architecture-clarity-reviewer on the whole phase, then documentation-reviewer and prose-editor |

- **At once, side by side:** P1, P2, P5 and P7; P3 follows P1, P4 follows
  `rebase`, which P2 delivers first.
- **After P4,** three lanes: P8; P12 → P13; P9 → P10 → P11. P14 joins them. P17, P18 and P19
  come last.
- **Longest chain:** P4 → P8 → P12 → P13 → P14 → P15 → P20. It gets shorter if P8 delivers the
  pane's frame first, which is all that P12 needs of it. The next: P2 → P9 → P10 → P11 → P17 → P19.
- **Shared files,** where the lanes meet: `project_layer.hpp`, `project_layer_list_model.*`,
  `displayed.*`, `app_state.*`, `DetailsFrame.qml`. P4 changes the first two once, for all.
- P3 stays "1.0 draft" until P14 has saved every kind of layer: what is added after that is a new minor
  version, named in `requires`.
- **For P9,** from P4's review: `table.series()` and `table.column_of()` see the file and not the
  settings. Pairing by them would miss a stated quantity and compare values that are not shifted.
  `StationLayer` should offer the only way: a station's adjusted series, the adjusted meta, and
  `column_of` an adjusted quantity. A layer's role is no part of a display's identity, so pairing
  listens to `settingsChanged` itself.
- **To cut first:** P19, then P18.

**The approved drawings** (D143) are outside the repository (D79): Add data's pane; Details in the light
and dark themes and at 960 × 600, with a peak not observed and one observed; All measures; the marks on
the map and one's card; the scatter plot in the panel and expanded; a layer's menu and the shift dialog;
Compare all stations.

**Risks**

| Risk | Mitigation |
|---|---|
| Real ADCIRC and Cocoa files differ from our made-up ones | the check of our readers against both programs' sources, before P8 |
| No real HWM file | `ADCIRCModules/utilities/highWaterMarks` has to do; the owner's first test shows the rest |
| Details has little room for the comparison | the short form of §3.1, with a `gui` test at 960 × 600 |
| Numbers that mislead: another datum, a gauge that stopped, spin-up | no statistics without a common datum; §3.3; n in every row; a start time in §3.6 |
| Restore meets every view-model at once | §5 built and tested first and alone; prepare, then swap |
| Text is too slow for large sessions | measured in P3, with the change named in §6.4 |

---

## 10. The owner's decisions

Asked and answered on 2026-12-25, D130 to D141 as recommended. The text is in the plan, §6.

| Decision | About | Here |
|---|---|---|
| D130 | the measures; a peak that was not observed | §3.2, §3.3 |
| D131 | the model interpolated to the gauge's times | §3.2 |
| D132 | asking for a run's datum | §2.1 |
| D133 | the gauge on the run's datum | §3.4 |
| D134 | the user's own observations first; amends D51 | §3.4 |
| D135 | USGS heights above a gauge's own zero | §3.4 |
| D136 | "Compare all stations" | §3.6 |
| D137 | the HWM regression through zero first. As v4's window had it, where the box was ticked at first and the statistics ignored it (LF N1); v4's command line, and v5's until P13, fit an intercept | §4.1 |
| D138 | the HWM band around the mean error; v4 drew it around the 1:1 line | §4.1 |
| D139 | gauge data in a session | §5, §6.2 |
| D140 | units and zone recorded, not applied | §6.2 |
| D141 | the question before unsaved work is lost | §6.1 |
| D142 | D-Flow FM and Delft3D wait for a real file | §1 |
| D143 | the drawings; the comparison above the chart | §3.1, §9 |
| D157 | a gauge on the run's datum before a nearer one without (2026-12-29) | §3.4 |
| D160 | a run of tides alone against NOAA's predicted tide, as a choice (2026-12-29) | §3.4 |

**Real files.** The sources of ADCIRC and Cocoa, read-only beside this repository, stand in for model
files. Of HWM files only v4's own test files are there, with those of
`ADCIRCModules/utilities/highWaterMarks`.

---

## 11. Sync items for other documents

To change as the packages are built. Done: `packaging.md` with `packaging/` for
`.movs`, and `cli.md` on session files (P1); `session-format.md` with its schema, and the session in
`core-design.md` §5.11 and `adding-a-network.md` §3 (P3); `ObservedOf` in
`adding-a-network.md` §5 (P9); the keys `defaults/hwmBreaksMeters` and `…Feet` (P12) and
`defaults/pairingToleranceMeters` (P11) in `gui-design.md` §4.10.

| Page | What |
|---|---|
| `docs/packaging.md` and `packaging/` | `.movs` as the session type (§6.6) |
| `docs/gui-design.md` §1.2, §4.9, §4.10 | the options pane; the key `state/recentSessions`; what a session holds |
| `docs/chart-design.md` §1.3, §6.2, §6.3 | a layer's color, the composed chart, the `Measure` variant, questions in place of requests |
| `docs/core-design.md` §3, §5, §9.3 | `skill.hpp`, `PairMoments`, `rebase` |
| `docs/v5-extras.md` item C | it says no interpolation in v5.0, and that `residual` serves model minus observed: §3.2 replaces both |
| `docs/cli.md` | `convert` refuses session files; `hwm-stats`' default (D137) |
| `docs/session-format.md` | "draft" goes, once P14 is built |
