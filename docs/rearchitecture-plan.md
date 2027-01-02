# MetOceanViewer v5 — Re-architecture Plan

Status: **proposed** (review completed 2026-10-06 against commit `e5a4e0af`, v4.5.1).
All `file:line` references below are relative to that commit.

## 0. Summary

- **Do not port to Python.** Rewrite in place on **Qt 6 + QML + MapLibre Native Qt**
  with a new, Qt-free, strongly typed C++23 core.
- The GUI is rewritten from scratch, the data layer is heavily restructured (most
  logic is salvageable in *intent*, little is salvageable as *code*), and the build
  and distribution are replaced entirely.
- Order of work: build/CI/packaging first, then headless core + tests, then
  providers + CLI, then the GUI.
- The legacy v4 code stays buildable on `master` (or a `legacy` branch) until v5
  reaches feature parity.

### Why not Python

1. **The map is the hard requirement.** No Python GUI toolkit has a native GPU
   vector map. A Python port ends up embedding MapLibre GL JS in a webview, i.e. a
   web app with Python plumbing.
2. **Distribution gets harder, not easier.** Shipping a notarized macOS DMG and a
   Windows installer that bundle a Python runtime, netCDF/HDF5 and a binding to
   XTide (C++) is more fragile than `macdeployqt`/`windeployqt` on one binary.
3. **The domain logic is small.** About 3–4k lines of real logic (parsers,
   fetchers, datum shifts, HWM statistics) map directly onto a typed C++ core.

The only credible alternative considered was a Tauri-style app (MapLibre GL JS +
uPlot). It was rejected because netCDF and XTide would need a separate native
backend anyway.

---

## 1. Current state: findings

The codebase is about 14k hand-written lines, plus a 5.4k-line `mainwindow.ui`.
The vendored `thirdparty/` tree is excluded from that count.

### 1.1 Architecture problems

- **`MainWindow` god object.** It has about 100 `on_*` slots (`MetOceanViewer/src/mainwindow.h`).
  The same per-source tab code is copy-pasted seven times: NOAA, USGS, NDBC, XTide,
  CRMS, user time series and HWM, each with its own `ui*tab.cpp`.
- **Controllers are coupled to widgets.** For example, `Noaa` takes about 12 raw
  widget pointers in its constructor (`MetOceanViewer/src/noaa.cpp:30`). Business logic
  reads directly from `QComboBox::currentIndex()`.
- **Blocking network on the UI thread.** Requests are made with nested
  `QEventLoop::exec()`:
  - `libraries/libmetocean/noaacoops.cpp:141`
  - `libraries/libmetocean/usgswaterdata.cpp:78`
  - `libraries/libmetocean/ndbcdata.cpp:96`
  - `MetOceanViewer/src/updatedialog.cpp:123`

  There is also a busy-wait, `Generic::delay()` with `processEvents`
  (`libraries/libmetocean/generic.cpp:31`).
- **Error handling.**
  - Functions return `int` codes, often accumulated with `ierr +=`.
  - Errors also come back as string-ly typed `errorString()`.
  - A single global enum (`MetOceanViewer/src/metoceanviewer.h`) mixes every subsystem.
- **Ownership is raw `new`/`delete` through `QObject` parents.** `HmdfStation*`
  instances are shared between two `Hmdf` parents
  (`MetOceanViewer/src/usertimeseries.cpp:659-661`).
- **Map performance is limited by the design.**
  - Every station is a QML `MapQuickItem` delegate (`MetOceanViewer/qml/MovMapItem.qml`).
  - Selection is a JS loop over `mapItemView.children` (`MetOceanViewer/qml/MapViewer.qml`).
  - That is why viewport filtering, `MAX_NUM_DISPLAYED_STATIONS 250`
    (`MetOceanViewer/src/errors.h`) and the four debounce timers exist.
- **Time zones.** `libraries/libmetocean/timezone.cpp` (1221 lines) is 238
  generated `insert` calls mapping abbreviations to fixed offsets. It has these problems:
  - No DST handling.
  - Ambiguous abbreviations (AST, ACT, AMST) resolve to the first hit.
  - `offsetFromUtc` ignores its `location` argument (`:127`).
  - The table is rebuilt every time a `Timezone` is constructed.
- **Station lists.** Five CSVs are embedded via `resource_files.qrc` (about 2.7 MB,
  40.7k lines). Their delimiters (`;` vs `,`), headers and lat/lon column order are
  inconsistent. NOAA "present" is stored as 2050 (`stationlocations.cpp:69`). The
  lists are re-parsed on every `readMarkers()` call.
- **Three incompatible "station netCDF" dialects:**
  - CRMS: `%06i` names, plus `station_name`/`reference` attributes.
  - `Hmdf::writeNetcdf`: `%4.4i` names, plus `referenceDate`.
  - `NetcdfTimeseries`: `%04i` names.
- **Startup requires internet.** It does a blocking GET to `http://www.google.com`
  with no timeout and exits if offline (`MetOceanViewer/src/main.cpp:38`, `generic.cpp:67-77`).

### 1.2 Confirmed correctness bugs in shipped v4.5.1

The first three bugs were verified by reading the source directly.

| # | Location | Bug |
|---|----------|-----|
| 1 | `MetOceanViewer/src/adcircstationoutput.cpp:98-100` | ASCII vector magnitude computes `pow(u²+v², 2)` instead of `sqrt`. |
| 2 | `MetOceanViewer/src/dflow.cpp:23-29` | Init status is inverted: on error it sets `_isInitialized = true`. |
| 3 | `libraries/libmetocean/hmdf.cpp:105-106` | `readImeds` opens with `std::fstream` (in\|out mode), so read-only files fail to open. `fid.bad()` does not catch this, so it returns success with no data. |
| 4 | `adcircstationoutput.cpp:238,275,283` | Untyped `nc_get_vara` / `nc_inq_var_fill` into `double` misreads `float` variables. The test fixtures are all `double`, which hides this. |
| 5 | `adcircstationoutput.cpp:162-305`, `dflow.cpp:450-551`, `session.cpp` (about 40 returns), `crmsdata.cpp` | `ncid` leaks on error paths. `dflow::_getTime` never closes the file. |
| 6 | `libraries/libmetocean/netcdftimeseries.cpp:58`, `hmdf.cpp:265` | The `NCCHECK` macro calls `nc_close` on an uninitialised `ncid` when `nc_open` fails. |
| 7 | `netcdftimeseries.cpp:90` | `substr(200*i, 200)` overruns the buffer whenever the name length is not 200. |
| 8 | `netcdftimeseries.cpp:117` | `nc_get_att_text` writes into a fixed 80-byte buffer without checking `attlen` (buffer overflow). |
| 9 | `netcdftimeseries.cpp:124` | Data equal to `NC_FILL_DOUBLE` is never masked. |
| 10 | `netcdftimeseries.cpp:184-188` | `getEpsg` returns netCDF error codes as if they were EPSG codes. |
| 11 | `dflow.cpp:478,530` | Name stride is hard-coded to 200 instead of `name_len`. The reference date is parsed with a hard-coded `substr(14,19)`. |
| 12 | `dflow.cpp:291,391,494` | `QMap::operator[]` silently returns id 0 for missing dim/var names. `_get3d` checks `laydimw` but reads `laydim`. Fill value is hard-coded as `-999.0` and compared with `==`. |
| 13 | `hmdf.cpp:459-460` | `dataBounds` initialises min/max inverted, so the date bounds never update. |
| 14 | `hmdfstation.cpp:135` | `dataBounds` dereferences `end()` on empty data. |
| 15 | `hmdf.cpp:321,329,378,416` | `QString::length()` used as the UTF-8 byte length. `units` written with length 3. `nc_put_vara_text` with count 200 over-reads shorter strings. |
| 16 | `crmsdata.cpp:41-106,127,179-182,228` | `nc_open` result ignored and the function always returns 0. 200-byte attribute buffers unchecked. Blank CSV lines index `sl[1]`/`sl[2]`, which is UB. |
| 17 | `MetOceanViewer/src/usertimeseries.cpp:151` | Compares a `QString*` with `QString()`, so the empty check never fires. |
| 18 | `usertimeseries.cpp:100-102` | `QPainter` is constructed on the printer and then `begin()` is called again. |
| 19 | `MetOceanViewer/src/session.cpp:101` | The existing session file is deleted before the new one is written, so a failed save loses data. |
| 20 | `session.cpp:486,630,700` | A missing `linestyle` shows an "Error Saving" dialog while *opening*. Paths are always prefixed with the current directory, which breaks absolute paths. |
| 21 | `session.cpp` | `nc_free_string` is never called, so every string read leaks. |
| 22 | `MetOceanViewer/function_tests/SessionFiles/*.mvs` | The fixtures no longer load. They store `filetype` as a string, so `Session::open` aborts at `epsg` (`session.cpp:478`). The untyped read of `filetype` would also write 8 bytes into an `int[1]`. |
| 23 | `MetOceanViewer/src/updatedialog.cpp:44,75,129` | `operator<` and `operator>` order Dev/Rev inconsistently. The reply is never deleted. The remote URL is injected into rich text unescaped. |
| 24 | `MetOceanData/metoceandata.cpp:335-345,407,548,564,584,593` | CLI off-by-one bugs in menu bounds. XTide output is always labelled "MLLW". USGS indexes `station(i)` after stations have been skipped. |
| 25 | `MetOceanData/options.cpp:240,288` | `checkIntegerString` can never return -1. The whole qrc CSV is re-parsed for every station line. |
| 26 | `ProcessCrmsDatabase/src/crmsdatabase.cpp:137-157,261-266` | `max_element` on an empty vector. Unchecked `split[0..3]`. The last station is dropped when the file lacks a trailing newline. Strings over 200 chars overflow. |

### 1.3 Build and distribution problems

- **Installer scripts hard-code one developer's machine.** Each targets a different Qt version:
  - `MetOceanInstaller/buildInstaller_Unix.sh` — 5.12.1 static, IFW 3.0
  - `buildInstaller_Windows.sh` — 5.13.1, MSVC2017
  - `buildInstaller_Windows_mingw.sh` — 5.14.2, MinGW under cygwin
  - `buildDmg_MacOSX.sh` — 5.14.1
- **Windows deploy check never runs.** The scripts test `$windDeployQtBinary`, but the
  variable is `winDeployQtBinary` (`buildInstaller_Windows.sh:19`, `_mingw.sh:12`).
- **The MinGW script mixes ABIs.** It links against the MSVC netCDF import libraries.
- **Unix bundling parses `ldd` output.** It only copies netCDF/HDF5 and misses curl,
  zlib, proj, ssl and libstdc++.
- **Prebuilt Windows binaries are committed.** These include netCDF 4.3.3.1 (2015),
  HDF5 1.8.14, libcurl 7.35.0 (2014), zlib 1.2.8 and OpenSSL 1.1.1c (end of life).
  All have known CVEs.
- **`thirdparty/boost_1_67_0` (150 MB, most of the 135 MiB git pack)** is used only for:
  - `algorithm/string`, `format`, `lexical_cast`
  - `progress.hpp`
  - Spirit Qi/Phoenix, in `hmdfasciiparser.cpp`, `noaacoops.cpp` and `cdate.cpp`
- **Version numbers disagree across files:**
  - `version.h` says 4.5.1.
  - `global.pri` and the IFW packages say 4.4.0.
  - `config.xml` says 4.0.0.
  - The netCDF package claims 4.4.1, but the DLL is actually 4.3.3.1.
- **Platform metadata is thin.** There is no Info.plist and no Windows VERSIONINFO.
- **`.travis.yml` is dead.** It targets Xenial, travis-ci.org and the abandoned
  `beineri` PPA, and runs no tests.
- **`ProcessCrmsDatabase/CMakeLists.txt` is broken.** It has no `project()` and
  hand-rolls `-std=c++11`.
- **There are no automated tests.** `MetOceanViewer/function_tests` contains fixtures only.

### 1.4 External endpoints in use

- NOAA CO-OPS: `api.tidesandcurrents.noaa.gov/api/prod/datagetter` (`noaacoops.cpp:120`)
- NDBC: `ndbc.noaa.gov/view_text_file.php` (`ndbcdata.cpp:82`)
- USGS: `nwis.waterdata.usgs.gov/usa/nwis/uv` and `waterservices.usgs.gov/nwis/{iv,dv}`
  (`usgswaterdata.cpp:62-69`). **These are legacy NWIS endpoints that USGS is
  retiring in favor of its new Water Data APIs. Verify the current status and
  timeline before implementing the USGS provider; write against the new API.**
- CRMS: `metoceanviewer.s3.amazonaws.com/crms.nc`, produced by `ProcessCrmsDatabase`
- Update check: `raw.githubusercontent.com/.../mov_release_revision.txt`
- Tiles: OSM, Mapbox (user key) and Esri

---

## 2. Target architecture

### 2.1 Repository layout

```
CMakeLists.txt  CMakePresets.json  vcpkg.json
cmake/
src/core/        # C++23, NO Qt: domain types, units, datums, stats, time series
src/io/          # NO Qt: RAII netCDF wrapper; IMEDS, ADCIRC (ascii/nc), DFlow, CSV, HWM, generic nc;
                 #   provider wire formats, JSON (nlohmann/json), gzip (docs/providers-design.md §4)
src/fetch/       # NO Qt: fetch orchestration: stages, merging, retry and origin policies, the
                 #   sans-IO machine, the provider error type (docs/providers-design.md §5)
src/providers/   # Qt (Core public; Network, Concurrent private), built only with MOV_ENABLE_QT:
                 #   NOAA CO-OPS, USGS, NDBC, tide harmonics; the network edge
src/view/        # NO Qt: presentation rules (marker radii, picking, presets, menu rows, theme rules;
                 #   decision 77, docs/gui-design.md §3.1)
src/app/         # Qt Core and Concurrent only: view-models (QObject), AppState, settings, clock and
                 #   timers; no QML macros (docs/gui-design.md §3)
src/ui/          # the composition (run_application), startup code (mov_ui), main.cpp, the
                 #   metoceanviewer executable; QML registration of app's types (QML_FOREIGN)
src/ui/qml/      # QML module MetOceanViewer: map shell, panels, chart, theme
src/cli/         # metocean-data CLI (+ hwm-stats subcommand)
tools/           # station-list builder
tests/           # Catch2; recorded API fixtures; golden files
packaging/       # macos/, windows/, linux/ — CPack config, icons, DMG background, Info.plist
docs/
```

Dependencies may only point in one direction: `core ← io ← fetch ← providers ← view ← app ← ui`.
Enforce this with CMake target dependencies, so that `core`, `io`, `fetch` and `view` cannot
link Qt (`view` therefore links only `core`, `io` and `fetch`), and `app` cannot link Qt Gui,
Qml or Quick. The CLI depends on `providers` and below, never on `view`, `app` or `ui`.

### 2.2 Type-driven domain model (Ben Deane style: make illegal states unrepresentable)

| Today | Becomes |
|---|---|
| `QString id` for every provider | `StationId<Provider>` (tagged strong type). Passing a USGS id to the NOAA fetcher does not compile. |
| `m_productIndex == 0`, `"wind:speed"` split on `:` | `using CoopsProduct = std::variant<WaterLevel, Predictions, Wind<Component>, AirTemp, …>`. Each alternative provides `units()`, `label()` and `query_params()`. |
| `-std::numeric_limits<double>::max()` nulls, `modeled < -900` means "Dry" | `std::optional<Length>` or an explicit `enum class WetDry`. No in-band sentinels anywhere. |
| Valid dates 1900 / 2050 meaning unbounded | `ValidRange{ sys_days start; std::optional<sys_days> end; }` |
| `qint64` ms plus ad-hoc offset arithmetic before plotting | `std::chrono::sys_time<milliseconds>` everywhere. The time zone is a display-only concern (`QTimeZone`, IANA). |
| `"MSL"`, `"Stnd"`, `Datum::datumID(QString)` | `enum class VerticalDatum`, converted with `shift(TimeSeries, from, to, const DatumTable&) -> Result<TimeSeries>` |
| One `Station` class carrying HWM fields | Separate `GaugeStation`, `HighWaterMark` and `ModelStation` types |
| Two `Hmdf*` in a vector (index 0 = observed, 1 = predicted) | `struct ObsVsPred { TimeSeries observed; TimeSeries predicted; };` |
| `int` codes and `errorString()` | `std::expected<T, Error>`, where `Error` is a per-domain variant (`NetError`, `ParseError`, `NcError{code, var}`, …) formatted only at the UI edge |
| `TimeRange` checked at runtime in `Noaa::fetchNOAAData` | `TimeRange::make(a, b) -> expected<TimeRange, …>`. A constructed `TimeRange` is always valid. |
| Units as display strings | Strong `Length`/`Speed`/`Temperature` types carrying their unit, or adopt mp-units if the overhead is acceptable |
| QML `markerMode === 0..3` | A typed layer style per layer |

`TimeSeries` is a plain value type: a struct of arrays (`std::vector<sys_time<ms>>`,
`std::vector<double>`) plus metadata. It is not a `QObject` and is cheap to move.

Parsers are pure functions, for example
`parse_coops_json(std::string_view) -> expected<TimeSeries, ParseError>`.

Replace Boost with `std::format`, `<charconv>`/`std::from_chars` and `std::ranges`/`std::views::split`.

**netCDF:** write one small RAII wrapper, used by every reader and writer:
- `NcFile` closes on destruction.
- Typed `get<T>`/`put<T>` calls check `nc_inq_vartype`.
- Every call returns `expected`.
- String attributes are sized from `attlen`.
- Fill values are read from attributes and turned into an `optional`/mask.

This fixes bug classes 4–16 structurally.

**One station netCDF dialect**, documented in `docs/`. Readers accept the three
legacy dialects; the writer emits only the new one.

### 2.3 Async model

- Providers satisfy a concept like `fetch(const Request&) -> QFuture<expected<TimeSeries, Error>>`.
  Use Qt 6 `QFuture::then`, or QCoro if coroutines are preferred; pick one and use it consistently.
- Run CPU-heavy work on `QtConcurrent::run`: netCDF reads, parsing, datum shifts and
  station list loading.
- Every operation must be cancellable, with a timeout and visible progress.
  A new selection cancels the in-flight fetch.
- No `QEventLoop::exec()` and no `processEvents()` anywhere.
- Startup does no blocking network I/O. Being offline is a normal state, not a fatal one.

### 2.4 Map: MapLibre Native Qt

- Qt 6's Qt Location dropped the `mapboxgl` plugin. MapLibre Native Qt provides the
  Qt 6 replacement with the same GPU vector rendering that made v4's Mapbox GL path fast.
- Stations are **GeoJSON sources plus symbol/circle layers styled from data**
  (`docs/gui-design.md` §5.2):
  - Provider icon.
  - Active/inactive state.
  - HWM error category.
  - One style layer per station type's visual kind, filtered by the shown types (decision
    70). No clustering (decision 64): markers shrink with zoom.
- Feed sources from C++. Do not create per-marker QML items.
- The design target is all ~40k stations loaded at once at interactive frame rates.
  This removes viewport filtering, the 250-marker cap and the debounce timers.
- Basemaps (decisions 3, 61, 81; `docs/gui-design.md` §5.1):
  - OpenFreeMap's keyless vector styles: `positron` in light mode, `dark` in dark mode,
    `liberty` as a choice.
  - Mapbox's styles via the user's token: light and dark, streets, outdoors, and satellite
    with or without labels (decisions 148 and 162).

### 2.5 Charts

- Draw the lines with a stock Qt Quick **`Shape`** (§6, decision 128). Gridlines, value
  labels and the time axis are our own QML items. Qt Graphs was too slow for the lines, and
  Qt Charts is being phased out.
- Add C++-side **M4 decimation** (first/min/max/last per pixel column, which is
  pixel-exact for line rasterization; refined from min/max on 2026-10-07; the
  recipe is in `docs/chart-design.md` §5.3), over a min/max index, so multi-year USGS or NDBC
  series stay smooth when zooming.
- Hide the lines behind a thin boundary (`LineLayer.qml`). If the `Shape` is too slow on
  real hardware, a custom `QQuickItem` line renderer
  (`QSGGeometry` line strips) can replace it without touching the rest of the app.
- Export to PNG and PDF, both painted from one picture of the chart (`QImage`,
  `QPdfWriter`; decision 68).

### 2.6 UI layout

A screenshot of a web app (`screenshot.png` at repo root) is the reference for
*organization*, not pixel-exact look.

- **Full-bleed map.** NOAA, USGS, NDBC and XTide become **toggleable layers on
  one map**, each with a distinct icon. This replaces the per-source tabs.
- **Left floating panel** with two tabs, Data and Query, switched by a rail on the
  window edge (decision 50). Data holds the station layers, switched per provider and
  per station type, and the project layers with Add data. Query holds time range,
  product, datum, units and display time zone, and adapts to the provider of the
  selected station. The panel is collapsible; the rail stays.
- **Right "Details" panel:**
  - The selected station's name and id.
  - Headline statistics (peak observed, peak predicted/modeled, etc.).
  - The chart, with download, expand and close actions.
  - The legend.
- **Projects:** model output (ADCIRC, DFlow, IMEDS, generic netCDF) and HWM files are
  loaded as project layers.
  - Their stations appear on the same map.
  - The Details panel overlays model output against the observed series for the
    selected location.
  - HWM projects add the scatter/regression view and color-coded HWM markers.
  - This replaces the "Plot Time Series Stations" and "Plot High Water Marks" tabs.
- **Theming:** dark and light themes built on Qt Quick Controls (Basic style) with
  centrally defined theme tokens.
- **Sessions** use a versioned JSON schema in `.movs` files that embed their data
  (decision 57). Legacy `.mvs` files are recognized and refused with a sentence that says to add
  their data files themselves (the owner, 2026-12-31).
- **Settings** use `QSettings`. Consider QtKeychain for API tokens.
- **Updates:** check the GitHub Releases API for the latest tag, asynchronously and
  never at startup in a way that blocks.

### 2.7 Other replacements

| Old | New |
|---|---|
| `timezone.cpp` table | `QTimeZone` (IANA) |
| ezproj submodule (used in `addtimeseriesdialog.cpp`, `usertimeseries.cpp`) | PROJ via vcpkg |
| Vendored netCDF/HDF5/curl/zlib/OpenSSL | vcpkg manifest. Qt 6 uses Schannel on Windows and the native backend on macOS, so OpenSSL does not need to be shipped. |
| Embedded inconsistent CSVs | One normalized station asset generated at build time by `tools/`, loaded once off-thread, plus an optional "refresh station list from APIs" action |
| XTide 2.15.1 compiled via a hand-listed `.pro` | Keep vendored, but build it as its own CMake target with warnings isolated. Consider upgrading to the latest XTide/libtcd and the latest `harmonics.tcd`. |
| `ProcessCrmsDatabase` (Unix-only, shares no code) | Deleted with the CRMS feature (§6, decision 7) |

---

## 3. Qt 6

- Use **Qt 6.8 LTS at minimum**. Move to the current Qt 6 release if it contains
  Qt Location features you need.
- **Pinned: Qt 6.11.3** (decided 2026-10-06). MapLibre Native Qt has no tagged
  release newer than v3.0.0 (2024, Qt ≤ 6.7). Its `main` branch CI targets Qt 6.11.2,
  so build MapLibre Native Qt from source at a pinned commit.
- **Development environment:** the Docker image in `tools/dev/` (Ubuntu 24.04, GCC 14,
  LLVM 20 tooling, vcpkg, Qt via aqtinstall). It mirrors the `ubuntu-24.04` CI job.
  The host's Debian 12 GCC 12 lacks `<format>`.
- **Branching:** v5 is developed on the long-lived `v5` branch; `master` stays legacy v4.
- Build with CMake using `qt_standard_project_setup()` and `qt_add_qml_module`.
  QML is compiled and type-checked; enable `qmllint` in CI.
- Use C++23 (`std::expected`, `std::ranges`, `std::format`). Confirm that the minimum
  MSVC, Apple Clang and GCC versions in CI all provide `<expected>` and `<format>`.
- Qt modules: Core, Gui, Network, Quick, QuickControls2, Positioning, Location,
  Concurrent, PrintSupport (if needed).
- **Do not port the v4 Qt 5 widget code to Qt 6.** It is being replaced, not migrated.
- Licensing: the modules used are LGPL-3 or GPL, and the app is GPL-3, so this is
  compatible. Ship Qt dynamically linked via the deploy tools.

---

## 4. Distribution

Implemented in Phase 1: see `docs/packaging.md` (macOS and Windows not yet run).

- **CI:** GitHub Actions matrix.

  | Runner | Toolchain |
  |---|---|
  | `windows-2022` | MSVC |
  | `macos-14`+ | arm64 |
  | `ubuntu-24.04` | GCC |

  - Install Qt with `aqtinstall`.
  - Use vcpkg manifest mode with binary caching, plus ccache/sccache.
  - Every PR builds and runs tests.
  - Tag pushes produce signed release artifacts on a GitHub Release.
- **Versioning:** single source of truth is `project(VERSION …)` in CMake. Generate
  `version.h`, Info.plist, the Windows VERSIONINFO `.rc` and the CPack metadata from it.
- **macOS (Apple Silicon, arm64 only):**
  1. `macdeployqt`.
  2. Codesign with Developer ID Application and the hardened runtime.
  3. `xcrun notarytool submit --wait`.
  4. `xcrun stapler staple`.
  5. Build a **classic drag-to-Applications DMG** (background image, app icon plus an
     `/Applications` symlink, fixed icon positions) using `create-dmg` or CPack
     `DragNDrop` with `CPACK_DMG_BACKGROUND_IMAGE` and `CPACK_DMG_DS_STORE_SETUP_SCRIPT`.
  6. Sign and notarize the DMG itself as well.
  7. Provide a proper Info.plist with bundle id, version, icon, and document types
     for session files.
- **Windows (x64):**
  - `windeployqt`.
  - **Inno Setup** installer (CPack has an `INNOSETUP` generator), for the user alone
    (§6.166; no portable zip).
  - Embed VERSIONINFO.
  - Ship an application manifest with `activeCodePage=UTF-8` and
    `longPathAware=true`: netCDF-C 4.9.3 treats Windows paths as text in the
    active code page, so non-ASCII and long paths need both (see
    `docs/core-design.md` §4.1, Paths).
  - Code signing: **Azure Artifact Signing** (formerly Trusted Signing), once the account
    exists (§6.1).
  - The installer registers the session file association.
- **Linux:** a single **AppImage** built with `linuxdeploy` and its Qt plugin (§6.2). No
  distro packages; Flatpak only if requested later.
- **Delete:**
  - `MetOceanInstaller/` (Qt IFW)
  - `.travis.yml`, `.codacy.yml`
  - all `*.pro`/`*.pri`
  - `thirdparty/{boost_1_67_0,netcdf,openssl}`
  - `mov_release_revision.txt`, once the Releases API check exists
- Consider starting a fresh history, or a filtered history, for v5 to drop the
  135 MiB Boost pack.

---

## 5. Phases

Each phase ends with working, tested, CI-green software. Do not start GUI work
before Phase 3's provider track (P1–P10, `docs/providers-design.md`) is done and
CI-green; the tide track (H2–H9) may finish alongside Phase 4 (decision 36).

1. **Foundation**
   - CMake, presets, vcpkg manifest and the GitHub Actions matrix on all three OSes.
   - A skeleton QML app that opens a MapLibre map.
   - The complete packaging pipeline, signing included as soon as accounts exist.
     The skeleton must produce a signed and notarized DMG and a Windows installer
     before Phase 2 starts.
2. **Core and I/O (headless)**
   - Domain types, the RAII netCDF wrapper and all file readers/writers: IMEDS,
     ADCIRC ASCII/netCDF, DFlow, generic netCDF, HWM, CSV.
   - HWM statistics.
   - Catch2 golden-file tests built from `MetOceanViewer/function_tests`.
   - **Add float-typed and fill-value fixtures**, because the current ones hide
     bugs 4 and 9.
   - Every bug in §1.2 that falls in scope gets a regression test.
3. **Providers and CLI**
   - Async NOAA CO-OPS, USGS (**new Water Data API**), NDBC and the tide harmonics
     provider (decision 31).
   - Recorded-response fixture tests, plus a separate opt-in live-API test job
     (nightly, non-blocking).
   - Rebuild `metocean-data` on top of the providers: fully flag-driven with no
     `std::cin` prompts, and an `hwm-stats` subcommand that replaces MetOceanHWMStats.
4. **Map shell**
   - AppState and view-models.
   - Unified station layers and selection.
   - Left and right panels, theming, settings.
5. **Charts and export**
   - Line rendering, decimation, crosshair and value readout.
   - Image/PDF export and data export (CSV/IMEDS/netCDF).
6. **Projects**
   - Model-vs-observed comparison and the HWM map/scatter/regression views.
   - JSON sessions.
7. **Release v5.0**
   - Reach feature parity with the README feature list, retire the legacy build, and
     publish release notes.

### Feature parity checklist (from v4 README)
- [ ] NOAA CO-OPS station data (all products incl. wind components, obs vs. predicted)
- [ ] USGS station data (instantaneous, daily, historic)
- [ ] NDBC archive data
- [ ] XTide predictions
- ~~CRMS database~~ (removed in v5, §6 decision 7)
- [ ] ADCIRC fort.61 ASCII (with station file) and netCDF (fort.61/62/71/72)
- [ ] DFlow-FM his files (incl. 3D variables)
- [ ] IMEDS read/write
- [ ] Generic netCDF read/write
- [ ] HWM comparison map + statistics + regression
- [ ] Vertical datum conversion (VDatum offsets)
- [ ] Session save/load
- [ ] Image/PDF and data export

### v5.0 extras (approved 2026-10-06; optional, never on the parity path)
See `docs/v5-extras.md` for costs and the cut order if parity slips.
- [ ] Quick stats in the Details panel (min, max, mean, count, peak timing)
- [ ] Station search by name or id, with fly-to
- [ ] Favorites and recent stations
- [ ] Observed-minus-predicted residual (surge)
- [ ] Extra CO-OPS scalar products (conductivity, salinity, visibility, air_gap,
      one_minute_water_level) and `--format json` in the CLI

---

## 6. Open decisions (owner: Zach)

Items marked **Decided** were resolved by the owner on 2026-10-06. The rest are still
open. Do not guess; ask before proceeding past the phase that needs them.

1. **Signing accounts. Decided: none exist yet.** Build the complete packaging
   pipeline with signing and notarization steps gated on CI secrets (skipped when
   absent). Unsigned artifacts do not block Phase 2.
2. **Linux. Decided: ship an AppImage** (linuxdeploy + Qt plugin).
3. **Default basemap. Decided: OpenFreeMap** (keyless OSM vector styles). Mapbox
   (user token) remains selectable in Settings; Esri was dropped (decision 111).
4. **v4 hotfixes.** Should bugs 1–3 in §1.2 be patched on the legacy v4 code for
   current users before v5 lands? **Decided: no v4 changes at all**, including the
   USGS endpoint shutdown on 2027-02-22. v4 is frozen.

### Provider decisions (2026-10-06; see `docs/provider-apis.md`)

5. **USGS API key:** optional, entered per user in Settings and stored with QtKeychain.
   The project ships no key.
6. **NOAA station list:** active stations only, from the CO-OPS metadata API.
   Retired stations are dropped.
7. **CRMS: Decided: removed as a feature in v5.** No supported CRMS API exists. The
   only per-station path is scripting the CIMS ASP.NET download form, which has no
   published contract (investigation in `docs/provider-apis.md`). There is no CRMS
   provider, no S3 netCDF, no `crms-to-netcdf` tool and no `ProcessCrmsDatabase`
   successor. Bugs 16 and 26 are retired with it. If CPRA publishes a real API,
   revisit; the recorded time-zone finding (CST, UTC-6 year-round) still applies.
8. **NDBC:** cover the current year using `realtime2` (45 days) plus the monthly files,
   in addition to the yearly historical files.
9. **XTide** — superseded by decision 31 (XTide dropped). Original text: upgrade to XTide 2.16, libtcd 2.2.7-r3 and the
   `harmonics-dwf-20251228-free` constants. Ship only the "free" harmonics file.
10. **Scope:** v4 feature parity is the baseline for v5.0. Cheap additions the new
    APIs make available may be proposed, but must not delay parity.

### Engineering decisions (2026-10-06)

11. **Process:** work lands as reviewed commits directly on `v5`, which is pushed to
    `origin` freely (never force-pushed; `master` is never touched). Phase 2 may run in
    parallel with the rest of Phase 1, because `core`/`io` do not depend on the GUI skeleton.
12. **Async:** `QFuture::then` + `QPromise` only. No QCoro.
13. **Units:** small hand-written strong types (`Length`, `Speed`, `Temperature`, ...),
    constexpr and dependency-free. No mp-units.
14. **Station-netCDF output:** CF-1.11 Discrete Sampling Geometries, `featureType =
    timeSeries`, specified in `docs/station-netcdf.md`. Readers still accept the legacy dialects.
15. **IMEDS write precision:** fixed, column-aligned precision (not shortest round-trip,
    not v4's format). Exact widths are pinned in the IMEDS writer tests.
16. **Dry model values:** `value <= -999` is dry. The rule is applied once at the reader
    boundary and becomes an explicit `WetDry`, never a number.
17. **HWM standard deviation:** fix math errors rather than preserve them. The error
    standard deviation is a sample estimate, so use divisor `n - 1`, and document the
    difference from v4.
18. **Datum shifts:** any-to-any through an MSL pivot. A missing offset is an error, never zero.
19. **App identity:** bundle id `io.github.zcobell.metoceanviewer`, display name
    `MetOceanViewer`. Sessions keep the `.mvs` extension; v5 writes JSON and detects
    JSON vs. legacy netCDF on open. **Superseded for sessions by decision 57:** v5
    sessions are `.movs`; `.mvs` is the legacy format, which v5 does not open.
20. **Hardening:** standard-library assertions (`_GLIBCXX_ASSERTIONS`, libc++ hardening,
    MSVC STL hardening) in all dev, sanitizer, coverage and CI builds. Shipped release
    builds do not use them for now.
21. **Extra gates:** libFuzzer fuzzing of every parser, the expanded clang-tidy set and a
    constexpr (`STATIC_REQUIRE`) test harness. UBSan float checks are not enabled.
22. **Coverage:** at least 90% line coverage for `core`/`io` and 80% overall.
23. **Station lists:** a normalized asset built by a `tools/` script from the provider
    APIs is committed as a snapshot. The app can refresh it at runtime in the background.
24. **Minimum platforms:** macOS 14 (arm64), Windows 10 22H2 / 11 (x64), and an AppImage
    built on Ubuntu 22.04 (glibc 2.35). **Amended 2026-10-07:** C++23 (GCC 14 /
    libstdc++) takes priority over the glibc floor; the AppImage may be built on a
    newer Ubuntu (e.g. 24.04, glibc 2.39) if 22.04 cannot carry the toolchain
    robustly. The resulting floor is recorded in `docs/packaging.md`.
    **Resolved 2026-10-07:** the floor stays glibc 2.35. The AppImage builds on
    Ubuntu 22.04 with GCC 14 (toolchain PPA) and carries its libstdc++/libgcc_s,
    used only when the host's are older (AppRun hook). Verified on bare 22.04,
    24.04 and Fedora.
25. **R² of a through-origin HWM fit:** uncentred (`1 − SSres/Σy²`), as R and statsmodels
    report for no-intercept models. It differs from v4's centred value.
26. **D-Flow FM:** no real `_his.nc` is available. Tests use synthetic fixtures built from
    the D-Flow FM documentation, to be checked against a real file when one turns up.
27. **CSV export:** long format, one row per sample (station id/name, ISO-8601 UTC time,
    quantity, value, units, datum).
28. **Vector components of model output (D-Flow FM, ADCIRC netCDF and ASCII):** what they
    are depends on the CRS the caller states for the file.
    (1) If it is geographic (a PROJ geographic 2D or 3D CRS, whatever the datum, not just
    EPSG:4326) the components are eastward and northward: `current_u`/`current_v` and
    `wind_u`/`wind_v`.
    (2) If it is projected they point along the grid's axes: they are generic quantities with
    CF's grid names `sea_water_x_velocity`, `sea_water_y_velocity`, `x_wind` and `y_wind`,
    paired with `VectorSeries::assume_components` (speed is the same), and the direction's
    label says "grid-relative".
    (3) Rotating grid-relative components by the meridian convergence is deferred.
    For ADCIRC netCDF the global `ics` is checked against the CRS (`crs_mismatch` warning);
    the ASCII reader takes the CRS of its station file.

29. **GPL-3.0 §6 corresponding source (decided 2026-10-07):** every GitHub Release
    carries a source archive: this repository at the tag plus the exact sources of
    the bundled third-party code (vcpkg ports at the pinned baseline, MapLibre
    Native Qt and its submodules at the pinned commit, Qt's source for the
    shipped version or the exact upstream URL and checksum where redistribution
    of a copy is impractical). Built by the package workflow.

30. **Foreign and legacy station netCDF files (decided after the WP10b review):**
    (1) *Quality flags.* The integer `ancillary_variables` of a foreign data variable are
    read as quality flags. A known scheme masks: IOOS QARTOD (flag 4 fail and 9 missing
    data become Missing; 3 suspect or of high interest is kept and counted in a warning),
    or any `flag_values` whose `flag_meanings` word contains "bad", "fail" or "missing"
    (and "suspect" for kept-and-counted). An unknown scheme is ignored with a warning.
    The counts are warnings (`flagged_samples_masked`, `suspect_samples_kept`,
    `quality_flags_ignored`).
    (2) *Datum.* A foreign data variable's datum is its `vertical_datum`, else its CF
    `geopotential_datum_name`, else the `geopotential_datum_name` of its grid mapping
    variable, when the text names a datum core knows (token, alias or long name:
    `North American Vertical Datum of 1988`). Any other text is no datum, with
    `datum_unknown`. Free-text attributes (`comment`) are never parsed for one.
    (3) *Out-of-order and repeated times* in a foreign or legacy file are normalized as
    IMEDS rows are (stable sort, the first of equal times kept) with the counted warnings
    `times_reordered`, `duplicate_times_dropped`, `conflicting_duplicate_times`
    (`core::normalizing_order`). v5 files keep the hard error `time_not_increasing`.
    (4) *Observed and predicted water level* share a CF standard name. A variable whose
    name or `long_name` has "predict", "tide", "astronomical" or "harmonic" in it is
    `water_level_prediction`, any other is `water_level`; the first of each wins, further
    ones are generic quantities with their own token and an `unknown_quantity` warning.
    (5) Kelvin is a core temperature unit, so `air_temperature` in K maps to the registry
    quantity. The station name of a foreign file is a text variable over the station
    dimension with the standard name `platform_name`, else one called `station_name`,
    else the `cf_role` variable's text. A missing, empty, NULL or masked station id is
    its decimal index with a warning (`station_id_substituted`); float ids stay
    `bad_encoding`. Positions are assumed WGS 84 when the grid mapping is not a geographic
    EPSG code, 3-D and profile variables are skipped, a legacy file whose stations
    disagree on units or datum is refused, as built.

31. **Tide predictions (decided 2026-10-08, supersedes decision 9 and the earlier
    form of this item):** v5 drops XTide. It has its own harmonic prediction engine
    in `core` (reference stations, and subordinate stations from published time and
    height offsets) and its own **published JSON harmonics format** with a written
    spec and a JSON Schema, so anyone can produce or consume it. `io` parses it
    with nlohmann/json (vcpkg); Qt's JSON classes are not used, because `io` is
    Qt-free and the CLI and builder read the file too. A `tools/` builder assembles a
    harmonics file from William Pringle's global compilation, NOAA CO-OPS (harmonic
    constants, datums, subordinate offsets via the metadata API), TICON-4 and
    similar sources. The owner uses the file the builder produces; it is **not
    bundled** in the packages, so no third-party data is redistributed by the
    project. The app reads any file in the format. Predictions are validated
    against NOAA CO-OPS. Research: `docs/research/tides-global-harmonics.md`.

### Phase 3 provider decisions (2026-10-09; see `docs/providers-design.md`)

32. **NGVD29 at CO-OPS stations: dropped.** v4 offered it from VDatum offsets in its
    embedded station CSV, applied client-side (`--vdatum`). The CO-OPS data API does
    not accept NGVD29, so v5 offers exactly the datums CO-OPS serves for the station
    (its `datums.json` names that the data API accepts) and shifts nothing client-side.
33. **USGS map layer:** a site is on the map when it has an instantaneous (`00011`)
    series of `00060` discharge, `00065` gage height, `62620` or `62619` estuary/ocean
    elevation. Ended series are included with their end date. Every other parameter of
    a site is offered once the site is selected.
34. **USGS daily values:** a daily value belongs to the site's local calendar day, not
    to an instant. In memory it is a `DailySeries` (days, samples, metadata, statistic),
    not a `TimeSeries`. Station netCDF stores it with a `time_basis` attribute and
    `cell_methods` (a minor version bump, specified in `docs/station-netcdf.md`). CSV
    writes them in a `date` column (`YYYY-MM-DD`) in place of decision 27's `time_utc`,
    which instantaneous files keep. IMEDS refuses daily data.
35. **USGS API key storage** (amends decision 5): QtKeychain wherever a backend exists.
    Where none does (Linux without a Secret Service), the key is stored in plain text
    in the app's local data directory, as v4 did.
36. **GUI start (decided 2026-10-15):** Phase 4 may start once Phase 3's provider
    track (P1–P10) is done, reviewed and green in CI. The tide track (H2–H9) continues
    in parallel with Phase 4; Phase 3 is closed (phase-end reviews) when both tracks
    are done. The GUI's tide features wait for H9 (the tides provider).
37. **USGS series: group by sublocation, stitch epochs (decided 2026-10-16).** USGS
    starts a new series id (an epoch) for the same parameter, statistic and
    sublocation and marks each one Primary; epochs may overlap. Series with the same
    parameter, statistic and sublocation form one logical series: all of its Primary
    epochs are fetched for the requested range and stitched in time, the later-begun
    epoch winning where they overlap (the current record). Different sublocations are
    separate choices in the picker, labelled with USGS's sublocation and
    web_description; the map and the default use the sublocation group whose data reach
    latest. (`docs/providers-design.md` §3.4, §4.9, §5.2.)
38. **NDBC station ids (decided 2026-10-16):** an NDBC id is `^[A-Z0-9]{4,7}$`
    after upper-casing, not five characters only. `activestations.xml` lists 36
    four-character shore stations (Marine METAR and C-MAN, such as `KATP`, `CWCI`;
    the 1970s files `eb01h1970.txt.gz` too) and 18 seven-digit ids (14 DART buoys, a
    Saildrone, three Great Lakes buoys such as `4403585`), and all are accepted.
    Letters and digits only, so an id is always safe in a path. A station of each
    provider is told apart by its provider, never by its id text (`8771013` can be
    a CO-OPS and an NDBC id). DART buoys are listed with the feeds NDBC serves for
    them (`docs/providers-design.md` §4.10).
39. **DART-only NDBC buoys are hidden (decided 2026-10-16).** A station listed with
    `dart="y"` and every other feed `"n"` is left out of the NDBC catalog
    (`station_skipped` `dart_only`): it serves tsunami heights only, which v5 does not
    read. The other feed flags are no filter: on the live `activestations.xml` of
    2026-10-16 14:55Z (1306 stations), 342 stations list every feed `"n"`, among them
    41002 and 42040, which serve standard met; 41 were DART-only. So a station whose
    every flag is `"n"` is kept (`docs/providers-design.md` §6.11).
40. **A CO-OPS 400 is read for its refusal (decided 2026-12-12).** Since 2026-12 both
    CO-OPS APIs send their refusals (bad station, range, datum, date or product; the
    metadata API's `errorMsg`) with HTTP 400 and the bodies they used to send with
    200. For the CO-OPS origins (data and metadata) a 400's body is read as a 200
    refusal's was: the user gets the refusal's class and words (`datum_unavailable`,
    `range_exceeded`, …), and `station_or_system` is still retried once. A 400 whose
    body is not a refusal envelope (the gateway's message, markup, plain text no
    rule matches, an envelope without a message, data, no data, a body that does
    not parse) stays `HttpError{400}`.
    Every other status, and a 400 from any other origin, is unchanged; the body caps
    are those of a 200 (`docs/providers-design.md` §4.3, §5.3, Q6 in §13.2).
41. **`stations build` writes with `-o FILE|-` (decided 2026-12-13),** as `convert`
    and `fetch` do, not with the `--out FILE` of the first design: one output
    spelling for every command (`docs/cli.md` §4).
42. **`fetch --units metric|english` (decided 2026-12-13).** Without it the output
    keeps the provider's units; in a run of several stations a later station whose
    unit differs from the first station's is converted to the first station's. With
    it every series is converted, through core's typed conversion, to the system's
    unit of its family: metric is the registry's canonical units (m, m/s, hPa, °C,
    m³/s); English is NOAA CO-OPS's `units=english` (ft, kt, mb, °F, nautical miles
    for visibility) and ft³/s. Conductivity, salinity, humidity, directions and
    periods have no English unit and stay as they are. A series that cannot be
    converted (no unit, a unit of another family, a daily statistic the conversion
    does not fit) is `unit_not_converted`: it fails the run (exit 1, nothing
    written); with `--partial` its station is dropped with a warning, like a failed
    station (exit 4 when another station has data, 1 when none has). Station netCDF
    always holds the canonical metric units, so `--units english` into it is a usage
    error (exit 2) (`docs/cli.md` §3, `docs/core-design.md` §2.14).
43. **`fetch --progress` is deferred to Phase 4 (decided 2026-12-13),** so that it
    shares the progress model the GUI builds; until then warnings and errors name
    each station.
44. **Station snapshots are committed gzipped (decided 2026-12-13).**
    `data/stations/{noaa_coops,usgs,ndbc}.json.gz` are compiled in as Qt resources and
    inflated at load with io's `gunzip`, capped at 16 MiB (`io::max_snapshot_bytes`,
    the same budget the package gate checks). The gate
    (`station_snapshots_not_empty`) checks the decompressed content: each snapshot
    reads, names its provider and lists a station. `tools/update_station_snapshot.sh`
    writes them with `gzip -n -9` (no name or time in the header), so with the same gzip
    the same catalog gives the same bytes. pre-commit
    treats `data/stations/` as recorded data (no codespell or whitespace fixers) and
    caps its files at 2 MB; every other file keeps the 1000 KB cap. The plain USGS
    catalog (7.2 MB) never enters the history (`docs/providers-design.md` §7.1).
45. **USGS series without a period of record are left out (decided 2026-12-13).** The
    catalog build drops a USGS series that has neither a first nor a last date
    (`series_skipped`, subject `no_period`, counted in the build's warnings); a site
    left with no series is dropped too (`station_skipped`, subject `no_series`). On
    2026-12-13 that was 1,139 series at 554 sites, and the ones queried served no data
    (`docs/providers-design.md` §7.1).
46. **The macOS floor is Xcode 16.4 (decided 2026-12-14).** With it, `views::zip`,
    `chunk_by`, `repeat`, `ranges::fold_left`, `contains` and `to` are used everywhere;
    `enumerate`, `adjacent`/`pairwise`, `slide`, `chunk`, `stride`, `zip_transform`,
    `join_with`, `cartesian_product`, `find_last`, `fold_left_first`,
    `contains_subrange`, `as_const`, `as_rvalue`, `ranges::starts_with`, `append_range`
    and the `ranges::iota` algorithm are not (libc++ 18 / GCC 14 gaps). CI pins Xcode
    16.4; `docs/core-design.md` §1.1 has the rules.
47. **`traverse` lives in core (decided 2026-12-14).** io's `detail::traverse` (map each
    element to `expected`, first error wins) moved to `core::traverse`
    (`mov/core/traverse.hpp`); there is no `traverse_` (for-each) variant.
48. **The packages ship `metocean-data` (decided 2026-12-14).** The DMG, the Windows
    installer and zip, and the AppImage carry the command-line tool beside the
    application, with the same Qt, libraries, compiled-in station snapshots and
    `proj.db`. In the AppImage the tool is a second entry point: AppRun starts it when
    the first argument is `metocean-data` or the AppImage is started through a link of
    that name. In the bundle it is `Contents/MacOS/metocean-data`, signed with the
    app. On Windows it is `bin\metocean-data.exe`; the installer does not put it on
    `PATH`, because `bin\` also holds Qt's DLLs. `docs/packaging.md` (The command-line
    tool) and `docs/cli.md` (Running it from a package) have the details.

### Phase 4 GUI decisions (2026-12-14)

Taken after the design-language mockups and the whole-application mockup (13 screens,
style A). The mockups are not in the repository.

49. **Design language: a house design system.** Qt Quick Controls Basic, styled
    entirely from one token singleton (color roles, type scale, 4/8 px grid, radii,
    elevation, motion), the same on every OS: floating cards over a full-bleed map.
    Chosen over Material 3 and Fluent 2. The app bundles **Inter** (UI text, tabular
    numerals for data) and **Material Symbols** (icons). Map controls sit at the window
    edge. Light or dark follows the system; an unknown scheme is light; the user's
    setting overrides.
50. **Left panel: two tabs, Data and Query,** switched by a rail on the window edge.
    Data holds the observation layers and the user's project layers with **Add data**;
    Query holds time range, product, datum, units and time zone. *Amended by decisions
    118 to 120:* the Query tab is gone; its fields are in Details and Settings.
51. **Model-to-gauge pairing snaps by location, as v4 does, improved.** v4
    (`usertimeseries.cpp`, `getUniqueStationList`) takes the *first* station within a
    hard-coded 0.00001° Euclidean distance in degrees. v5 takes the *nearest* station
    by geodesic distance in metres within a tolerance the user can change, shows the
    pairing distance, and lets the user change a pairing. Default tolerance and index
    structure are set in the Phase 4 design document. *Amended by decision 134:* the user's
    own observations go before a public gauge.
52. **No automatic datum shift for model output.** As in v4, the user shifts a model
    series manually.
53. **Comparison statistics: RMSE, R² and the field's standard skill measures.** The
    proposed set, fixed in the Phase 6 design document for the owner's review: mean
    error (bias), RMSE, R², Willmott index of agreement, Nash–Sutcliffe efficiency,
    scatter index, peak error and peak timing error. *Fixed by decision 130.*
54. **HWM error classes as in the code, configurable.** `core::ErrorClasses` (seven
    breaks, eight classes; `meters_default` and `feet_default`) stay the defaults; the
    user can edit the breaks.
55. **Add data adds silently** when every file is detected and nothing needs asking;
    the dialog opens only for missing input, warnings or errors.
56. **Project colors come from a fixed, validated palette by default;** the user can
    override a layer's color.
57. **Sessions are portable:** a session file embeds the data it shows, so it opens on
    another machine without the source files. The extension is `.movs`.
58. **The expanded chart is an in-window expansion** of the Details chart (as in the
    mockup), not a separate window.
59. **Several stations can be compared at once.** The design must stay clean and usable;
    it gets its own mockup before Phase 5.
60. **Tide predictions are a series on each gauge,** not a map layer of their own.
61. **Basemap follows the theme:** the light basemap in light mode, the dark one in dark
    mode; the user's choice overrides both. No offline basemap.
62. **Favorites and recent stations are per user** (settings), not per session.
63. **Shortcuts as mocked:** Ctrl K search, Ctrl O open session, Ctrl ⇧ O add data
    (Cmd on macOS).
64. **No marker clustering.** The MapLibre Qt plugin's QML source type does not forward
    the cluster options; stations are drawn without clusters.
65. **Frosted panels ship with an automatic rule** (opaque on software rendering, high
    contrast, or when a frame-time watchdog trips) and a "Translucent panels: Auto / On /
    Off" setting.
66. **Drags of non-file content are deferred** past parity (macOS Mail file promises,
    Outlook attachments); v4 never supported them. Dropped files on disk are supported.
67. **Charts stay on Qt Graphs (decided 2026-12-15; the line renderer amended by 128),** after a comparison
    with an own chart item, Qt Charts, QCustomPlot, Qwt, JKQtPlotter and KD Chart. Qt
    Graphs draws the lines and value axis from data decimated on our side (M4 per
    pixel column, refilled with `replace()`). Our overlays supply what it lacks or gets
    wrong in 6.11.3: date ticks and labels in the display time zone (its `DateTimeAxis`
    cannot anchor ticks and ignores `timeZone`), the grid (its translucent grid colors
    blend wrongly), the crosshair and readout, cursor-anchored zoom and pan, and the
    overview brush. The fallback, if Qt Graphs is too slow, replaces only the line
    renderer with an own scene-graph item; overlays and the chart model stay.
68. **Chart PDF export is vector,** drawn by a painter from the same chart model; PNG
    export renders the chart.
69. **Real-hardware chart check at the first native Phase 4 builds,** on each OS before
    Phase 5's chart work: five series of a year at 1-minute data, zooming. If the 95th
    percentile frame time exceeds about 33 ms on an integrated GPU, the line renderer
    is swapped (decision 67). **Verdict rule (decided 2026-12-15):** the chart is
    measured alone, without the map or panels. The judged workload draws realistic
    outages, with the line broken at each gap; a gap-free run is reported only for
    comparison. "About 33 ms" means p95 > 36.7 ms, judged only on a 60 Hz or 120 Hz
    display or a variable-refresh one. Any other refresh rate gives "unconfirmed",
    and so does a GPU whose type the driver does not report, unless the tester
    declares it.
70. **Station layers switch per station type (decided 2026-12-15).** Each provider's
    layer splits into types with their own switch in the Data tab (for example CO-OPS
    water level, meteorological and tide predictions; USGS stream gauges; NDBC buoys).
    Prediction stations without a gauge are their own type, **off by default**; this is
    where gauge-less tide predictions live (refines decision 60). The type holds only
    harmonic stations (about 1,020), which give full predictions; subordinate stations
    (high/low only) are left out. Air gap is its own CO-OPS type; NDBC splits into
    buoys (platform types buoy, tao, dart and usv; DART-only stations stay hidden,
    decision 39) and fixed stations (C-MAN `fixed`, `oilrig`, `other`). The CLI's `stations` listing includes every type and
    gains a `--type` filter.
71. **Pairing distance is spherical great-circle, default tolerance 100 m** (refines
    decision 51).
72. **QML is tested from a C++ harness** that turns the event loop only through
    `drive_until`; Qt Quick Test is not used, and the no-nested-event-loop rule has no
    exemption.
73. **Units, display time zone, pairing tolerance and HWM class breaks are per-user
    defaults that seed each new session;** a `.movs` session keeps its own values, so it
    looks the same on another machine. *Amended by decision 120* for units and zone: they
    are one user setting, not a default; whether a `.movs` carries them is a Phase 6
    question.
74. **Phase 4's Add data loads only the formats that need no input** (station netCDF in
    its three dialects, IMEDS) as simple project layers. ADCIRC ASCII, DFlow, generic
    netCDF and HWM files arrive with Phase 6.
75. **macOS also gets a native menu bar** with the brand-card menu's items.
76. **The update check is on from the first launch;** the first-run screen says so and
    links the setting.
77. **Qt-free presentation logic gets its own layer** between `fetch` and `app` (marker
    radius table, time-range presets, menu rows, the frosting and dark-mode rules), with
    the same coverage gate as core. Domain code (distance, spatial index, requests)
    stays in core, so design changes do not touch what the CLI links.
78. **Session snapshot/restore is designed in Phase 6** with the `.movs` format (decision
    57). Phase 4 keeps only the table of per-user and per-session values.
79. **The mockups and the de-risking report stay out of the repository;** the design
    document stands on its own text.
80. **House controls are built on Qt Quick Templates** (within decision 49); Basic is the
    fallback style for controls we do not restyle.
81. **Basemaps whose terms forbid a free GPL desktop app are dropped** (checked when each
    is implemented); OpenFreeMap stays the default.
82. **Loading progress is a simple count** ("3 of 5 requests"); fetch's progress
    reporting is unchanged.
83. **Dropped folders are refused with a message.**
84. **No per-favorite remembered query** before parity.
85. **GUI screenshot tests check targeted pixels** and save images for review; no
    whole-image golden comparison.
86. **The Storage setting covers the map tile cache only;** v5 keeps no observations on
    disk.
87. **The settings file is read synchronously once in `main()`,** before the window
    exists: the one allowed exception to "no blocking GUI-thread I/O". The final save
    at quit goes through the background writer.
88. **Multi-station compare is a compare tray (decided 2026-12-15, refines decision 59).**
    The user builds an explicit set of up to **6** stations, each with a fixed color and
    letter (A–F); Add is disabled past six, with the reason. One query serves the set;
    each station fetches, cancels and retries on its own. Series share an axis only when
    quantity, unit and datum all match; otherwise they stack on one time axis (no dual
    y-axes). The expanded chart has Overlay and Stacked (small multiples) views.
    Shift-click on the map adds a station; a plain click shows a candidate row in the
    compare panel and the comparison stays. Selection and Details stay single-station.
    There is **no set-wide datum switch** ("Use NAVD88"): each station keeps its own
    query's datum (decision 52). Remaining details (measures, mixed quantities, axis
    limit, palette overlap, undo, per-station exceptions, export, cross-station
    statistics) are settled in the Phase 5 design.
89. **The catalog refresh carries datums forward (decided 2026-12-16, GC).** A refresh
    fetches `datums.json` only for stations new to the catalog, stations without a
    table, and a rotating sixth of the rest; every other station keeps its current
    table. A station whose `datums.json` fails keeps its current table instead of
    failing the refresh; only a lost station list makes a refresh incomplete.
    `stations build` keeps the full sweep for release snapshots.
90. **Area fetches take `--type` (decided 2026-12-16, GC).** `fetch --bbox` and
    `fetch --near` accept the same `--type` filter as `stations list`. Without it,
    every station is a candidate, and the "not offered" warning is split by station
    type.
91. **Every catalog station serves something v5 offers (decided 2026-12-16, GC).** One
    rule drops a station with no station type (for example, no active sensor and only
    subordinate high/low predictions), whichever list it came from; the drop is counted
    in the build log. `--type` defaults to all of the provider's types.
92. **A USGS site is current when one of its series has data within 30 days (decided
    2026-12-16, GV).** A series is current when it has no last day, or a last day at most
    30 days before the day the catalog was generated; a site with no current series is
    drawn dimmed on the map. The rule lives in `core` beside `station_types`, so the CLI
    can use it.
93. **Bundled fonts keep their own licenses (decided 2026-12-16, G3b).** Inter (SIL OFL
    1.1) and the Material Symbols subset (Apache-2.0) are compiled into the GPL-3.0-or-later
    executable as separate works aggregated with it. `docs/packaging.md` and the notices
    say so in one sentence; the project's license terms are unchanged.
94. **The plain-text secret fallback is for a missing keychain only (decided 2026-12-17,
    W-K).** Decision 35's owner-only file is used only when no keychain backend exists:
    QtKeychain's `NoBackendAvailable` or `NotImplemented`, or on Linux the failure to reach
    a Secret Service at all, and never once the keychain has answered in this process. Any
    other keychain error (QtKeychain's catch-all `OtherError` on macOS and Windows, a D-Bus
    timeout, a dismissed prompt) saves nothing and reports the failure; the user can retry.
95. **A USGS key that arrives after the startup bound is applied (decided 2026-12-17, W-K).**
    Startup waits at most 5 s for the keychain, then goes on without the key. If the keychain
    answers later in the session, later USGS requests use the key.
96. **The A2 colors move only as far as the contrast test needs (decided 2026-12-17, G3a).**
    The approved mockup's colors that fail gui-design §6.1's contrast test keep their hue and
    have their OKLab lightness adjusted until the test passes; the table in §6.1 is accepted
    as it stands. The dark theme's `accent` is darkened (`#2676d8`) and keeps white text on
    it, rather than keeping A2's `#4c9aff` with dark text.
97. **A control's own boundary meets 3:1 (decided 2026-12-17, G4a).** The outline of an
    unchecked check box, an off switch and an unselected chip is darkened until it reaches
    3:1 against the surface behind it (WCAG SC 1.4.11), and the contrast test checks it.
    Dividers and card borders keep A2's lighter outline.
98. **The tile cache is 64 to 2047 MiB, 1024 MiB by default (decided 2026-12-18, G7a).**
    The MapLibre Qt plugin reads `cache.size` as a 32-bit int, so the setting offers only
    what it can use instead of clamping silently.
99. **Marker glyphs show from zoom 9 (decided 2026-12-18, G7a).** At zoom 8 and below a
    marker is a plain colored circle; it is too small to hold the glyph.
100. **The minimum window is 960 × 600 (decided 2026-12-18, G9).** A toast never sets it:
     a toast is capped at the shell's width less its margins and its body wraps.
101. **Help is a menu (decided 2026-12-18, G9):** "Show welcome card" (the first-run card
     again, still dismissed), "Keyboard shortcuts" (a list built from the shell's commands)
     and "Documentation" (opens the user documentation in the browser).
102. **The macOS menu bar shows each item's key equivalent (decided 2026-12-18, G9),** as
     native Mac apps do; each key is still handled in one place.
103. **Settings › Map's Clear empties the tile cache at once (decided 2026-12-19, G12
     follow-up),** not at the next start: it is more intuitive. It goes through MapLibre's own
     `DatabaseFileSource::clearAmbientCache()` on the running map's cache database (the Qt
     Location plugin exposes no clear), reports when done, and replaces the startup step.
104. **The side panel is a drawer attached to its rail tab (decided 2026-12-19, G9
     follow-up).** It grows out of the rail as one surface with the active tab joined to it;
     a click on the active tab, the close button or Esc closes it, another tab swaps its
     content; it does not open on hover. Open or closed is remembered (`state/`), and after
     the first run it starts closed, so the map gets the space by default. *Refined by
     decision 146:* how the tab is joined, and the panel's height.
105. **More gauge networks will be added later (decided 2026-12-19).** None is scheduled; the
     candidates and their APIs, licences and caveats are in `docs/research/gauge-networks.md`
     (NWPS, ECCC, UK EA, PEGELONLINE, Hub'Eau, Kartverket, OPW, NZ Hilltop and others). Design
     for an open set of providers now: a new network should be a new provider plus table rows,
     not edits scattered through the code. In review, treat a hard-coded provider list or a
     per-provider switch outside one table as a finding. Known places as of this date, all
     fixed by 2026-12-21:
     - the provider-colour and provider-glyph switches in `ProviderRow.qml`,
       `DetailsFrame.qml` and `SearchPanel.qml` (gui-design §11 items 7, 17): fixed in G13,
       `Tokens.sourceStyles`;
     - the search panel's hand-written provider menu and `indexes_of`, and the in-band
       "0 = all" filter index (§11 item 18): fixed in G13, `view::SearchScope`;
     - the per-provider layers in `StationMapStyle.qml` and the layer-to-payload mapping held
       twice (§11 G7b item 5): the style is made from `view`'s tables and its ids derived
       (gui-design §5.2, "From the tables");
     - `FetchProviders{coops, usgs, ndbc}` and the `RawSeries` variant (§4.3): derived from
       `providers::DataProviders`, with one visitation point (`provider_for`).

     The lists are written once: `io::CatalogProviders` and `providers::DataProviders`
     (`core::TypeList`); `view`'s variants (`StationRef`, `SavedStation`), app's tuples and
     every loop over the catalog providers derive from the first, `RawSeries` and the fetch's
     provider references from the second. What a new network still edits, besides its own
     provider code and the table rows (`network_table`, `catalog_layer_table`,
     `station_type_views`, `Tokens.sourceStyles`, core's type and source tables), is the
     checklist in `docs/adding-a-network.md`.
     Some networks are worldwide and use other datums, units and time zones, keep only weeks of
     real-time history, need per-user keys, or overlap existing networks (NWPS and USGS);
     provider-neutral types should not assume otherwise.
106. **Buttons take the focus on a click on every platform, macOS included (decided
     2026-12-21).** Qt gives Quick buttons `Qt.TabFocus` on macOS, as native Mac buttons
     behave; the house controls (Button, IconButton, Toggle, Chip, CheckBox) set
     `focusPolicy: Qt.StrongFocus` instead, so the control checklist (gui-design §6.4) and
     `FocusReturn` hold the same on every platform.
107. **The file chooser is Qt's `QtQuick.Dialogs` FileDialog (decided 2026-12-21, G13).**
     Native on macOS and Windows, Qt's own fallback on Linux; no house file browser.
108. **Project stations are rings in the project's color, drawn over the catalog markers
     (decided 2026-12-21, G13),** so a user's own stations are never hidden under the
     catalogs.
109. **Search has a "Projects" chip (decided 2026-12-21, G13).** It filters to project
     stations; "All" includes them too. Projects are one more source in the chip table
     (decision 105), not a special case of "All".
110. **A slow silent add shows progress in a toast (decided 2026-12-21, G13).** After about
     a second, a toast shows "Reading N files…" with progress and Cancel; it becomes the
     done toast of decision 55.
111. **No Esri basemap (decided 2026-12-21).** Esri's basemap service needs a per-user ArcGIS
     key; the owner chose to drop it rather than ask users for a second key. The basemaps
     are OpenFreeMap (default, keyless) and Mapbox (the user's own token, if its terms allow
     a free GPL desktop app; decision 81). G7d builds Mapbox only.
112. **Provisional calls (decided 2026-12-21).** When a package meets a question only the
     owner can answer while the owner is away, the main session picks the most conservative
     option, records it here marked "provisional, owner to confirm", and continues.
113. **The Data tab's networks are a country › network › type tree (decided 2026-12-22,
     G17).** Every network, and every country, collapses, so more networks fit later
     (decision 105). A network's country is that of the agency that runs it; a
     multi-country or global network sits under International. The country level shows
     only once a second country's network is installed; until then the tree is network ›
     type. Countries go the locale's country first, then A–Z by English name, then
     International; rows never reorder at run time. On the first run, and only then,
     the locale's country's networks alone are on (decision 122). The open groups are remembered per user
     (`state/networkGroups`). Network colors may repeat across countries but stay
     distinct within one. A filter over country, network and type names and a Collapse
     all button head the list. Projects moves above Observation networks. The design is
     mockup option A of the G17 design note (outside the repository, decision 79);
     `docs/gui-design.md` §6.6 states it. **Amended 2027-01-01 (owner):** the top level is
     the region in place of the country: North America, Europe, Australia and New Zealand,
     Japan, International. What is said above of countries holds for regions; within the
     home region the home country comes first. A network's row names its country where the
     region has several, and the filter finds it.
115. **A new provider is a minor file-format change (decided 2026-12-22).** Adding a network
     to the station catalog, series JSON or station netCDF bumps the format's minor, not its
     major, so no network needs a format 2.0 or a migration. A reader skips what it does not
     know instead of failing: a station netCDF `station_provider` token leaves that station
     without a source (`unknown_provider` warning); in a newer-minor catalog an unknown
     provider's block is ignored and counted; a catalog file of an unknown network is the
     named FormatError `unknown_provider` (the app never opens one: it opens each network's
     catalog by its own name); series JSON consumers read an unknown `provider` as absent.
     Station-catalog §9, series-JSON §7, station-netCDF §13.
116. **Station-type tokens are network-qualified (decided 2026-12-22).** A type's token is
     its network's token, `.`, and its name: `noaa_coops.water_level`, `noaa_coops.met`,
     `noaa_coops.air_gap`, `noaa_coops.predictions`, `usgs.stream`, `ndbc.buoy`,
     `ndbc.fixed`, so two networks may each have a `water_level`. The tokens are the map's
     GeoJSON property names, `StationLayers.shownTypes` and what session files will store.
     The CLI's `--type` takes a token or, for the provider given, a bare name. No settings
     key stored the old tokens, so nothing is migrated. Core-design §2 (station types),
     gui-design §5.2, CLI §4.
117. **A Mapbox start uses the stored token at once (decided 2026-12-22, G7d).** With a
     stored token, the Mapbox map is made at once and the token is checked with Mapbox
     meanwhile. If Mapbox cannot be reached (no HTTP answer), the map shows OpenFreeMap,
     whose tiles are cached on disk, with a toast, and asks Mapbox again later (a backoff
     from 30 s to 10 minutes, and when the network comes back), switching back when it
     answers. A genuine refusal (Mapbox's own 401 or 403) falls back to OpenFreeMap with
     its toast. Trade-offs in docs/gui-design.md §5.1.
     - G7d's provisional calls, owner to confirm (decision 112):
       - G7d-1. Product Terms 1.13 (no combining a Service Offering with open-source
         software so that it falls under that license) is read as satisfied: Mapbox's
         content and services do not become GPL by being fetched with the user's token.
       - G7d-2. A "Licensed Application" must be "owned or controlled by Customer"
         (3.31). The user controls their own installation, so for that user it is their
         Licensed Application.
       - G7d-3. Station layers over a Mapbox map are allowed: Studio styles are for use on
         a "Mapbox Map" (2.11), and 3.36 counts any map that includes Mapbox content as
         one.
       - G7d-4. The styles are `light-v10` and `dark-v10`, the v10 styles MapLibre
         Native's Mapbox configuration lists; v11 uses features MapLibre may not render.
         Neither has been rendered here: no token was available.
       - G7d-5. The logo SVG comes from mapbox-gl-js v1.13.3 (BSD-3-Clause; the mark is a
         Mapbox trademark, used as its attribution requires), shipped as
         `src/ui/qml/images/mapbox-logo.svg`, its license in `packaging/licenses/mapbox/`.
       - G7d-6. Mapbox's tiles are kept in memory only, for the session
         (`maplibre.cache.memory`); a session longer than 30 days could still hold a tile
         past the terms' limit.
       - G7d-7. The token is checked with Mapbox at each start (in parallel, decision 117)
         and at each Save: one Styles API request on the user's account each time.
       - G7d-8. `ui::MapboxProbe` uses its own `QNetworkAccessManager`, in ui, outside
         `providers::Network` (the exception is recorded in docs/providers-design.md
         §2.1), as the map's own requests are.
118. **The Details bar: Parameter, Datum and Range in Details (decided 2026-12-22, G18;
     mockups params-A and time-A).** Users could not tell how to pick another parameter at a
     station with many, nor how to pick a time range. Three fields are pinned under the
     Details header, kept when a fetch fails:
     - **Parameter** opens a filterable, grouped menu. Groups come from a per-provider
       `view` table: CO-OPS water level, meteorological, oceanographic; NDBC wind, waves,
       air, water; USGS a table of our own (the Water Data API's series metadata carry no
       group, and its `parameter_group_code` groups water-quality codes for reports). Each
       row shows its code, unit and sublocation (D37). USGS series with no value in 30 days
       (D92) go last, hidden behind a "Show N more: No data in 30 days" row.
       The CO-OPS water level rows read "Water level" (observed against predicted, 6 min),
       "Water level, hourly", "Observed only, 6 min", "Observed only, hourly", "Observed only,
       1 min", "Predicted only, 6 min", "Predicted only, hourly" and "Air gap" (labels
       approved by the owner 2026-12-23).
     - **Datum** is CO-OPS only; NDBC and project stations have none.
     - **Range** opens a popover (decision 119).
     One parameter at a time in Details. A project station's file shows every series, so its
     Parameter and Range are off, with the reason.
119. **The range is the fetch window (decided 2026-12-22, G18).** Presets: last 24 hours,
     3 days, 5 days and 30 days, each showing the span it covers, applied on a click. Custom:
     From and To, typed or picked on a month calendar built on `QtQuick.Templates`, fetched
     only with an explicit "Fetch range", which also fetches the same range again after a
     failure. Days after today are off (unless the parameter includes predictions,
     decision 121); days before what the provider keeps are off with the
     reason, from a per-provider history-limit table beside D105's (`view::history_table`).
     The same limits hold for typed dates: one outside them is refused with the reason, not
     moved. The range carries over to the next station; if it starts before that station's
     data, the bar says why. The field shows a Custom range's days only, at most 212 px wide;
     its times, years and zone are in the tooltip and the accessible name. Chart zoom and pan
     never fetch; the "Showing … · Reset" pill is Phase 5's.
120. **No Query tab; units and zone are one setting (decided 2026-12-22, G18).** Units and
     display zone live in Settings › Units & time, applied at once and remembered: one
     setting, no default-versus-session split. A quick menu on the Details chart's units
     line ("m above MLLW") switches metric or English and the zone (the system's, UTC, the
     named one set last) and edits the same setting; "All time zones…" opens Settings there. The rail
     keeps one tab, Data, which opens and closes the side panel. `app::Query` keeps what is
     asked (`view::RequestState`), its menus sectioned list models (`MenuListModel`);
     `app::DisplaySetting` owns the units and zone (gui-design §4.7).
121. **A range may go past today with predictions (decided 2026-12-23, owner; amends 119).**
     When the chosen CO-OPS parameter includes predictions ("Water level", "Water level,
     hourly", "Predicted only, 6 min", "Predicted only, hourly"), a range may end after
     today or lie wholly after it: observations up to now, predictions to the end, and no
     error for the observations that do not exist yet. Every other parameter and network
     stops at today, with the reason; a range carried to one is kept, and the bar says "No
     data after today". The rule belongs to the parameter (`view::includes_predictions`,
     through `view::day_limits`), not the network. Predictions stop two years after today
     (`view::prediction_reach`), so that a mistyped year does not send hundreds of requests.
     That limit is ours: NOAA's API documentation limits a predictions request's length (a
     year, which the fetch splits at), not how far ahead it reaches (provider-apis §2.2).
122. **The networks and types switched on are remembered (decided 2026-12-23, G17).** Which
     station types the Data tab shows is remembered per user between starts
     (`state/networkTypes`), by the types' tokens (decision 116). The defaults, and
     decision 113's rule that only the home country's networks are on, apply on the first
     run only. The switch of every type is saved, on or off, so a type or network a later
     version adds is known for new: it starts as on a first run, so one abroad stays off
     (amended 2027-01-01). Tokens this version does not know are kept. A session file
     (decision 73) will still carry the shown types and override these when it is opened.
     `docs/gui-design.md` §4.10, §6.6.

123. **Qt Graphs' size is accepted (decided 2026-12-23, owner; amended by 128).** About 16.5 MB of new
     libraries on Linux, plus its QML. Qt Graphs stays; an own line renderer (C-R in
     chart-design §9) is only the fallback if GH1 fails.
124. **Phase 5's open questions are decided as recommended (decided 2026-12-23, owner).**
     `docs/chart-design.md` §11.1 lists them. The owner answered three singly: a line breaks
     at three or more missing readings, the map buttons move left of the card in short
     windows, and Ctrl/Cmd with the wheel, or a pinch, zooms the chart.
125. **The chart's drawings are approved (decided 2026-12-23, owner),** with the choices N1
     to N7 they add (`docs/chart-design.md` §11.3).
126. **The offline tide track waits (decided 2026-12-23, owner)** until after the owner's
     first full end-to-end test. NOAA's online predictions cover tides until then.
127. **A reading marked missing breaks the line by the station's usual reporting interval
     (decided 2026-12-24, owner; amends 124):** judged by that interval, with a minimum number
     of readings. NDBC buoys report waves every 30 minutes in 10-minute rows, which the strict
     rule drew as dots. A line now breaks across Missing readings where the step between the
     values is longer than the interval, by more than a quarter. The numbers are ours: the
     usual interval is the median step of the series, from 10 steps on, and another interval
     counts where 12 steps in a row hold it (`docs/chart-design.md` §5.1).
     The readout follows the line: where it is unbroken it shows the nearest value with that
     value's time ("1.25 m at 12:40"), and "Missing" only where it is broken. The outages
     that are drawn through read this way too.
128. **The chart's lines are drawn by a stock Qt Quick `Shape`, not Qt Graphs (decided
     2026-12-24, owner; amends 67 and 123).** Its geometry renderer draws them with bevel
     joins, into a layer of the chart's own with four samples a pixel, so the map's window is not
     multisampled. Qt Graphs triangulates every line on the CPU in each frame of a pan. A pan took
     the GUI thread 34 to 72 ms with six series of ordinary data, now 4 to 13 ms; 305 ms with 720
     lines (outages), now 7.5 ms; 7.5 ms on the Details card, now 1.2 ms. These are medians of two
     runs on one busy host without a GPU (`docs/chart-design.md` §2.3). GH1 (69) stays the owner's
     judgement on their Mac, now of the `Shape`; an own scene-graph item is the fallback if it
     fails. Qt Graphs, Quick3D and ShaderTools leave the build and the packages, about 16 MB of
     libraries on Linux.
129. **Closing the app while an export is being written asks first (decided 2026-12-24, owner):**
     "An export is still being saved. Quit anyway?", with "Keep saving" (the default, and Escape)
     and "Quit". Every way to quit asks; Quit cancels the export, and the old file stays as it was.
     The end of the session (log out, shutdown) is not held up: there the export is cancelled.
     *Amended for unsaved work (decided 2027-01-01, owner):* with changes that are not saved, or
     files still being added, a log out or a shutdown is held up and asks as Quit does. An export
     alone still does not hold it up. Where the question is shown, the export is cancelled only
     once the user has chosen to go.
     *Provisional (main session; the owner is to confirm):* an export that ends well, with
     nothing to add, while the question is open lets the app quit, as the user asked. One that
     fails, or is saved with a remark in its toast (a station left out, a converted unit, a disk
     that did not confirm; always for IMEDS, which holds no station ids), closes the question, and
     the app stays open with the toast (`docs/chart-design.md` §6.4). On macOS a quit whose reason
     the app does not know asks, rather than cancel the export.
130. **The measures of model against gauge (decided 2026-12-25, owner; fixes 53).** Always shown:
     the count of matched times, bias, RMSE, R², and the peak's difference in height and time.
     One click away: Willmott, Nash–Sutcliffe and the scatter index (waves and speeds only).
     Where the gauge stopped in the storm, the peak reads "not observed"
     (`docs/phase6-design.md` §3.2, §3.3).
131. **The model is interpolated linearly to the gauge's times (decided 2026-12-25, owner),**
     between values at most one hour apart (`docs/phase6-design.md` §3.2).
132. **A model's vertical datum is asked for when its file is added (decided 2026-12-25,
     owner).** "Not stated" is allowed; without a datum there are no statistics. The last
     answer is filled in (`docs/phase6-design.md` §2.1).
133. **A gauge is shown on the model's datum by itself (decided 2026-12-25, owner)** where it
     offers that datum, never against a datum the user chose (`docs/phase6-design.md` §3.4).
134. **The user's own observation file goes before a public gauge in pairing (decided
     2026-12-25, owner; amends 51).** The pair can be changed by hand
     (`docs/phase6-design.md` §3.4).
135. **USGS heights above a gauge's own zero are drawn beside the model, without statistics,
     in v5.0 (decided 2026-12-25, owner)** (`docs/phase6-design.md` §3.4).
136. **"Compare all stations" is in v5.0 (decided 2026-12-25, owner),** built last and the
     first to be dropped (`docs/phase6-design.md` §3.6).
137. **The HWM regression goes through zero first (decided 2026-12-25, owner),** in the
     application and the command line, with a switch (`docs/phase6-design.md` §4.1).
138. **The HWM band lies around the average error (decided 2026-12-25, owner).** It is on at
     first, with 2 standard deviations (`docs/phase6-design.md` §4.1).
139. **A session holds the downloaded gauge data of the stations shown when it is saved
     (decided 2026-12-25, owner)** (`docs/phase6-design.md` §5, §6.2).
140. **Opening a session changes neither units nor time zone (decided 2026-12-25, owner);** the
     file records them (`docs/phase6-design.md` §6.2).
141. **The application asks before unsaved work is lost (decided 2026-12-25, owner),** at New,
     Open and Quit, and only when there are added files or compared stations. A moved map does
     not count (`docs/phase6-design.md` §6.1).
142. **D-Flow FM and Delft3D wait for a real file (decided 2026-12-25, owner).** The D-Flow reader
     in `src/io` stays as it is, and Add data does not offer such files in Phase 6. The sources of
     ADCIRC and Cocoa serve to check the formats of the model files that it does offer
     (`docs/phase6-design.md` §1).
143. **Phase 6's drawings are approved (decided 2026-12-25, owner).** In Details the model
     comparison stands above the chart, in the place of the tiles; the others are as drawn
     (`docs/phase6-design.md` §3.1, §9).
144. **A chart's lines draw in from left to right (decided 2026-12-26, owner; amended by 147).**
     When a chart's data is new (a station's first display, a new parameter or range, Retry, a
     compare member's first line) its lines are revealed from the left over
     `Tokens.durationLong` with `Tokens.easing`, and the card grows to the chart's height instead
     of jumping. A pan, a zoom, a resize, a theme or units change of data already shown, another
     datum, and a refresh that appends points stay instant; images and exports never animate
     (`docs/chart-design.md` §7). Decisions 130 to 143 are on the branch `phase6-design` until
     Phase 6 starts. Dec 27: the owner found 300 ms too fast on a real screen; 800 ms, for them
     to judge.
145. **A click on empty map clears the selection (decided 2026-12-26, owner; overrules
     `docs/gui-design.md` §5.5's "a tap on empty map keeps the selection").** The owner, on
     their Mac: only Details' close button closed it. A tap where the pick hits no station
     (rings, labels and project stations are hits) closes Details as Close does: the focus goes
     where Close sends it, a running fetch is cancelled. A drag or a pan is no tap; a Shift tap
     there does nothing; Compare mode stays open; a press that closes an open popover or menu
     does only that (`OpenPopups`).
146. **The open Data panel is a joined tab (decided 2026-12-26, owner; refines 104).** Rail and
     panel stay one card. While the panel is open the rail's column is a step darker
     (`Tokens.railStrip`, dark #15181d), and the open tab is cut from the panel's own surface and
     runs into it, with no tint and no line between them. A closed tab is a plain button. The
     panel runs the full height of the window while open, with Add data pinned at its foot. An
     eye says its state by its glyph alone: filled for all, outline for some, struck for none.
     A popup stands `Tokens.space1` from the control that opens it
     (`docs/gui-design.md` §6.6).
147. **Motion only where it says something (decided 2026-12-26, owner; amends 144).** An
     animation shows where something came from, what is new, or keeps one thing in sight while it
     changes; whatever does none of these is instant. In the owner's words: "so we don't appear
     to have animations for animations sake", and "that goes for all animations". Typing, arrow
     keys, hover, the crosshair and the tree's rows are always instant. Leaving is quicker than
     arriving, input works from the first frame, and a second click turns a motion round from
     where it is. `docs/gui-design.md` §6.7 has the list; nothing outside it moves. Another datum
     is instant (the observations are the same); the Compare card's measure, Chart or Table, and
     Overlay or Stacked fade from the old view in 120 ms. Settings › Appearance has "Reduce
     motion", off at first: on, nothing moves. Nothing moves on a software renderer either. Dec 27:
     the owner found 300 ms too fast on a real screen; 800 ms, for them to judge.
148. **Mapbox's other styles.** Mapbox's Streets, Outdoors, Satellite and Satellite Streets
     styles are offered beside the light and dark ones (the owner asked, 2026-12-27). Which styles
     and their names are provisional, owner to confirm. So are the light theme's marks over
     satellite imagery in both themes, and "Map style" for the button on the map and in Settings.
     `docs/gui-design.md` §5.1, §5.2 and §5.6.
149. **OpenFreeMap's maps are named by their look (decided 2026-12-27).** The pickers say Light,
     Dark and Color for OpenFreeMap's Positron, Dark and Liberty. The settings file keeps
     `positron` and `liberty`.
150. **A session starts at the last 3 days (decided 2026-12-27),** no longer the last 24 hours.
     The presets are the same, and Compare still takes the range over from Details.
151. **CO-OPS water levels start at MSL (decided 2026-12-27),** not MLLW, because modelers
     compare with it. Every tidal station of the bundled list that started at MLLW offers MSL
     (1,260 of them); Great Lakes gauges still start at IGLD85. The command line still has no
     default datum.
152. **One button clears the comparison, with Undo (decided 2026-12-27, owner).** From two
     stations on, the Compare card's header has "Remove all" (`playlist_remove`) where Details has
     its star. It takes every station out at once and asks nothing. The emptied card says "5
     stations removed from compare" and has Undo, which brings back the stations in their slots,
     their parameters and datums, their lines shown or hidden, and the range as it was asked for.
     Undo is there until a station is added, also when the card was closed and opened again. The
     cross of one station still has no Undo (Q10). With it, a key held on a `Button` or an
     `IconButton` presses it once, so that an Enter held on "Remove all" does not run into Undo.
     `docs/chart-design.md` §6.3 and §7.3.
153. **A picked CO-OPS datum is kept from station to station (decided 2026-12-27),** until the
     application closes, as the range is. A station that does not serve it starts at its default.
     Stations that join the comparison start at it too.
154. **Stations on top of each other: a trial, for the owner to decide.** Two versions are built.
     *List:* a click selects the topmost station, whose label says how many more lie there ("+2");
     a second click, or a click on the label, lists them all. *Fly-out:* the same clicks fan the
     stations out round their point. Settings › Map has the choice, headed "Trial", and another
     one: open on the second click or on the first, which then selects nothing. Both last until the
     application closes and are in no settings file. The losing version and the choices then go
     (`OverlapTrial` is their one place). Still to be approved, each in a commit of its own: "Also
     here" in Details, and the selected station's marker drawn on top. `docs/gui-design.md` §5.3
     and §5.5.
     *2026-12-29, owner: both versions stay for now.* Undecided is also whether the choice stays
     as a setting of its own. *Ended by decision 161.*
155. **A layer's time shift is typed in seconds, minutes, hours or days (decided 2026-12-29,
     owner).** Hours are the default. It is shown in the largest unit that gives a whole number.
156. **A project layer's line style is the user's (decided 2026-12-29, owner):** solid, long dashes
     or dotted, beside Color in the layer's menu. The short dash stays the predicted tide's. A
     line too dense for its pattern is drawn solid, as a predicted one is. Marker shapes are not a
     choice: a shape says what a station is.
157. **A gauge on a datum of the run goes before a nearer one without (decided 2026-12-29,
     owner),** among the gauges within the tolerance and in the same step of the pairing rule
     (`docs/phase6-design.md` §3.4). Without a common datum there are no statistics (D135).
158. **Details and Compare have a Refresh button (decided 2026-12-29, owner),** which fetches again
     what is shown. A reopened session shows its saved answers, and needs it.
159. **A reopened session keeps the picked CO-OPS datum (decided 2026-12-29, owner)** for the
     stations chosen next, as D153 does while the application runs.
160. **A tide-only run may be compared with NOAA's predicted tide (decided 2026-12-29, owner),** as
     a choice: the measured water level stays the first. Such a run has no surge, and against a
     measurement the weather counts as its error. Only where CO-OPS predicts the station's tide,
     and in the run's datum as D133 has it.
161. **Stations on top of each other open the list (decided 2026-12-29, owner; ends the trial of
     154).** The fly-out, `OverlapTrial` and the "Trial" settings go. As before, the first click
     selects the topmost station, and a second click, or a click on the label's "+2", lists them
     all. "Also here" in Details and the selected station's marker on top stay.
162. **Mapbox Satellite is one map style with a "Labels" checkbox (decided 2026-12-29, owner;
     amends 148),** though Mapbox has a style for each. The checkbox is remembered while another
     style is shown. The map's own menu of styles stays open on a pick, whatever the style, so that
     one can look at them in turn and tick "Labels" on the way; a press outside it, Esc or its
     button closes it. The application's other menus still close on a pick.
163. **The map's buttons stand at the bottom left for good (decided 2026-12-29, owner; amends 124
     and 146).** One card under the Data tab holds Map style, Reset view and the zoom buttons. It
     does not move or hide when a station is selected, when Details grows, or when Data opens or
     closes: the open Data panel leaves the strip below its tab free for them, and nothing of the
     panel covers them. The scale bar goes to the bottom right, beside the attribution.
164. **The Data panel has no strip (decided 2026-12-29, owner; amends 50, 104, 146 and 163).** The
     strip was for switching between two tabs, and 120 left it one. The Data card unfolds into the
     panel, its icon and name become the panel's header, and the open panel is 64 px narrower. The
     map's buttons of 163 are a row at the bottom left, and the panel ends above them, so that
     they still never move, hide or lie under anything when Data or Details opens. A second click
     on the header's icon and name closes the panel, as on the card. Add data stays pinned at the
     panel's foot.
165. **The packages are not signed (decided 2026-12-29, owner; replaces the signing of 1 and §4).**
     No Apple Developer or Azure account. Release notes, README and the DMG's window tell users how
     to open the application the first time (`docs/release-plan.md` §4).
166. **Windows gets one installer, into the user's own space (decided 2026-12-29, owner; amends
     §4).** It installs under the user's `AppData\Local\Programs`, never asks for administrator
     rights, and offers no choice of installing for all users. The portable zip goes.
167. **The application says nothing of a high-water mark's datum (decided 2026-12-29, owner).** The
     modeled and the observed height of one file are always on the same datum, and seeing to that is
     the user's part. No question in Add data, and no "datum not stated" on the layer, the card, the
     plot or an export.
168. **Short guides stay in the repository (decided 2026-12-29, owner).** The command line, the file
     formats and their schemas, building, packaging, and adding a network, each shortened, beside the
     README. Every plan, design, research note and decision goes before the merge into `master`
     (`docs/release-plan.md` §7).
169. **A file of the user's own that has nothing for the run's time does not hold the pair (decided
     2026-12-30, owner; amends 134).** The nearest station of the user's own files is still taken
     first. If its data lie outside the run's time, the next nearest candidate is tried, as with a
     network's gauge. A partner that the user chose by hand stays, and the panel says why nothing
     is drawn.
170. **The disk image's window tells how to open the application the first time (decided 2026-12-30,
     owner).** "macOS blocks the first start. Open it once, then: System Settings › Privacy &
     Security › Open Anyway", as outlines in the background picture.
171. **Two water levels share a plot in Compare (owner report 2026-12-30).** An IMEDS file's first two
     header lines name the quantity and the unit where they are plain; what they name is shown locked
     in "Units and datum…". Two stations of one file share an axis also when nothing names the unit;
     two files without one stay apart.
172. **A run's wind or current is shown by its speed (decided 2026-12-30, owner).** The highest, lowest
     and mean values, the title and the top plot are the speed's, with the wind's direction below it.
     The components come last and are off at first; their chips switch them on. A data export of the
     speed holds the components that it is computed from.
173. **A picture of a calendar opens a calendar (owner request 2026-12-30).** The start date of a run
     in Add data has a button that opens one, at the field's own date, with steps of a year for old
     storms. The start time has no clock, and From and To in the Range popover no calendar, because
     nothing opened there. The Range button of a file's station stays disabled and reads the time
     that its data span.
174. **R² of a line through zero is called "R², about zero" (decided 2026-12-31, owner),** in the
     application and on the command line, because it is high for a poor model too. The number stays
     (decision 25). With an intercept the label is as before; the regression through zero can be
     switched off ("Regression through zero", `--with-intercept`).
175. **v5 does not open v4 sessions (decided 2026-12-31, owner).** The import of `.mvs` files (P6,
     P16; `docs/phase6-design.md` §7) is taken out again. Add data recognizes such a file and says so.

### Open items from Phase 2 (owner; undecided, collected 2026-10-09)

What the Phase 2 work packages left for the owner. None is decided; ask before
acting on one. The code's current behavior is stated so a decision can be
"keep it".

1. **Foreign station netCDF positions.** Whenever the grid mapping is not a
   geographic `epsg_code`, positions are assumed WGS 84 with `crs_assumed`
   (NAD83 and WGS 84 differ by about a metre). Keep, or project by the
   ellipsoid parameters?
2. **Foreign 3-D data.** Profile, trajectory and `z`-dependent variables are
   skipped and a station altitude is dropped.
3. **Foreign incomplete layout without `obs_count`** reads the whole time
   matrix to count samples; a very large padded matrix is `too_large`.
4. **Legacy station netCDF** refuses stations whose `units` or `datum` differ
   (`inconsistent_metadata`). v4 never wrote such a file; a hand-edited one could
   exist.
5. **Text detection** cannot tell a header-only HWM CSV from any CSV
   (`unrecognized_text`), and recognizes an IMEDS file without the `% IMEDS`
   banner by its structure only.
6. **Quality-flag meanings** are matched by substring (`bad`, `fail`, `missing`,
   `suspect`, decision 30.1): a scheme whose words contain them for another
   reason is masked wrongly.
7. **Atomic writes** treat a directory fsync the file system does not support
   (`EINVAL`, `ENOTSUP`, `EOPNOTSUPP`) as success and report no durability flag.
8. **IMEDS export** reports `rows_omitted` (Missing and Dry samples the format
   cannot hold); whether the UI shows it is open.
9. **`udunits(PressureUnit::meter_of_water)`** is written as `m H2O`; it was not
   checked against a UDUNITS table (`mH2O` is accepted on read as well).
10. **Library defects** in netCDF-C 4.9.3 with HDF5 2.1.1 (`docs/core-design.md`
    §4.6: a segfault with two handles on a file whose `NC_STRING` data is read,
    and a variable rename that corrupts the file) are worked around, not
    reported upstream.
11. **Vector derivation in core.** A column-wise `magnitude(span u, span v)` plus
    a derived-meta function would remove the per-station axis copy of the D-Flow
    derived series; it is a change to `vector_series`.
12. **A `DatumTable` that carries its station** (Phase 3; today the caller pairs
    the table with the right series).
13. **`format-compliance` as a required check on `v5`** is a branch-protection
    setting, not in the tree. Panoply, ncview and NCO have not been tried on the
    v5 files (`docs/station-netcdf.md` §14.2).
14. **No real file** of these kinds has been read; every fixture is built from
    documentation and the legacy source: a D-Flow FM `_his.nc` (decision 26), a
    foreign CF station file (NOAA, IOOS, GLOS), a v4 `Hmdf::writeNetcdf` output,
    an ADCIRC netCDF file with a real NCDATE. Try each before release.

## 7. Engineering rules for v5

- `core`, `io` and `fetch` never include Qt headers.
- No raw owning pointers. No `new` outside Qt parent/child UI object creation.
  clang-tidy's `cppcoreguidelines-owning-memory` enforces it; a Qt-parented `new` is
  marked with a NOLINT that says who deletes the object.
- No sentinel values in domain types; use `optional`, `variant` or `expected`.
- No blocking calls on the GUI thread. No nested event loops. No `processEvents`. The
  `no_blocking_calls` test enforces it (`docs/providers-design.md` §2.2).
- Every parser and reader has fixture tests. Every fixed bug gets a regression test.
- Warnings as errors in CI for first-party code (`-Wall -Wextra -Wpedantic` / `/W4`),
  with sanitizers (ASan/UBSan) in a Linux debug job. Run clang-tidy with
  modernize/bugprone/performance checks.
- clang-format enforced. Keep the GPL-3 header on source files.
